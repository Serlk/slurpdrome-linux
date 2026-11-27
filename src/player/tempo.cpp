#include "tempo.h"
#include "decoder.h"
#include <QLoggingCategory>
#include <algorithm>
#include <cmath>
#include <cstring>

extern "C" {
#include <libavfilter/avfilter.h>
#include <libavfilter/buffersink.h>
#include <libavfilter/buffersrc.h>
#include <libavutil/channel_layout.h>
#include <libavutil/frame.h>
#include <libavutil/mem.h>
}

Q_LOGGING_CATEGORY(lcTempo, "slurpdrome.tempo")

struct Tempo::Private {
    AVFilterGraph *graph = nullptr;
    AVFilterContext *src = nullptr, *sink = nullptr;
    AVFrame *frame = nullptr;
    qint64 pts = 0;

    void close()
    {
        avfilter_graph_free(&graph);
        src = sink = nullptr;
    }
    void drain(std::vector<float> *out)
    {
        while (av_buffersink_get_frame(sink, frame) >= 0) {
            const auto *p = reinterpret_cast<const float *>(frame->data[0]);
            out->insert(out->end(), p, p + size_t(frame->nb_samples) * Decoder::Channels);
            av_frame_unref(frame);
        }
    }
};

Tempo::Tempo() : d(new Private) { d->frame = av_frame_alloc(); }

Tempo::~Tempo()
{
    d->close();
    av_frame_free(&d->frame);
}

bool Tempo::active() const { return d->graph != nullptr; }

void Tempo::reset(double speed)
{
    d->close();
    d->pts = 0;
    speed = std::clamp(speed, 0.5, 3.0);
    if (std::abs(speed - 1.0) < 0.005)
        return;
    d->graph = avfilter_graph_alloc();
    char args[160];
    snprintf(args, sizeof args, "sample_rate=%d:sample_fmt=flt:channel_layout=stereo:time_base=1/%d", Decoder::Rate,
             Decoder::Rate);
    bool ok = d->graph
              && avfilter_graph_create_filter(&d->src, avfilter_get_by_name("abuffer"), "in", args, nullptr, d->graph) >= 0
              && avfilter_graph_create_filter(&d->sink, avfilter_get_by_name("abuffersink"), "out", nullptr, nullptr,
                                              d->graph) >= 0;
    if (ok) {
        char chain[120];
        snprintf(chain, sizeof chain, "atempo=%.3f,aformat=sample_fmts=flt:channel_layouts=stereo", speed);
        AVFilterInOut *outputs = avfilter_inout_alloc(), *inputs = avfilter_inout_alloc();
        outputs->name = av_strdup("in");
        outputs->filter_ctx = d->src;
        outputs->pad_idx = 0;
        outputs->next = nullptr;
        inputs->name = av_strdup("out");
        inputs->filter_ctx = d->sink;
        inputs->pad_idx = 0;
        inputs->next = nullptr;
        ok = avfilter_graph_parse_ptr(d->graph, chain, &inputs, &outputs, nullptr) >= 0
             && avfilter_graph_config(d->graph, nullptr) >= 0;
        avfilter_inout_free(&inputs);
        avfilter_inout_free(&outputs);
    }
    if (!ok) {
        qCWarning(lcTempo) << "cannot build the tempo filter; playing at normal speed";
        d->close();
    }
}

void Tempo::process(const float *in, int frames, std::vector<float> *out)
{
    if (!d->graph) {
        out->insert(out->end(), in, in + size_t(frames) * Decoder::Channels);
        return;
    }
    AVFrame *f = d->frame;
    f->format = AV_SAMPLE_FMT_FLT;
    f->sample_rate = Decoder::Rate;
    f->nb_samples = frames;
    av_channel_layout_default(&f->ch_layout, Decoder::Channels);
    f->pts = d->pts;
    if (av_frame_get_buffer(f, 0) < 0)
        return;
    std::memcpy(f->data[0], in, size_t(frames) * Decoder::Channels * sizeof(float));
    d->pts += frames;
    const int rc = av_buffersrc_add_frame(d->src, f);
    av_frame_unref(f);
    if (rc >= 0)
        d->drain(out);
}

void Tempo::finish(std::vector<float> *out)
{
    if (!d->graph)
        return;
    if (av_buffersrc_add_frame(d->src, nullptr) >= 0)
        d->drain(out);
    d->close();
}
