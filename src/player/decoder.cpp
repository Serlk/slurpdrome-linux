#include "decoder.h"
#include "net/fetch.h"
#include <cstring>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
}

struct Decoder::Private {
    AVFormatContext *fmt = nullptr;
    AVCodecContext *dec = nullptr;
    SwrContext *swr = nullptr;
    AVPacket *pkt = av_packet_alloc();
    AVFrame *frame = av_frame_alloc();
    int stream = -1;

    // what swr is currently configured for
    int inRate = 0;
    int inFormat = -1;
    AVChannelLayout inLayout{};

    std::vector<float> pending;   // converted samples not handed out yet
    size_t pendingPos = 0;
    bool draining = false;        // the demuxer hit the end, the decoder is being flushed
    bool eof = false;
    bool failed = false;

    qint64 originMs = 0;          // timestamp of the first sample of the file
    qint64 skipToMs = -1;         // after a seek: drop decoded audio before this timestamp
    qint64 clipStartMs = 0, clipEndMs = 0;
    qint64 framesOut = 0;         // frames handed out, counted from the clip start
    qint64 framesLimit = -1;
    const std::atomic<bool> *abort = nullptr;

    // reading from a download in progress instead of a URL
    std::shared_ptr<Fetch> fetch;
    AVIOContext *avio = nullptr;
    qint64 fetchPos = 0;

    static int fetchRead(void *p, uint8_t *buf, int size)
    {
        auto *self = static_cast<Private *>(p);
        const int n = self->fetch->read(self->fetchPos, reinterpret_cast<char *>(buf), size, self->abort);
        if (n > 0)
            self->fetchPos += n;
        return n > 0 ? n : (n == 0 ? AVERROR_EOF : AVERROR(EIO));
    }
    static int64_t fetchSeek(void *p, int64_t offset, int whence)
    {
        auto *self = static_cast<Private *>(p);
        const qint64 total = self->fetch->total();
        if (whence & AVSEEK_SIZE)
            return total >= 0 ? total : AVERROR(ENOSYS);
        switch (whence & ~AVSEEK_FORCE) {
        case SEEK_SET: self->fetchPos = offset; break;
        case SEEK_CUR: self->fetchPos += offset; break;
        case SEEK_END:
            if (total < 0)
                return AVERROR(ENOSYS);
            self->fetchPos = total + offset;
            break;
        default: return AVERROR(EINVAL);
        }
        return self->fetchPos;
    }

    ~Private()
    {
        swr_free(&swr);
        avcodec_free_context(&dec);
        avformat_close_input(&fmt);
        if (avio) {
            av_freep(&avio->buffer);
            avio_context_free(&avio);
        }
        av_packet_free(&pkt);
        av_frame_free(&frame);
        av_channel_layout_uninit(&inLayout);
    }

    static int interrupt(void *p)
    {
        const auto *self = static_cast<Private *>(p);
        return self->abort && self->abort->load() ? 1 : 0;
    }

    bool configure(const AVFrame *f)
    {
        AVChannelLayout in{};
        if (f->ch_layout.order == AV_CHANNEL_ORDER_UNSPEC || f->ch_layout.nb_channels == 0)
            av_channel_layout_default(&in, f->ch_layout.nb_channels > 0 ? f->ch_layout.nb_channels : 2);
        else
            av_channel_layout_copy(&in, &f->ch_layout);
        if (swr && inRate == f->sample_rate && inFormat == f->format && av_channel_layout_compare(&in, &inLayout) == 0) {
            av_channel_layout_uninit(&in);
            return true;
        }
        swr_free(&swr);
        const AVChannelLayout out = AV_CHANNEL_LAYOUT_STEREO;
        if (swr_alloc_set_opts2(&swr, &out, AV_SAMPLE_FMT_FLT, Decoder::Rate, &in, AVSampleFormat(f->format),
                                f->sample_rate, 0, nullptr) < 0 || swr_init(swr) < 0) {
            swr_free(&swr);
            av_channel_layout_uninit(&in);
            return false;
        }
        av_channel_layout_uninit(&inLayout);
        inLayout = in;
        inRate = f->sample_rate;
        inFormat = f->format;
        return true;
    }

    // Resamples one decoded frame (or flushes the resampler when f is null) into `pending`.
    void convert(const AVFrame *f)
    {
        pending.clear();
        pendingPos = 0;
        if (f && !configure(f))
            return;
        if (!swr)
            return;
        const int room = swr_get_out_samples(swr, f ? f->nb_samples : 0);
        if (room <= 0)
            return;
        pending.resize(size_t(room) * Decoder::Channels);
        uint8_t *out = reinterpret_cast<uint8_t *>(pending.data());
        const int got = swr_convert(swr, &out, room, f ? const_cast<const uint8_t **>(f->extended_data) : nullptr,
                                    f ? f->nb_samples : 0);
        pending.resize(got > 0 ? size_t(got) * Decoder::Channels : 0);

        if (!f || skipToMs < 0 || pending.empty())
            return;
        // sample-accurate seeking: the demuxer lands on a packet boundary before the target
        const int64_t pts = f->best_effort_timestamp;
        if (pts == AV_NOPTS_VALUE) {
            skipToMs = -1;
            return;
        }
        const qint64 startMs = av_rescale_q(pts, fmt->streams[stream]->time_base, AVRational{1, 1000});
        const qint64 lenMs = qint64(f->nb_samples) * 1000 / qMax(1, f->sample_rate);
        if (startMs + lenMs <= skipToMs) {
            pending.clear();
            return;
        }
        if (startMs < skipToMs) {
            const size_t drop = qMin(pending.size(), size_t((skipToMs - startMs) * Decoder::Rate / 1000) * Decoder::Channels);
            pending.erase(pending.begin(), pending.begin() + drop);
        }
        skipToMs = -1;
    }

    // Decodes until `pending` has samples; false at the end of the stream or on an error.
    bool decodeMore()
    {
        for (;;) {
            const int r = avcodec_receive_frame(dec, frame);
            if (r == 0) {
                convert(frame);
                av_frame_unref(frame);
                if (!pending.empty())
                    return true;
                continue;
            }
            if (r == AVERROR_EOF) {
                convert(nullptr);
                eof = true;
                return !pending.empty();
            }
            if (r != AVERROR(EAGAIN)) {
                failed = true;
                return false;
            }
            if (draining) {   // EAGAIN while flushing cannot happen; be safe
                eof = true;
                return false;
            }
            const int rr = av_read_frame(fmt, pkt);
            if (rr < 0) {
                if (rr != AVERROR_EOF && !(fmt->pb && fmt->pb->eof_reached)) {
                    failed = true;
                    return false;
                }
                draining = true;
                avcodec_send_packet(dec, nullptr);
                continue;
            }
            if (pkt->stream_index == stream)
                avcodec_send_packet(dec, pkt);   // a damaged packet is skipped, not fatal
            av_packet_unref(pkt);
        }
    }
};

Decoder::Decoder() : d(std::make_unique<Private>()) {}
Decoder::~Decoder() = default;

bool Decoder::openInput(const QString &url, qint64 clipStartMs, qint64 clipEndMs, const std::atomic<bool> *abort,
                        QString *error)
{
    auto fail = [&](int code, const char *what) {
        char buf[AV_ERROR_MAX_STRING_SIZE] = {};
        av_strerror(code, buf, sizeof buf);
        if (error)
            *error = QStringLiteral("%1: %2").arg(QLatin1String(what), QString::fromUtf8(buf));
        return false;
    };
    d->abort = abort;
    d->clipStartMs = qMax<qint64>(0, clipStartMs);
    d->clipEndMs = clipEndMs > d->clipStartMs ? clipEndMs : 0;
    d->framesLimit = d->clipEndMs > 0 ? (d->clipEndMs - d->clipStartMs) * Rate / 1000 : -1;

    d->fmt = avformat_alloc_context();
    d->fmt->interrupt_callback.callback = &Private::interrupt;
    d->fmt->interrupt_callback.opaque = d.get();
    AVDictionary *opts = nullptr;
    if (d->fetch) {
        // Not seekable while the file is being probed: otherwise demuxers go looking for tags
        // at the end of the file, which would wait for the whole download.
        d->avio = avio_alloc_context(static_cast<unsigned char *>(av_malloc(65536)), 65536, 0, d.get(),
                                     &Private::fetchRead, nullptr, &Private::fetchSeek);
        d->avio->seekable = 0;
        d->fmt->pb = d->avio;
        d->fmt->flags |= AVFMT_FLAG_CUSTOM_IO;
    } else if (url.startsWith(QLatin1String("http://")) || url.startsWith(QLatin1String("https://"))) {
        av_dict_set(&opts, "reconnect", "1", 0);
        av_dict_set(&opts, "reconnect_streamed", "1", 0);
        av_dict_set(&opts, "reconnect_on_network_error", "1", 0);
        av_dict_set(&opts, "reconnect_delay_max", "4", 0);
        av_dict_set(&opts, "rw_timeout", "20000000", 0);
        av_dict_set(&opts, "user_agent", "Slurpdrome", 0);
    }
    int r = avformat_open_input(&d->fmt, d->fetch ? nullptr : url.toUtf8().constData(), nullptr, &opts);
    av_dict_free(&opts);
    if (r < 0)
        return fail(r, "open");
    if ((r = avformat_find_stream_info(d->fmt, nullptr)) < 0)
        return fail(r, "probe");
    const AVCodec *codec = nullptr;
    d->stream = av_find_best_stream(d->fmt, AVMEDIA_TYPE_AUDIO, -1, -1, &codec, 0);
    if (d->stream < 0 || !codec)
        return fail(d->stream < 0 ? d->stream : AVERROR_DECODER_NOT_FOUND, "no audio");
    for (unsigned i = 0; i < d->fmt->nb_streams; ++i)
        if (int(i) != d->stream)
            d->fmt->streams[i]->discard = AVDISCARD_ALL;   // embedded pictures and the like
    d->dec = avcodec_alloc_context3(codec);
    AVStream *st = d->fmt->streams[d->stream];
    if ((r = avcodec_parameters_to_context(d->dec, st->codecpar)) < 0)
        return fail(r, "codec");
    d->dec->pkt_timebase = st->time_base;
    if ((r = avcodec_open2(d->dec, codec, nullptr)) < 0)
        return fail(r, "codec");
    if (d->avio)
        d->avio->seekable = AVIO_SEEKABLE_NORMAL;   // from here on seeking is welcome
    if (st->start_time != AV_NOPTS_VALUE)
        d->originMs = av_rescale_q(st->start_time, st->time_base, AVRational{1, 1000});
    if (d->clipStartMs > 0 && !seek(0))
        return fail(AVERROR(ESPIPE), "seek");
    return true;
}

bool Decoder::open(const QString &url, qint64 clipStartMs, qint64 clipEndMs, const std::atomic<bool> *abort,
                   QString *error)
{
    return openInput(url, clipStartMs, clipEndMs, abort, error);
}

bool Decoder::open(const std::shared_ptr<Fetch> &fetch, qint64 clipStartMs, qint64 clipEndMs,
                   const std::atomic<bool> *abort, QString *error)
{
    d->fetch = fetch;
    if (openInput(QString(), clipStartMs, clipEndMs, abort, error))
        return true;
    if (error && fetch->failed() && !fetch->error().isEmpty())
        *error = fetch->error();   // "HTTP 404" says more than "invalid data"
    return false;
}

int Decoder::read(float *out, int frames)
{
    int done = 0;
    while (done < frames) {
        if (d->framesLimit >= 0 && d->framesOut >= d->framesLimit)
            break;
        const size_t avail = (d->pending.size() - d->pendingPos) / Channels;
        if (avail > 0) {
            qint64 n = qMin<qint64>(frames - done, qint64(avail));
            if (d->framesLimit >= 0)
                n = qMin(n, d->framesLimit - d->framesOut);
            std::memcpy(out + size_t(done) * Channels, d->pending.data() + d->pendingPos, size_t(n) * Channels * sizeof(float));
            d->pendingPos += size_t(n) * Channels;
            d->framesOut += n;
            done += int(n);
            continue;
        }
        if (d->eof || d->failed)
            break;
        if (!d->decodeMore())
            break;
    }
    if (done == 0 && d->failed)
        return -1;
    return done;
}

bool Decoder::seek(qint64 ms)
{
    if (!d->fmt)
        return false;
    ms = qMax<qint64>(0, ms);
    const qint64 absMs = d->clipStartMs + ms + d->originMs;
    const int64_t ts = av_rescale_q(absMs, AVRational{1, 1000}, d->fmt->streams[d->stream]->time_base);
    if (avformat_seek_file(d->fmt, d->stream, INT64_MIN, ts, ts, 0) < 0)
        return false;
    avcodec_flush_buffers(d->dec);
    swr_free(&d->swr);
    d->pending.clear();
    d->pendingPos = 0;
    d->eof = d->draining = d->failed = false;
    d->skipToMs = absMs;
    d->framesOut = ms * Rate / 1000;
    return true;
}

qint64 Decoder::durationMs() const
{
    if (d->clipEndMs > 0)
        return d->clipEndMs - d->clipStartMs;
    if (!d->fmt || d->fmt->duration == AV_NOPTS_VALUE || d->fmt->duration <= 0)
        return 0;
    return qMax<qint64>(0, d->fmt->duration / 1000 - d->clipStartMs);
}
