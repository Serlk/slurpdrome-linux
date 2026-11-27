#pragma once
#include <QObject>
#include <QString>
#include <memory>

class Fetch;

// One track as whatever plays it needs it.
struct PlayTrack {
    quint64 token = 0;        // chosen by the caller; 0 = none
    QString url;
    float gain = 1.0f;        // ReplayGain, linear
    qint64 clipStartMs = 0, clipEndMs = 0;
    qint64 startMs = 0;       // start playing from here
    std::shared_ptr<Fetch> fetch;   // set: play this download in progress instead of the url
    // As the next track: blend into it over this long instead of joining gaplessly.
    qint64 fadeMs = 0;
    // What a remote renderer shows, and how it is told what the stream is.
    QString title, artist, album, artUrl, mime;
    qint64 durationMs = 0;
};

// Where the music plays: this device's own audio engine, or a renderer elsewhere on the
// network. The player hands over the current track and the one after it and is told what
// became audible; everything else (the queue, what follows what) stays with the player.
class Backend : public QObject
{
    Q_OBJECT
public:
    using Track = PlayTrack;
    using QObject::QObject;

    virtual void play(const Track &track) = 0;      // replaces whatever is playing
    virtual void setNext(const Track &track) = 0;   // continues after the current track; token 0 clears
    virtual void setPaused(bool paused) = 0;
    virtual void seek(qint64 ms) = 0;
    virtual void stop() = 0;
    virtual void setVolume(float volume) = 0;
    virtual void setSpeed(double speed) = 0;
    virtual double speed() const = 0;
    virtual quint64 audibleToken() const = 0;
    virtual qint64 positionMs() const = 0;
    virtual qint64 durationMs() const = 0;
    virtual bool buffering() const = 0;
    // Plays somewhere else: tracks must be plain URLs that device can fetch by itself.
    virtual bool remote() const { return false; }

Q_SIGNALS:
    void started(quint64 token);              // this track became audible
    void finished();                          // the last track ended and nothing follows
    void failed(quint64 token, const QString &error);
};
