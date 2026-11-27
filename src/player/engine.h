#pragma once
#include "eq.h"
#include "output.h"
#include <QObject>
#include <QTimer>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

class Decoder;
class Fetch;

// The audio pipeline: a decode thread fills a ring buffer, the output pulls from it.
//
// Tracks are joined in the ring itself: when the current file ends, the samples of the next
// one follow immediately (gapless), and a marker in the ring tells the reader at which exact
// frame the audible track changes. Positions are therefore those of what is *heard*.
class Engine : public QObject
{
    Q_OBJECT
public:
    struct Track {
        quint64 token = 0;        // chosen by the caller; 0 = none
        QString url;
        float gain = 1.0f;        // ReplayGain, linear
        qint64 clipStartMs = 0, clipEndMs = 0;
        qint64 startMs = 0;       // start playing from here
        std::shared_ptr<Fetch> fetch;   // set: play this download in progress instead of the url
        // As the next track: blend into it over this long instead of joining gaplessly.
        qint64 fadeMs = 0;
    };

    // With no output the caller pulls audio itself through render() (tests, offline use).
    explicit Engine(std::unique_ptr<AudioOutput> output = nullptr, QObject *parent = nullptr);
    ~Engine() override;

    void play(const Track &track);      // replaces whatever is playing
    void setNext(const Track &track);   // continues gaplessly after the current track; token 0 clears
    void setPaused(bool paused);
    bool paused() const { return m_paused.load(); }
    void seek(qint64 ms);
    void stop();
    void setVolume(float volume);
    // 0.5 … 3, pitch kept. Takes effect at once (what was buffered at the old speed is dropped).
    void setSpeed(double speed);
    double speed() const { return m_speed.load(); }
    // The equaliser in effect; null switches it off. Heard immediately.
    void setEq(EqConfig *config) { m_eq.set(config); }
    AudioOutput *output() const { return m_output.get(); }

    quint64 audibleToken() const { return m_audibleToken.load(); }
    qint64 positionMs() const;
    qint64 durationMs() const { return m_audibleDurationMs.load(); }
    bool buffering() const { return m_buffering.load(); }

    // Called by the output's thread: fills `out` with `frames` stereo frames.
    // Returns how many of them carry audio (the rest is silence: paused, ended or underrun).
    int render(float *out, int frames);
    // Delivers pending signals now instead of on the next timer tick (tests).
    Q_INVOKABLE void dispatch();

Q_SIGNALS:
    void started(quint64 token);              // this track became audible
    void finished();                          // the last track ended and nothing follows
    void failed(quint64 token, const QString &error);

private:
    struct Marker {
        qint64 frame;             // absolute index of the first frame this marker applies to
        enum Kind { Start, End } kind;
        quint64 token;
        qint64 baseMs, durationMs;
        double speed;
    };
    struct Event {
        enum Kind { Started, Finished, Failed } kind;
        quint64 token;
        QString text;
    };

    void run();
    std::unique_ptr<Decoder> open(const Track &t, QString *error);
    void post(Event e);
    void resetRing();   // caller holds m_ring
    bool current(int gen);   // caller holds m_ring

    std::unique_ptr<AudioOutput> m_output;
    std::thread m_thread;
    QTimer m_timer;

    // ---- commands (m_cmd) ----
    std::mutex m_cmd;
    std::condition_variable m_wake;
    bool m_quit = false;
    bool m_hasPlay = false, m_hasNext = false, m_stop = false;
    Track m_playCmd, m_nextCmd;
    qint64 m_seekCmd = -1;
    quint64 m_seekAudible = 0;          // what was audible when the seek was asked for
    double m_speedCmd = 1.0;
    std::atomic<bool> m_abort{false};   // interrupts blocking I/O in the decode thread

    // ---- ring (m_ring) ----
    std::mutex m_ring;
    std::vector<float> m_buf;           // interleaved, capacity m_capacity frames
    qint64 m_capacity = 0;
    qint64 m_read = 0, m_write = 0;     // absolute frame counters
    std::deque<Marker> m_markers;
    // Bumped by every play/seek/stop. The decode thread stamps its work with the generation it
    // started under and drops it when the listener has moved on meanwhile.
    int m_gen = 0;
    qint64 m_audibleStart = 0;          // frame at which the audible track began
    qint64 m_audibleBaseMs = 0;
    double m_audibleSpeed = 1.0;
    bool m_ended = true;                // reader side: nothing audible
    std::vector<Event> m_events;

    std::atomic<quint64> m_audibleToken{0};
    std::atomic<qint64> m_audibleDurationMs{0};
    std::atomic<qint64> m_positionMs{0};
    std::atomic<bool> m_paused{false};
    std::atomic<bool> m_active{false};   // something is playing or about to
    std::atomic<bool> m_buffering{false};
    std::atomic<float> m_volume{1.0f};
    std::atomic<double> m_speed{1.0};
    EqProcessor m_eq;                    // runs in render()
};
