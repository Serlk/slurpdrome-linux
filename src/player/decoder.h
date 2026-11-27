#pragma once
#include <QString>
#include <QtGlobal>
#include <atomic>
#include <memory>

class Fetch;

// One audio file or HTTP stream decoded with FFmpeg into interleaved stereo float at 48 kHz.
// Blocking; used from the engine's decode thread only.
class Decoder
{
public:
    static constexpr int Rate = 48000;
    static constexpr int Channels = 2;

    Decoder();
    ~Decoder();

    // clipStartMs/clipEndMs cut a virtual track out of a longer file (CUE images); positions
    // given to and reported by the decoder are then relative to the clip start.
    // A set abort flag interrupts blocking network I/O.
    bool open(const QString &url, qint64 clipStartMs, qint64 clipEndMs, const std::atomic<bool> *abort,
              QString *error);
    // The same from a download in progress: decoding starts as soon as the first bytes are in.
    bool open(const std::shared_ptr<Fetch> &fetch, qint64 clipStartMs, qint64 clipEndMs,
              const std::atomic<bool> *abort, QString *error);
    // Returns frames written (0 = end of the track, -1 = read error).
    int read(float *out, int frames);
    bool seek(qint64 ms);
    qint64 durationMs() const;   // 0 = unknown

private:
    bool openInput(const QString &url, qint64 clipStartMs, qint64 clipEndMs, const std::atomic<bool> *abort,
                   QString *error);
    struct Private;
    std::unique_ptr<Private> d;
};
