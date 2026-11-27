#include "output.h"
#include "decoder.h"
#include <QLoggingCategory>
#include <cstring>

#include <algorithm>
#include <map>
#include <mutex>

#include <pipewire/extensions/metadata.h>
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
        if (m_metadata) {
            spa_hook_remove(&m_metadataHook);
            pw_proxy_destroy(reinterpret_cast<pw_proxy *>(m_metadata));
        }
        if (m_registry) {
            spa_hook_remove(&m_registryHook);
            pw_proxy_destroy(reinterpret_cast<pw_proxy *>(m_registry));
        }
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
        watchRegistry();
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

    void watchDevice(DeviceChanged changed) override
    {
        std::lock_guard lk(m_deviceLock);
        m_deviceChanged = std::move(changed);
        if (m_deviceChanged && !m_device.key.empty())
            m_deviceChanged(m_device);
    }

private:
    // The session manager publishes the default sink as metadata; the sinks themselves are
    // registry objects. Together: which device the music goes to.
    void watchRegistry()
    {
        pw_core *core = pw_stream_get_core(m_stream);
        if (!core)
            return;
        m_registry = pw_core_get_registry(core, PW_VERSION_REGISTRY, 0);
        if (!m_registry)
            return;
        static const pw_registry_events events = [] {
            pw_registry_events e{};
            e.version = PW_VERSION_REGISTRY_EVENTS;
            e.global = &PipeWireOutput::onGlobal;
            e.global_remove = &PipeWireOutput::onGlobalRemove;
            return e;
        }();
        pw_registry_add_listener(m_registry, &m_registryHook, &events, this);
    }

    static void onGlobal(void *data, uint32_t id, uint32_t, const char *type, uint32_t, const spa_dict *props)
    {
        auto *self = static_cast<PipeWireOutput *>(data);
        if (!props)
            return;
        if (!strcmp(type, PW_TYPE_INTERFACE_Node)) {
            const char *cls = spa_dict_lookup(props, PW_KEY_MEDIA_CLASS);
            const char *name = spa_dict_lookup(props, PW_KEY_NODE_NAME);
            if (!cls || strcmp(cls, "Audio/Sink") || !name)
                return;
            const char *desc = spa_dict_lookup(props, PW_KEY_NODE_DESCRIPTION);
            self->m_sinks[id] = {name, desc ? desc : name};
            self->reportDevice();
        } else if (!strcmp(type, PW_TYPE_INTERFACE_Metadata) && !self->m_metadata) {
            const char *name = spa_dict_lookup(props, PW_KEY_METADATA_NAME);
            if (!name || strcmp(name, "default"))
                return;
            self->m_metadata = static_cast<pw_metadata *>(
                pw_registry_bind(self->m_registry, id, PW_TYPE_INTERFACE_Metadata, PW_VERSION_METADATA, 0));
            if (!self->m_metadata)
                return;
            static const pw_metadata_events events = [] {
                pw_metadata_events e{};
                e.version = PW_VERSION_METADATA_EVENTS;
                e.property = &PipeWireOutput::onMetadata;
                return e;
            }();
            pw_metadata_add_listener(self->m_metadata, &self->m_metadataHook, &events, self);
        }
    }

    static void onGlobalRemove(void *data, uint32_t id)
    {
        auto *self = static_cast<PipeWireOutput *>(data);
        if (self->m_sinks.erase(id))
            self->reportDevice();
    }

    static int onMetadata(void *data, uint32_t, const char *key, const char *, const char *value)
    {
        auto *self = static_cast<PipeWireOutput *>(data);
        if (!key || strcmp(key, "default.audio.sink"))
            return 0;
        // the value is a small JSON object: {"name":"alsa_output…"}
        std::string name;
        if (value) {
            if (const char *p = strstr(value, "\"name\"")) {
                p = strchr(p + 6, ':');
                p = p ? strchr(p, '"') : nullptr;
                if (const char *end = p ? strchr(p + 1, '"') : nullptr)
                    name.assign(p + 1, end);
            }
        }
        self->m_defaultSink = name;
        self->reportDevice();
        return 0;
    }

    void reportDevice()
    {
        Device d;
        for (const auto &[id, sink] : m_sinks) {
            if (sink.first != m_defaultSink)
                continue;
            const std::string &name = sink.first;
            std::string lower = sink.second;
            std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return char(tolower(c)); });
            const bool bluetooth = name.rfind("bluez_output", 0) == 0;
            d.label = sink.second;
            // a Bluetooth sink's name carries the profile, which changes; the device's name does not
            d.key = bluetooth ? "bt:" + sink.second : "sink:" + name;
            d.external = bluetooth || name.find("usb") != std::string::npos
                         || lower.find("headphone") != std::string::npos || lower.find("headset") != std::string::npos;
            break;
        }
        if (d.key.empty())
            return;   // between two devices: the new one shows up in a moment
        std::lock_guard lk(m_deviceLock);
        if (d.key == m_device.key)
            return;
        m_device = d;
        if (m_deviceChanged)
            m_deviceChanged(d);
    }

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

    pw_registry *m_registry = nullptr;
    pw_metadata *m_metadata = nullptr;
    spa_hook m_registryHook{}, m_metadataHook{};
    std::map<uint32_t, std::pair<std::string, std::string>> m_sinks;   // id → (node name, description)
    std::string m_defaultSink;
    std::mutex m_deviceLock;
    Device m_device;
    DeviceChanged m_deviceChanged;
};
}

std::unique_ptr<AudioOutput> AudioOutput::createPipeWire() { return std::make_unique<PipeWireOutput>(); }
