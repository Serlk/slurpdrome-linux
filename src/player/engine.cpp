#include "engine.h"
#include "decoder.h"
#include "tempo.h"
#include <QLoggingCategory>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

Q_LOGGING_CATEGORY(lcEngine, "slurpdrome.engine")

namespace {
constexpr qint64 kCapacity = Decoder::Rate * 2;   // two seconds of look-ahead
constexpr int kBlock = 4096;
constexpr int kCh = Decoder::Channels;
}

Engine::Engine(std::unique_ptr<AudioOutput> output, QObject *parent) : Backend(parent), m_output(std::move(output))
{
    m_capacity = kCapacity;
    m_buf.resize(size_t(m_capacity) * kCh);
    m_timer.setInterval(40);
    connect(&m_timer, &QTimer::timeout, this, &Engine::dispatch);
    if (m_output && !m_output->start([this](float *out, int frames) { render(out, frames); })) {
        qCWarning(lcEngine) << "no audio output";
        m_output.reset();
    }
    m_thread = std::thread([this] { run(); });
}

Engine::~Engine()
{
    {
        std::lock_guard lk(m_cmd);
        m_quit = true;
        m_abort.store(true);
    }
    m_wake.notify_all();
    m_thread.join();
    m_output.reset();
}

void Engine::play(const Track &track)
{
    {
        std::lock_guard lk(m_cmd);
        m_playCmd = track;
        m_hasPlay = true;
        m_hasNext = false;
        m_stop = false;
        m_seekCmd = -1;
        m_abort.store(true);
        std::lock_guard ring(m_ring);
        resetRing();   // what was buffered is not heard any more
        ++m_gen;
    }
    m_positionMs.store(track.startMs);
    m_active.store(true);
    m_wake.notify_all();
    if (m_output)
        m_output->setPaused(m_paused.load());
    if (!m_paused.load())
        m_timer.start();
}

void Engine::setNext(const Track &track)
{
    {
        std::lock_guard lk(m_cmd);
        m_nextCmd = track;
        m_hasNext = true;
    }
    m_wake.notify_all();
}

void Engine::setPaused(bool paused)
{
    m_paused.store(paused);
    if (m_output)
        m_output->setPaused(paused);
    m_wake.notify_all();
    if (!paused && m_active.load())
        m_timer.start();
}

void Engine::seek(qint64 ms)
{
    ms = qMax<qint64>(0, ms);
    {
        std::lock_guard lk(m_cmd);
        if (m_hasPlay) {
            m_playCmd.startMs = ms;   // not started yet: start there
        } else {
            m_seekCmd = ms;
            std::lock_guard ring(m_ring);
            m_seekAudible = m_audibleToken.load();
            m_read = m_write;
            m_markers.clear();
            ++m_gen;
        }
    }
    m_positionMs.store(ms);
    m_wake.notify_all();
}

void Engine::stop()
{
    {
        std::lock_guard lk(m_cmd);
        m_stop = true;
        m_hasPlay = m_hasNext = false;
        m_playCmd = m_nextCmd = Track();   // let go of their downloads
        m_seekCmd = -1;
        m_abort.store(true);
        std::lock_guard ring(m_ring);
        resetRing();
        ++m_gen;
    }
    m_active.store(false);
    m_wake.notify_all();
    if (m_output)
        m_output->setPaused(true);
}

void Engine::setVolume(float volume) { m_volume.store(std::clamp(volume, 0.0f, 1.0f)); }

void Engine::setSpeed(double speed)
{
    speed = std::clamp(speed, 0.5, 3.0);
    if (std::abs(speed - m_speed.load()) < 0.005)
        return;
    m_speed.store(speed);
    {
        std::lock_guard lk(m_cmd);
        m_speedCmd = speed;
    }
    // restart from where the listener is: the two seconds buffered at the old speed go
    if (m_active.load())
        seek(positionMs());
    else
        m_wake.notify_all();
}

qint64 Engine::positionMs() const { return m_positionMs.load(); }

void Engine::resetRing()
{
    m_read = m_write = 0;
    m_markers.clear();
    m_audibleStart = 0;
    m_audibleBaseMs = 0;
    m_audibleSpeed = 1.0;
    m_ended = true;
    m_audibleToken.store(0);
    m_audibleDurationMs.store(0);
    m_buffering.store(false);
}

// From the decode thread. The timer only runs while audio is flowing, so wake the owner here.
bool Engine::current(int gen) { return gen == m_gen; }

void Engine::post(Event e)
{
    {
        std::lock_guard lk(m_ring);
        m_events.push_back(std::move(e));
    }
    QMetaObject::invokeMethod(this, &Engine::dispatch, Qt::QueuedConnection);
}

void Engine::dispatch()
{
    std::vector<Event> events;
    {
        std::lock_guard lk(m_ring);
        events.swap(m_events);
    }
    for (const Event &e : events) {
        switch (e.kind) {
        case Event::Started: Q_EMIT started(e.token); break;
        case Event::Failed: Q_EMIT failed(e.token, e.text); break;
        case Event::Finished:
            m_active.store(false);
            if (m_output)
                m_output->setPaused(true);
            Q_EMIT finished();
            break;
        }
    }
    // the reader produces no events while paused or after the end: let the CPU sleep
    if (m_paused.load() || !m_active.load())
        m_timer.stop();
}

std::unique_ptr<Decoder> Engine::open(const Track &t, QString *error)
{
    auto dec = std::make_unique<Decoder>();
    const bool ok = t.fetch ? dec->open(t.fetch, t.clipStartMs, t.clipEndMs, &m_abort, error)
                            : dec->open(t.url, t.clipStartMs, t.clipEndMs, &m_abort, error);
    if (!ok)
        return nullptr;
    if (t.startMs > 0)
        dec->seek(t.startMs);
    return dec;
}

// ---------------- reader side ----------------

int Engine::render(float *out, int frames)
{
    std::memset(out, 0, size_t(frames) * kCh * sizeof(float));
    if (m_paused.load())
        return 0;
    const float volume = m_volume.load();
    std::lock_guard lk(m_ring);
    int done = 0;
    while (done < frames) {
        while (!m_markers.empty() && m_markers.front().frame <= m_read) {
            const Marker mk = m_markers.front();
            m_markers.pop_front();
            if (mk.kind == Marker::Start) {
                if (m_audibleToken.load() != mk.token)
                    m_events.push_back({Event::Started, mk.token, {}});
                m_audibleToken.store(mk.token);
                m_audibleDurationMs.store(mk.durationMs);
                m_audibleStart = m_read;
                m_audibleBaseMs = mk.baseMs;
                m_audibleSpeed = mk.speed;
                m_ended = false;
            } else {
                m_ended = true;
                m_events.push_back({Event::Finished, mk.token, {}});
            }
        }
        if (m_ended)
            break;
        qint64 n = qMin<qint64>(frames - done, m_write - m_read);
        if (!m_markers.empty())
            n = qMin(n, m_markers.front().frame - m_read);
        if (n <= 0) {
            m_buffering.store(true);   // underrun: the decode thread is behind (slow network)
            break;
        }
        const qint64 pos = m_read % m_capacity;
        const qint64 first = qMin(n, m_capacity - pos);
        std::memcpy(out + size_t(done) * kCh, m_buf.data() + size_t(pos) * kCh, size_t(first) * kCh * sizeof(float));
        if (n > first)
            std::memcpy(out + size_t(done + first) * kCh, m_buf.data(), size_t(n - first) * kCh * sizeof(float));
        m_read += n;
        done += int(n);
        m_buffering.store(false);
    }
    m_eq.process(out, done, Decoder::Rate);
    if (volume != 1.0f)
        for (int i = 0; i < done * kCh; ++i)
            out[i] *= volume;
    if (done > 0)
        m_positionMs.store(m_audibleBaseMs
                           + qint64(double(m_read - m_audibleStart) * 1000.0 / Decoder::Rate * m_audibleSpeed));
    return done;
}

// ---------------- decode thread ----------------

void Engine::run()
{
    std::unique_ptr<Decoder> cur, nextDec;
    Track curTrack, prevTrack, nextTrack;
    bool haveNext = false;
    bool curEof = false;      // the decoder is done; the ring still holds its tail
    bool endPushed = false;
    int gen = 0;              // the generation this iteration works under
    std::vector<float> block(size_t(kBlock) * kCh), incoming(size_t(kBlock) * kCh);

    // Between the decoder and the ring: what was decoded (and stretched) but did not fit yet.
    std::vector<float> pending;
    size_t pendingAt = 0;     // in samples
    Tempo tempo;
    double speed = 1.0;
    bool drained = true;      // the tempo filter holds nothing of the current track

    // Crossfade: the next file takes over as the current one, while the end of the old one
    // (`tail`) is still decoded alongside and mixed into it.
    std::unique_ptr<Decoder> tail;
    float tailGain = 1.0f;
    bool fading = false;
    qint64 fadeDone = 0, fadeTotal = 0;
    qint64 curPos = 0;        // frames of the current track decoded so far (from its beginning)
    qint64 nextPos = 0;

    // Skipping silence: quiet frames beyond the first tenth of a second are held back; once
    // there are enough of them to call it a pause, only the last tenth before the sound
    // returns is let through. The position then jumps, which a marker tells the reader.
    constexpr float kQuiet = 0.0056f;                       // −45 dBFS
    constexpr qint64 kKeep = Decoder::Rate / 10;            // kept at either edge
    constexpr qint64 kMinSilence = Decoder::Rate * 4 / 10;  // shorter pauses are music
    std::vector<float> held, kept;
    bool skipping = false;
    qint64 quietRun = 0;
    qint64 jumpToMs = -1;     // the position to announce once what was decoded is in the ring
    auto resetSkip = [&] {
        held.clear();
        skipping = false;
        quietRun = 0;
        jumpToMs = -1;
    };
    // Filters `n` frames of `block` into `kept`; true when part of a pause was dropped.
    auto dropSilence = [&](int n) {
        bool jumped = false;
        kept.clear();
        for (int f = 0; f < n; ++f) {
            const float l = block[size_t(f) * 2], r = block[size_t(f) * 2 + 1];
            if (std::fabs(l) >= kQuiet || std::fabs(r) >= kQuiet) {
                if (!held.empty()) {
                    const size_t tail = skipping ? std::min(held.size(), size_t(kKeep) * 2) : held.size();
                    kept.insert(kept.end(), held.end() - qint64(tail), held.end());
                    jumped = jumped || skipping;
                    held.clear();
                    skipping = false;
                }
                quietRun = 0;
                kept.push_back(l);
                kept.push_back(r);
            } else if (++quietRun <= kKeep) {
                kept.push_back(l);
                kept.push_back(r);
            } else {
                held.push_back(l);
                held.push_back(r);
                if (!skipping && qint64(held.size() / 2) > kMinSilence - kKeep)
                    skipping = true;
                if (skipping && qint64(held.size() / 2) > kKeep * 4)
                    held.erase(held.begin(), held.end() - kKeep * 2);
            }
        }
        return jumped;
    };

    auto clearPending = [&] {
        pending.clear();
        pendingAt = 0;
    };
    // Marks the frame at which `t` becomes audible. Caller holds m_ring.
    auto pushStart = [&](const Track &t, qint64 baseMs, qint64 durationMs) {
        std::erase_if(m_markers, [](const Marker &m) { return m.kind == Marker::End; });
        m_markers.push_back({m_write, Marker::Start, t.token, baseMs, durationMs, speed});
        endPushed = false;
    };
    auto startTrack = [&](const Track &t, qint64 atMs) -> bool {
        QString error;
        Track withStart = t;
        withStart.startMs = atMs;
        std::unique_ptr<Decoder> dec = open(withStart, &error);
        if (!dec) {
            if (!m_abort.load()) {
                qCWarning(lcEngine) << "cannot open track" << t.token << error;
                post({Event::Failed, t.token, error});
            }
            return false;
        }
        cur = std::move(dec);
        curTrack = t;
        curEof = false;
        curPos = atMs * Decoder::Rate / 1000;
        std::lock_guard lk(m_ring);
        if (current(gen))
            pushStart(t, atMs, cur->durationMs());
        return true;
    };
    // Opens the file that follows; false = not available (yet, or at all).
    auto openNext = [&]() -> bool {
        if (nextDec)
            return true;
        QString error;
        nextDec = open(nextTrack, &error);
        if (nextDec) {
            nextPos = nextTrack.startMs * Decoder::Rate / 1000;
            return true;
        }
        if (!m_abort.load()) {
            qCWarning(lcEngine) << "cannot open next track" << nextTrack.token << error;
            post({Event::Failed, nextTrack.token, error});
            haveNext = false;
        }
        return false;
    };
    // The next file takes the place of the current one.
    auto promote = [&] {
        prevTrack = curTrack;
        cur = std::move(nextDec);
        curTrack = nextTrack;
        curPos = nextPos;
        haveNext = false;
        curEof = false;
    };
    auto endFade = [&] {
        tail.reset();
        fading = false;
    };

    for (;;) {
        // ---- commands ----
        bool doPlay = false, doStop = false, gotNext = false;
        qint64 seekTo = -1;
        quint64 seekAudible = 0;
        double wantSpeed;
        Track play;
        {
            std::lock_guard lk(m_cmd);
            if (m_quit)
                return;
            gen = m_gen;   // written under m_cmd and m_ring, so reading under one of them is safe
            wantSpeed = m_speedCmd;
            if (m_stop) {
                doStop = true;
                m_stop = false;
            }
            if (m_hasPlay) {
                doPlay = true;
                play = m_playCmd;
                m_hasPlay = false;
            }
            if (m_hasNext) {
                gotNext = true;
                nextTrack = m_nextCmd;
                m_hasNext = false;
            }
            if (m_seekCmd >= 0) {
                seekTo = m_seekCmd;
                seekAudible = m_seekAudible;
                m_seekCmd = -1;
            }
            if (doStop || doPlay)
                m_abort.store(false);
        }
        if (doStop || doPlay || seekTo >= 0 || wantSpeed != speed) {
            // nothing decoded so far will be heard
            speed = wantSpeed;
            tempo.reset(speed);
            drained = true;
            clearPending();
            resetSkip();
        }
        if (doStop || doPlay) {
            cur.reset();
            nextDec.reset();
            if (!gotNext) {
                haveNext = false;
                nextTrack = Track();
            }
            curEof = false;
            endPushed = false;
            endFade();
            prevTrack = Track();
            curTrack = Track();
        }
        if (gotNext) {
            nextDec.reset();
            haveNext = nextTrack.token != 0;
        }
        if (doPlay) {
            if (!startTrack(play, play.startMs))
                continue;
            seekTo = -1;
        }
        if (seekTo >= 0 && cur) {
            endFade();   // into the incoming track: no blend; back into the old one: it starts over
            if (seekAudible != 0 && seekAudible == prevTrack.token && curTrack.token != seekAudible) {
                // The decoder already ran ahead into the next file, but the listener was still
                // in the previous one: go back to it, and keep the next one queued behind it.
                const Track back = prevTrack, ahead = curTrack;
                cur.reset();
                nextDec.reset();
                prevTrack = Track();
                if (startTrack(back, seekTo)) {
                    nextTrack = ahead;
                    haveNext = true;
                }
            } else if (cur->seek(seekTo)) {
                curEof = false;
                curPos = seekTo * Decoder::Rate / 1000;
                std::lock_guard lk(m_ring);
                if (current(gen))
                    pushStart(curTrack, seekTo, cur->durationMs());
            }
        }

        // ---- work ----
        bool worked = false;
        if (pendingAt < pending.size()) {
            std::lock_guard lk(m_ring);
            if (!current(gen)) {
                clearPending();   // the listener moved on while this was being decoded
                continue;
            }
            const qint64 have = qint64(pending.size() - pendingAt) / kCh;
            const qint64 n = qMin(have, m_capacity - (m_write - m_read));
            if (n > 0) {
                const qint64 pos = m_write % m_capacity;
                const qint64 first = qMin(n, m_capacity - pos);
                const float *src = pending.data() + pendingAt;
                std::memcpy(m_buf.data() + size_t(pos) * kCh, src, size_t(first) * kCh * sizeof(float));
                if (n > first)
                    std::memcpy(m_buf.data(), src + size_t(first) * kCh, size_t(n - first) * kCh * sizeof(float));
                m_write += n;
                pendingAt += size_t(n) * kCh;
                worked = true;
            }
            if (pendingAt >= pending.size())
                clearPending();
        }
        if (pendingAt < pending.size()) {
            // The ring is full: a good moment to open the next file, so that the join at the
            // end of this one costs no network round-trip.
            if (cur && !curEof && haveNext && !nextDec) {
                openNext();
                worked = true;
            }
        } else if (jumpToMs >= 0 && cur) {
            // a pause was passed over: from here on the position is further along
            std::lock_guard lk(m_ring);
            if (current(gen))
                pushStart(curTrack, jumpToMs, cur->durationMs());
            jumpToMs = -1;
            worked = true;
        } else if (cur && !curEof) {
            int want = kBlock;
            if (!fading && haveNext && nextTrack.fadeMs > 0 && cur->durationMs() > 0) {
                const qint64 fade = nextTrack.fadeMs * Decoder::Rate / 1000;
                const qint64 left = cur->durationMs() * Decoder::Rate / 1000 - curPos;
                if (left > fade) {
                    want = int(qMin<qint64>(want, left - fade));   // stop exactly where the blend begins
                } else if (left > Decoder::Rate * 2 / 5 && openNext()) {
                    tail = std::move(cur);
                    tailGain = curTrack.gain;
                    fading = true;
                    fadeDone = 0;
                    fadeTotal = left;
                    promote();
                    // the incoming track is "what plays" from the first moment it is heard
                    std::lock_guard lk(m_ring);
                    if (current(gen))
                        pushStart(curTrack, curTrack.startMs, cur->durationMs());
                }
            }
            int n = cur->read(block.data(), want);
            if (n <= 0 && m_abort.load())
                continue;   // interrupted by a new command
            if (n < 0)
                qCWarning(lcEngine) << "read error, track" << curTrack.token << "ends early";
            const bool incomingEnded = n <= 0;
            if (n > 0) {
                curPos += n;
                if (curTrack.gain != 1.0f)
                    for (int i = 0; i < n * kCh; ++i)
                        block[size_t(i)] *= curTrack.gain;
            }
            if (fading) {
                // equal-power curves keep the loudness steady through the overlap
                const int frames = n > 0 ? n : kBlock;
                const int m = qMax(0, tail->read(incoming.data(), frames));
                if (m == 0 && m_abort.load())
                    continue;
                for (int f = 0; f < frames; ++f) {
                    const double t = qMin(1.0, double(fadeDone + f) / double(fadeTotal));
                    const float in = f < n ? float(std::sin(t * M_PI / 2)) : 0.0f;
                    const float out = f < m ? tailGain * float(std::cos(t * M_PI / 2)) : 0.0f;
                    for (int c = 0; c < kCh; ++c) {
                        const size_t i = size_t(f) * kCh + size_t(c);
                        block[i] = (f < n ? block[i] * in : 0.0f) + (f < m ? incoming[i] * out : 0.0f);
                    }
                }
                fadeDone += frames;
                if (m <= 0 || fadeDone >= fadeTotal)
                    endFade();
                if (n <= 0)
                    n = fading ? frames : m;   // a track shorter than the blend: the old one goes on alone
            }
            if (n > 0) {
                if (m_skipSilence.load() && !fading) {
                    if (dropSilence(n))
                        jumpToMs = (curPos - qint64(held.size() / 2)) * 1000 / Decoder::Rate;
                    if (!kept.empty())
                        tempo.process(kept.data(), int(kept.size() / 2), &pending);
                } else {
                    if (!held.empty()) {   // switched off, or a blend began: nothing is withheld any more
                        tempo.process(held.data(), int(held.size() / 2), &pending);
                        resetSkip();
                    }
                    tempo.process(block.data(), n, &pending);
                }
                drained = !tempo.active();
            }
            if (incomingEnded && !fading) {
                // silence at the very end of a track is not waited through either
                if (!held.empty() && !skipping)
                    tempo.process(held.data(), int(held.size() / 2), &pending);
                held.clear();
                skipping = false;
                quietRun = 0;
                curEof = true;
            }
            worked = true;
        } else if (cur && curEof) {
            if (haveNext) {
                if (!openNext())
                    continue;   // reported; the end of the queue is handled on the next round
                promote();
                std::lock_guard lk(m_ring);
                if (current(gen))
                    pushStart(curTrack, curTrack.startMs, cur->durationMs());
                worked = true;
            } else if (!drained) {
                tempo.finish(&pending);   // the last fraction of a second still inside the filter
                tempo.reset(speed);
                drained = true;
                worked = true;
            } else if (!endPushed) {
                std::lock_guard lk(m_ring);
                if (current(gen)) {
                    m_markers.push_back({m_write, Marker::End, curTrack.token, 0, 0, speed});
                    endPushed = true;
                }
                worked = true;
            }
        }
        if (worked)
            continue;

        // ---- wait: for a command, or for the reader to make room ----
        std::unique_lock lk(m_cmd);
        const bool decoding = cur && (!curEof || pendingAt < pending.size()) && !m_paused.load();
        m_wake.wait_for(lk, std::chrono::milliseconds(decoding ? 30 : 500), [&] {
            return m_quit || m_stop || m_hasPlay || m_hasNext || m_seekCmd >= 0 || m_speedCmd != speed;
        });
    }
}
