#pragma once
#include <memory>
#include <vector>

// Changes the speed of interleaved stereo float audio without changing its pitch
// (FFmpeg's atempo filter). Used from the engine's decode thread only.
class Tempo
{
public:
    Tempo();
    ~Tempo();
    // Drops whatever is inside and starts over at this speed (0.5 … 3).
    void reset(double speed);
    bool active() const;
    // Feeds `frames` frames and appends whatever comes out to `out`.
    void process(const float *in, int frames, std::vector<float> *out);
    // The end of the audio: appends the tail still inside. reset() is needed afterwards.
    void finish(std::vector<float> *out);

private:
    struct Private;
    std::unique_ptr<Private> d;
};
