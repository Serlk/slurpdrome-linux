#pragma once
#include <QDBusAbstractAdaptor>
#include <QDBusObjectPath>
#include <QStringList>
#include <QVariantMap>

class Player;
class Covers;

// The player on the session bus (MPRIS 2): this is what shells, lock screens, headset buttons
// and Bluetooth (AVRCP, through the system's MPRIS bridge) use to show and control playback.
class Mpris : public QObject
{
    Q_OBJECT
public:
    Mpris(Player *player, const Covers *covers, QObject *parent = nullptr);
    // False when another instance already owns the name (it is asked to show itself instead).
    bool start();
    static bool raiseRunningInstance();

    QVariantMap metadata() const { return m_metadata; }
    QString status() const;
    Player *player() const { return m_player; }

Q_SIGNALS:
    void raiseRequested();
    void quitRequested();

private:
    void updateMetadata();
    void changed(const QVariantMap &props);
    Player *m_player;
    const Covers *m_covers;
    QVariantMap m_metadata;
    QString m_trackId;   // the song the metadata is for
    quint64 m_trackSerial = 0;
    bool m_started = false;
};

class MprisRoot : public QDBusAbstractAdaptor
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.mpris.MediaPlayer2")
    Q_PROPERTY(bool CanQuit READ yes CONSTANT)
    Q_PROPERTY(bool CanRaise READ yes CONSTANT)
    Q_PROPERTY(bool HasTrackList READ no CONSTANT)
    Q_PROPERTY(QString Identity READ identity CONSTANT)
    Q_PROPERTY(QString DesktopEntry READ desktopEntry CONSTANT)
    Q_PROPERTY(QStringList SupportedUriSchemes READ none CONSTANT)
    Q_PROPERTY(QStringList SupportedMimeTypes READ none CONSTANT)
public:
    explicit MprisRoot(Mpris *m) : QDBusAbstractAdaptor(m), m(m) {}
    bool yes() const { return true; }
    bool no() const { return false; }
    QString identity() const { return QStringLiteral("Slurpdrome"); }
    QString desktopEntry() const { return QStringLiteral("io.github.serlk.slurpdrome"); }
    QStringList none() const { return {}; }
public Q_SLOTS:
    void Raise() { Q_EMIT m->raiseRequested(); }
    void Quit() { Q_EMIT m->quitRequested(); }
private:
    Mpris *m;
};

class MprisPlayer : public QDBusAbstractAdaptor
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.mpris.MediaPlayer2.Player")
    Q_PROPERTY(QString PlaybackStatus READ playbackStatus)
    Q_PROPERTY(QString LoopStatus READ loopStatus WRITE setLoopStatus)
    Q_PROPERTY(double Rate READ one WRITE setRate)
    Q_PROPERTY(bool Shuffle READ shuffle WRITE setShuffle)
    Q_PROPERTY(QVariantMap Metadata READ metadata)
    Q_PROPERTY(double Volume READ volume WRITE setVolume)
    Q_PROPERTY(qlonglong Position READ position)
    Q_PROPERTY(double MinimumRate READ one CONSTANT)
    Q_PROPERTY(double MaximumRate READ one CONSTANT)
    Q_PROPERTY(bool CanGoNext READ hasTrack)
    Q_PROPERTY(bool CanGoPrevious READ hasTrack)
    Q_PROPERTY(bool CanPlay READ hasTrack)
    Q_PROPERTY(bool CanPause READ hasTrack)
    Q_PROPERTY(bool CanSeek READ hasTrack)
    Q_PROPERTY(bool CanControl READ yes CONSTANT)
public:
    explicit MprisPlayer(Mpris *m) : QDBusAbstractAdaptor(m), m(m) {}
    QString playbackStatus() const;
    QString loopStatus() const;
    void setLoopStatus(const QString &s);
    double one() const { return 1.0; }
    void setRate(double) {}
    bool shuffle() const;
    void setShuffle(bool on);
    QVariantMap metadata() const;
    double volume() const;
    void setVolume(double v);
    qlonglong position() const;
    bool hasTrack() const;
    bool yes() const { return true; }
public Q_SLOTS:
    void Next();
    void Previous();
    void Pause();
    void PlayPause();
    void Stop();
    void Play();
    void Seek(qlonglong offsetUs);
    void SetPosition(const QDBusObjectPath &trackId, qlonglong positionUs);
    void OpenUri(const QString &) {}
Q_SIGNALS:
    void Seeked(qlonglong positionUs);
private:
    Mpris *m;
};
