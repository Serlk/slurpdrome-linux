#pragma once
#include <functional>
#include <memory>
#include <string>

// Where the engine's audio goes. The sink pulls: it calls the render function from its own
// (realtime) thread whenever the device wants more interleaved stereo float frames at 48 kHz.
class AudioOutput
{
public:
    using Render = std::function<void(float *out, int frames)>;
    virtual ~AudioOutput() = default;
    virtual bool start(Render render) = 0;
    // A paused output asks for no audio at all (the device can sleep).
    virtual void setPaused(bool paused) = 0;

    // What the music comes out of. `key` identifies it between sessions (equaliser profiles
    // are bound to it); `external` = headphones, Bluetooth, USB: something that can go away.
    struct Device {
        std::string key, label;
        bool external = false;
    };
    using DeviceChanged = std::function<void(const Device &)>;
    // Reports the current device at once (if known) and then every change, from the output's
    // own thread.
    virtual void watchDevice(DeviceChanged) {}

    // The system's PipeWire graph (role "Music"); null when PipeWire is not reachable.
    static std::unique_ptr<AudioOutput> createPipeWire();
};
