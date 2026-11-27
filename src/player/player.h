#pragma once
#include "data/store.h"
#include "backend.h"
#include <QTimer>
#include <QAbstractListModel>
#include <QElapsedTimer>
#include <QSet>
#include <QVariantMap>

class Settings;
class SourceStore;
class Library;
class Audiobooks;
class StreamCache;
class Fetch;

// The play queue and everything around the engine: which copy of a track to stream, what
// follows what, repeat and shuffle, scrobbling, remembering the queue between launches.
// The object itself is the queue's list model.
class Player : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int index READ index NOTIFY currentChanged)
    Q_PROPERTY(int count READ count NOTIFY queueChanged)
    Q_PROPERTY(bool hasCurrent READ hasCurrent NOTIFY currentChanged)
    Q_PROPERTY(QVariantMap current READ current NOTIFY currentChanged)
    Q_PROPERTY(bool playing READ playing NOTIFY playingChanged)
    Q_PROPERTY(bool buffering READ buffering NOTIFY bufferingChanged)
    Q_PROPERTY(qint64 position READ position NOTIFY positionChanged)
    Q_PROPERTY(qint64 duration READ duration NOTIFY durationChanged)
    Q_PROPERTY(int repeat READ repeat WRITE setRepeat NOTIFY modeChanged)
    Q_PROPERTY(bool shuffle READ shuffle WRITE setShuffle NOTIFY modeChanged)
    Q_PROPERTY(double volume READ volume WRITE setVolume NOTIFY volumeChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
    Q_PROPERTY(double speed READ speed WRITE setSpeed NOTIFY speedChanged)
    // the current track is a chapter of an audiobook: its own speed, resume points, bookmarks
    Q_PROPERTY(bool audiobook READ audiobook NOTIFY currentChanged)
    // the music plays on another device (a DLNA renderer), not here
    Q_PROPERTY(bool remote READ remote NOTIFY remoteChanged)
    Q_PROPERTY(bool radio READ radio WRITE setRadio NOTIFY modeChanged)
    Q_PROPERTY(QString context READ context NOTIFY modeChanged)
    // what the seek bar draws: how much of the file is on the device, and its loudness profile
    Q_PROPERTY(double loaded READ loaded NOTIFY fileChanged)
    Q_PROPERTY(QVariantList waveform READ waveform NOTIFY fileChanged)
    Q_PROPERTY(int sleepRemaining READ sleepRemaining NOTIFY sleepChanged)     // seconds; 0 = no timer
    Q_PROPERTY(bool sleepAtEndOfTrack READ sleepAtEndOfTrack NOTIFY sleepChanged)
public:
    enum Role { IdRole = Qt::UserRole + 1, TitleRole, ArtistRole, AlbumRole, CoverArtRole, DurationRole, StarredRole };
    enum Repeat { RepeatOff, RepeatAll, RepeatOne };

    Player(Backend *engine, SourceStore *sources, Settings *settings, Library *library, StreamCache *cache = nullptr,
           QObject *parent = nullptr);
    ~Player() override;

    int index() const { return m_index; }
    int count() const { return int(m_items.size()); }
    bool hasCurrent() const { return m_index >= 0 && m_index < m_items.size(); }
    QVariantMap current() const;
    Song currentSong() const;
    bool playing() const { return m_wantPlay && m_loaded; }
    bool buffering() const { return m_buffering; }
    qint64 position() const { return m_position; }
    qint64 duration() const;
    int repeat() const { return m_repeat; }
    void setRepeat(int mode);
    bool shuffle() const { return m_shuffle; }
    void setShuffle(bool on);
    double volume() const { return m_volume; }
    void setVolume(double v);
    QString error() const { return m_error; }
    // 0.5 … 3, pitch kept; remembered — separately for music and for audiobooks.
    double speed() const;
    void setSpeed(double speed);
    bool audiobook() const { return m_isBook; }
    void setAudiobooks(Audiobooks *books);
    bool remote() const { return m_engine->remote(); }
    // Moves playback to another backend (this device's engine, or a remote renderer); what is
    // playing goes on there from the same place.
    void setBackend(Backend *backend);
    // Radio switched on by hand: the queue is continued with similar music whatever it came from.
    bool radio() const { return m_radio; }
    void setRadio(bool on);
    // Where the queue came from — decides what happens when it runs out:
    // "" (an album, a search…): radio if autoplay is on; "playlist": stop; "mix:<key>": more of
    // that mix; "radio": always radio.
    QString context() const { return m_context; }
    QList<QPair<QString, bool>> sessionHistory() const;   // (song id, skipped?), oldest first
    Q_INVOKABLE QStringList queueIds() const;
    // The answer to continuationNeeded(): tracks to add at the end (may be empty).
    void appendContinuation(const QStringList &ids);

    Q_INVOKABLE void playSongs(const QStringList &ids, int startIndex = 0, bool shuffled = false,
                               const QString &context = {}, qint64 positionMs = 0);
    Q_INVOKABLE void toggleRadio() { setRadio(!m_radio); }
    // What follows the current track ({} at the end of the queue): { id, title, artist, coverArt }.
    Q_INVOKABLE QVariantMap upNext() const;
    // The track `delta` places away in the queue (−1 = the one before), {} when there is none.
    Q_INVOKABLE QVariantMap neighbour(int delta) const;
    // The track before this one — always, unlike previous(), which first rewinds.
    Q_INVOKABLE void skipBack();
    double loaded() const { return m_loadedShare; }
    QVariantList waveform() const { return m_waveform; }
    // Sleep timer: pauses after the time is up (the last 15 seconds fade out), or when the
    // current track ends. 0 minutes cancels.
    Q_INVOKABLE void sleepIn(int minutes);
    Q_INVOKABLE void sleepAfterThisTrack();
    Q_INVOKABLE void cancelSleep();
    int sleepRemaining() const;
    bool sleepAtEndOfTrack() const { return m_sleepAtEnd; }
    Q_INVOKABLE void enqueue(const QStringList &ids);
    Q_INVOKABLE void playNext(const QStringList &ids);
    Q_INVOKABLE void play();
    Q_INVOKABLE void pause();
    Q_INVOKABLE void toggle();
    Q_INVOKABLE void stop();
    Q_INVOKABLE void next();
    Q_INVOKABLE void previous();
    Q_INVOKABLE void seek(qint64 ms);
    Q_INVOKABLE void seekBy(qint64 deltaMs);
    Q_INVOKABLE void jumpTo(int row);
    Q_INVOKABLE void removeAt(int row);
    Q_INVOKABLE void move(int from, int to);
    Q_INVOKABLE void clear();
    Q_INVOKABLE void cycleRepeat();
    Q_INVOKABLE void toggleShuffle() { setShuffle(!m_shuffle); }

    // Writes the queue and the position to the library database (also done periodically).
    void save();

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

Q_SIGNALS:
    void currentChanged();
    void queueChanged();
    void playingChanged();
    void bufferingChanged();
    void positionChanged();
    void durationChanged();
    void modeChanged();
    void volumeChanged();
    void errorChanged();
    void speedChanged();
    void remoteChanged();
    void seeked(qint64 ms);
    void sleepChanged();
    void fileChanged();
    // The queue is about to run out: someone should call appendContinuation().
    // mode: mix (key = the mix) | radio
    void continuationNeeded(const QString &mode, const QString &key);

private:
    struct Item {
        quint64 uid;
        Song song;
    };
    struct Handoff {
        quint64 uid;      // the queue item
        QString copyId;   // the copy actually streamed (for scrobbling and failover)
        QString file;     // a local file being played, if it is one
        std::shared_ptr<Fetch> fetch;   // or the download it is played from
    };
    void setCurrentFile(const Handoff &h);
    void updateFile();

    void restore();
    void startIndex(int row, qint64 startMs = 0);
    void beginTrack(qint64 atMs);
    void scheduleNext(bool force = false);
    int followingIndex(int from, bool manual) const;
    qint64 crossfadeInto(const Song &next) const;
    void applySpeed();
    void attach();
    void saveBookPosition(bool tellServer);
    int indexOfUid(quint64 uid) const;
    Backend::Track makeTrack(const Song &song, quint64 token, qint64 startMs, QString *copyId);
    void onStarted(quint64 token);
    void onFinished();
    void onFailed(quint64 token, const QString &error);
    void onStar(const QString &id, const QString &type, bool starred);
    void tick();
    void setWantPlay(bool want);
    void setError(const QString &e);
    void appendItems(const QList<Song> &songs, int at);
    void nowPlaying(const QString &copyId);
    void finishCurrent(bool completed, bool skipped);
    void maybeExtend();

    Backend *m_engine;
    Audiobooks *m_books = nullptr;
    bool m_isBook = false;
    qint64 m_pausedAt = 0, m_bookSavedAt = 0;
    SourceStore *m_sources;
    Settings *m_settings;
    Library *m_library;
    StreamCache *m_cache;

    QList<Item> m_items;
    QList<quint64> m_unshuffled;      // the order before shuffle was switched on
    QSet<quint64> m_skip;             // items that turned out to be unplayable
    QHash<QString, qint64> m_failedCopies;   // copy id → when it failed
    QHash<quint64, Handoff> m_handoffs;
    quint64 m_uid = 0, m_token = 0;
    quint64 m_currentToken = 0, m_nextToken = 0, m_nextUid = 0;
    int m_index = -1;
    bool m_wantPlay = false;
    bool m_loaded = false;            // the engine holds the current track
    bool m_buffering = false;
    bool m_shuffle = false;
    int m_repeat = RepeatOff;
    double m_volume = 1.0;
    qint64 m_position = 0;
    qint64 m_duration = 0;
    int m_failures = 0;
    QString m_error;

    // listening statistics of the current track
    QString m_playingCopy;
    qint64 m_listenedMs = 0, m_startedAt = 0;
    bool m_scrobbled = false;
    QElapsedTimer m_tickClock;
    QTimer m_ticker, m_saver;
    int m_ticksSinceSave = 0;

    // what the mixes learn from, and how the queue goes on
    bool m_tracking = false;          // the current track has an open listening session
    Song m_tracked;
    QList<QPair<QString, bool>> m_session;
    QString m_context;
    bool m_radio = false;
    bool m_extending = false, m_exhausted = false;

    Handoff m_file;                   // where the current track's bytes are
    double m_loadedShare = 0;
    QVariantList m_waveform;
    QString m_waveKey;
    bool m_waveAsked = false;

    qint64 m_sleepEndsAt = 0;
    bool m_sleepAtEnd = false;
    QTimer m_sleepTimer;
    void sleepTick();
};
