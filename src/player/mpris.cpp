#include "mpris.h"
#include "data/covers.h"
#include "player.h"
#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QFile>
#include <QPointer>
#include <QThreadPool>
#include <QUrl>

namespace {
const QString kService = QStringLiteral("org.mpris.MediaPlayer2.slurpdrome");
const QString kPath = QStringLiteral("/org/mpris/MediaPlayer2");
const QString kPlayerIface = QStringLiteral("org.mpris.MediaPlayer2.Player");
}

Mpris::Mpris(Player *player, const Covers *covers, QObject *parent) : QObject(parent), m_player(player), m_covers(covers)
{
    new MprisRoot(this);
    auto *p = new MprisPlayer(this);
    connect(player, &Player::currentChanged, this, &Mpris::updateMetadata);
    connect(player, &Player::durationChanged, this, &Mpris::updateMetadata);
    connect(player, &Player::playingChanged, this, [this] { changed({{QStringLiteral("PlaybackStatus"), status()}}); });
    connect(player, &Player::modeChanged, this, [this, p] {
        changed({{QStringLiteral("LoopStatus"), p->loopStatus()}, {QStringLiteral("Shuffle"), p->shuffle()}});
    });
    connect(player, &Player::volumeChanged, this, [this] { changed({{QStringLiteral("Volume"), m_player->volume()}}); });
    connect(player, &Player::seeked, p, [p](qint64 ms) { Q_EMIT p->Seeked(ms * 1000); });
    updateMetadata();
}

bool Mpris::raiseRunningInstance()
{
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected() || !bus.interface()->isServiceRegistered(kService))
        return false;
    bus.call(QDBusMessage::createMethodCall(kService, kPath, QStringLiteral("org.mpris.MediaPlayer2"), QStringLiteral("Raise")),
             QDBus::Block, 2000);
    return true;
}

bool Mpris::start()
{
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return false;
    if (!bus.registerObject(kPath, this, QDBusConnection::ExportAdaptors))
        return false;
    m_started = bus.registerService(kService);
    return m_started;
}

QString Mpris::status() const
{
    if (m_player->playing())
        return QStringLiteral("Playing");
    return m_player->hasCurrent() ? QStringLiteral("Paused") : QStringLiteral("Stopped");
}

void Mpris::updateMetadata()
{
    QVariantMap md;
    const Song s = m_player->currentSong();
    if (s.valid()) {
        if (s.id != m_trackId) {
            m_trackId = s.id;
            ++m_trackSerial;
        }
        md.insert(QStringLiteral("mpris:trackid"),
                  QVariant::fromValue(QDBusObjectPath(QStringLiteral("/io/github/serlk/slurpdrome/track/%1").arg(m_trackSerial))));
        md.insert(QStringLiteral("mpris:length"), qlonglong(m_player->duration() * 1000));
        md.insert(QStringLiteral("xesam:title"), s.title);
        md.insert(QStringLiteral("xesam:artist"), QStringList{s.artist});
        md.insert(QStringLiteral("xesam:album"), s.album);
        if (s.track > 0)
            md.insert(QStringLiteral("xesam:trackNumber"), s.track);
        if (!s.coverArt.isEmpty()) {
            const QString file = m_covers->path(s.coverArt, Covers::Large);
            if (QFile::exists(file)) {
                md.insert(QStringLiteral("mpris:artUrl"), QUrl::fromLocalFile(file).toString());
            } else {
                // fetch it in the background; the metadata is sent again once the file is there
                QPointer<Mpris> self(this);
                const Covers *covers = m_covers;
                const QString art = s.coverArt, id = s.id;
                QThreadPool::globalInstance()->start([self, covers, art, id] {
                    if (covers->ensure(art, Covers::Large).isEmpty())
                        return;
                    QMetaObject::invokeMethod(qApp, [self, id] {
                        if (self && self->m_trackId == id)
                            self->updateMetadata();
                    }, Qt::QueuedConnection);
                });
            }
        }
    } else {
        m_trackId.clear();
    }
    if (md == m_metadata)
        return;
    const bool hadTrack = !m_metadata.isEmpty();
    m_metadata = md;
    QVariantMap props{{QStringLiteral("Metadata"), m_metadata}, {QStringLiteral("PlaybackStatus"), status()}};
    if (hadTrack != !md.isEmpty()) {
        for (const char *can : {"CanGoNext", "CanGoPrevious", "CanPlay", "CanPause", "CanSeek"})
            props.insert(QLatin1String(can), !md.isEmpty());
    }
    changed(props);
}

void Mpris::changed(const QVariantMap &props)
{
    if (!m_started)
        return;
    QDBusMessage msg = QDBusMessage::createSignal(kPath, QStringLiteral("org.freedesktop.DBus.Properties"),
                                                  QStringLiteral("PropertiesChanged"));
    msg << kPlayerIface << props << QStringList();
    QDBusConnection::sessionBus().send(msg);
}

// ---------------- org.mpris.MediaPlayer2.Player ----------------

QString MprisPlayer::playbackStatus() const { return m->status(); }

QString MprisPlayer::loopStatus() const
{
    switch (m->player()->repeat()) {
    case Player::RepeatAll: return QStringLiteral("Playlist");
    case Player::RepeatOne: return QStringLiteral("Track");
    default: return QStringLiteral("None");
    }
}

void MprisPlayer::setLoopStatus(const QString &s)
{
    m->player()->setRepeat(s == QLatin1String("Playlist") ? Player::RepeatAll
                           : s == QLatin1String("Track") ? Player::RepeatOne : Player::RepeatOff);
}

bool MprisPlayer::shuffle() const { return m->player()->shuffle(); }
void MprisPlayer::setShuffle(bool on) { m->player()->setShuffle(on); }
QVariantMap MprisPlayer::metadata() const { return m->metadata(); }
double MprisPlayer::volume() const { return m->player()->volume(); }
void MprisPlayer::setVolume(double v) { m->player()->setVolume(v); }
qlonglong MprisPlayer::position() const { return m->player()->position() * 1000; }
bool MprisPlayer::hasTrack() const { return m->player()->hasCurrent(); }

void MprisPlayer::Next() { m->player()->next(); }
void MprisPlayer::Previous() { m->player()->previous(); }
void MprisPlayer::Pause() { m->player()->pause(); }
void MprisPlayer::PlayPause() { m->player()->toggle(); }
void MprisPlayer::Stop() { m->player()->stop(); }
void MprisPlayer::Play() { m->player()->play(); }
void MprisPlayer::Seek(qlonglong offsetUs) { m->player()->seekBy(offsetUs / 1000); }

void MprisPlayer::SetPosition(const QDBusObjectPath &trackId, qlonglong positionUs)
{
    // a position for a track that is no longer current must be ignored
    if (trackId == m->metadata().value(QStringLiteral("mpris:trackid")).value<QDBusObjectPath>())
        m->player()->seek(positionUs / 1000);
}
