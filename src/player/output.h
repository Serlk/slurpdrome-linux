#pragma once
#include <functional>
#include <memory>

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

    // The system's PipeWire graph (role "Music"); null when PipeWire is not reachable.
    static std::unique_ptr<AudioOutput> createPipeWire();
};
