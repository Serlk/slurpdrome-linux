#include "output.h"
#include "decoder.h"
#include <QLoggingCategory>
#include <cstring>

#include <pipewire/pipewire.h>
#include <spa/param/audio/format-utils.h>

Q_LOGGING_CATEGORY(lcOut, "slurpdrome.output")

namespace {
class PipeWireOutput final : public AudioOutput
{
public:
    PipeWireOutput() { pw_init(nullptr, nullptr); }

    ~PipeWireOutput() override
    {
        if (m_loop)
            pw_thread_loop_stop(m_loop);
        if (m_stream)
            pw_stream_destroy(m_stream);
        if (m_loop)
            pw_thread_loop_destroy(m_loop);
    }

    bool start(Render render) override
    {
        m_render = std::move(render);
        m_loop = pw_thread_loop_new("slurpdrome-audio", nullptr);
        if (!m_loop)
            return false;
        static const pw_stream_events events = [] {
            pw_stream_events e{};
            e.version = PW_VERSION_STREAM_EVENTS;
            e.process = &PipeWireOutput::onProcess;
            return e;
        }();
        pw_properties *props = pw_properties_new(PW_KEY_MEDIA_TYPE, "Audio", PW_KEY_MEDIA_CATEGORY, "Playback",
                                                 PW_KEY_MEDIA_ROLE, "Music", PW_KEY_APP_NAME, "Slurpdrome",
                                                 PW_KEY_APP_ID, "io.github.serlk.slurpdrome", PW_KEY_APP_ICON_NAME,
                                                 "io.github.serlk.slurpdrome", PW_KEY_NODE_NAME, "slurpdrome",
                                                 PW_KEY_NODE_DESCRIPTION, "Slurpdrome", nullptr);
        m_stream = pw_stream_new_simple(pw_thread_loop_get_loop(m_loop), "Slurpdrome", props, &events, this);
        if (!m_stream)
            return false;
        uint8_t buffer[1024];
        spa_pod_builder b = SPA_POD_BUILDER_INIT(buffer, sizeof buffer);
        spa_audio_info_raw info{};
        info.format = SPA_AUDIO_FORMAT_F32;
        info.rate = Decoder::Rate;
        info.channels = Decoder::Channels;
        info.position[0] = SPA_AUDIO_CHANNEL_FL;
        info.position[1] = SPA_AUDIO_CHANNEL_FR;
        const spa_pod *params[1] = {spa_format_audio_raw_build(&b, SPA_PARAM_EnumFormat, &info)};
        const auto flags = pw_stream_flags(PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS
                                           | PW_STREAM_FLAG_RT_PROCESS | PW_STREAM_FLAG_INACTIVE);
        if (pw_stream_connect(m_stream, PW_DIRECTION_OUTPUT, PW_ID_ANY, flags, params, 1) < 0)
            return false;
        if (pw_thread_loop_start(m_loop) < 0)
            return false;
        qCInfo(lcOut) << "PipeWire stream started";
        return true;
    }

    void setPaused(bool paused) override
    {
        if (!m_loop || !m_stream)
            return;
        pw_thread_loop_lock(m_loop);
        pw_stream_set_active(m_stream, !paused);
        pw_thread_loop_unlock(m_loop);
    }

private:
    static void onProcess(void *data)
    {
        auto *self = static_cast<PipeWireOutput *>(data);
        pw_buffer *b = pw_stream_dequeue_buffer(self->m_stream);
        if (!b)
            return;
        spa_data &d = b->buffer->datas[0];
        if (d.data) {
            const int stride = int(sizeof(float)) * Decoder::Channels;
            int frames = int(d.maxsize) / stride;
            if (b->requested > 0)
                frames = qMin(frames, int(b->requested));
            self->m_render(static_cast<float *>(d.data), frames);
            d.chunk->offset = 0;
            d.chunk->stride = stride;
            d.chunk->size = uint32_t(frames * stride);
        }
        pw_stream_queue_buffer(self->m_stream, b);
    }

    Render m_render;
    pw_thread_loop *m_loop = nullptr;
    pw_stream *m_stream = nullptr;
};
}

std::unique_ptr<AudioOutput> AudioOutput::createPipeWire() { return std::make_unique<PipeWireOutput>(); }
