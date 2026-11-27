#include "dlna.h"
#include "player/player.h"
#include <QCoreApplication>
#include <QLoggingCategory>
#include <QNetworkInterface>
#include <QPointer>
#include <QThread>
#include <QUdpSocket>

Q_LOGGING_CATEGORY(lcDlna, "slurpdrome.dlna")

// ---------------- the renderer as a backend ----------------

DlnaBackend::DlnaBackend(const Renderer &renderer, QObject *parent) : Backend(parent), m_renderer(renderer)
{
    m_worker = std::make_unique<QThreadPool>();
    m_worker->setMaxThreadCount(1);   // the renderer hears one thing at a time, in order
    m_worker->setExpiryTimeout(-1);
    m_pollTimer.setInterval(1000);
    connect(&m_pollTimer, &QTimer::timeout, this, &DlnaBackend::poll);
    m_positionAge.start();
    QPointer<DlnaBackend> self(this);
    const Renderer r = m_renderer;
    remoteCall([self, r] {
        const int v = Upnp::volume(r);
        QMetaObject::invokeMethod(qApp, [self, v] {
            if (!self)
                return;
            self->m_volume = v;
            Q_EMIT self->deviceVolumeChanged();
        }, Qt::QueuedConnection);
    }, 0, true);
}

DlnaBackend::~DlnaBackend() { shutdown(); }

void DlnaBackend::shutdown()
{
    m_pollTimer.stop();
    if (!m_worker)
        return;
    if (m_loaded) {
        m_loaded = false;
        const Renderer r = m_renderer;
        remoteCall([r] { Upnp::stop(r); }, 0, true);
    }
    // Waiting here would freeze the interface for as long as the renderer takes to answer.
    if (QThreadPool *worker = m_worker.release())
        QThreadPool::globalInstance()->start([worker] {
            worker->waitForDone();
            delete worker;
        });
}

void DlnaBackend::remoteCall(std::function<void()> work, quint64 token, bool quiet)
{
    QPointer<DlnaBackend> self(this);
    const QString name = m_renderer.name;
    if (!m_worker)
        return;
    m_worker->start([self, work = std::move(work), token, quiet, name] {
        try {
            work();
            QMetaObject::invokeMethod(qApp, [self] {
                if (self)
                    self->m_failures = 0;
            }, Qt::QueuedConnection);
        } catch (const UpnpError &e) {
            qCWarning(lcDlna) << name << e.message;
            if (quiet)
                return;
            const QString message = QStringLiteral("%1: %2").arg(name, e.message);
            QMetaObject::invokeMethod(qApp, [self, token, message] {
                // one lost command is not the end; several in a row are
                if (self && ++self->m_failures >= 3) {
                    self->m_failures = 0;
                    Q_EMIT self->failed(token ? token : self->m_cur.token, message);
                }
            }, Qt::QueuedConnection);
        }
    });
}

QString DlnaBackend::didlOf(const Track &t)
{
    return Upnp::didl(t.title, t.artist, t.album, t.artUrl, t.url, t.mime, clipped(t) ? 0 : t.durationMs);
}

void DlnaBackend::play(const Track &track)
{
    m_cur = track;
    m_next = Track();
    load(track.startMs);
}

// Puts the current track on the renderer, starting at `startMs`.
void DlnaBackend::load(qint64 startMs)
{
    ++m_generation;
    m_loaded = true;
    m_playing = m_sawPlaying = false;
    m_rendererDuration = 0;
    m_nextUri.clear();
    m_position = startMs;
    m_positionAge.restart();
    m_pollTimer.start();
    const Renderer r = m_renderer;
    const Track t = m_cur;
    const bool playNow = !m_paused;
    const qint64 seekTo = startMs + t.clipStartMs;
    remoteCall([r, t, playNow, seekTo] {
        try {
            Upnp::stop(r);   // some renderers refuse a new URI while playing
        } catch (const UpnpError &) {
        }
        Upnp::setUri(r, t.url, didlOf(t));
        if (playNow)
            Upnp::play(r);
        if (seekTo > 0) {
            // most renderers accept Seek only once the stream is open
            for (int attempt = 0; attempt < 20; ++attempt) {
                QString state;
                try {
                    state = Upnp::transportState(r);
                } catch (const UpnpError &) {
                }
                if (state == QLatin1String("PLAYING") || state == QLatin1String("PAUSED_PLAYBACK"))
                    break;
                QThread::msleep(250);
            }
            Upnp::seek(r, seekTo);
        }
    }, t.token);
}

void DlnaBackend::setNext(const Track &track)
{
    m_next = track;
    if (track.token == 0) {
        // the end of the queue: a stale "next" must not make the renderer run past it
        if (!m_nextUri.isEmpty()) {
            m_nextUri.clear();
            const Renderer r = m_renderer;
            remoteCall([r] { Upnp::setNextUri(r, QString(), QString()); }, 0, true);
        }
        return;
    }
    offerNext();
}

// Tells the renderer what comes next, once it is playing: then it continues on its own.
void DlnaBackend::offerNext()
{
    if (!m_loaded || !m_sawPlaying || m_next.token == 0 || m_next.url == m_nextUri)
        return;
    if (clipped(m_cur) || clipped(m_next))
        return;   // a slice of an album image needs a seek: it cannot be queued
    m_nextUri = m_next.url;
    const Renderer r = m_renderer;
    const Track t = m_next;
    remoteCall([r, t] { Upnp::setNextUri(r, t.url, didlOf(t)); }, 0, true);
}

void DlnaBackend::setPaused(bool paused)
{
    if (m_paused == paused)
        return;
    m_paused = paused;
    if (!m_loaded)
        return;
    m_position = positionMs();
    m_positionAge.restart();
    if (paused)
        m_playing = false;
    const Renderer r = m_renderer;
    remoteCall([r, paused] { paused ? Upnp::pause(r) : Upnp::play(r); });
}

void DlnaBackend::seek(qint64 ms)
{
    m_position = qMax<qint64>(0, ms);
    m_positionAge.restart();
    if (!m_loaded)
        return;
    const Renderer r = m_renderer;
    const qint64 target = m_position + m_cur.clipStartMs;
    remoteCall([r, target] { Upnp::seek(r, target); });
}

void DlnaBackend::stop()
{
    ++m_generation;
    m_pollTimer.stop();
    m_playing = false;
    m_nextUri.clear();
    m_next = Track();
    if (!m_loaded)
        return;
    m_loaded = false;
    const Renderer r = m_renderer;
    remoteCall([r] { Upnp::stop(r); }, 0, true);
}

qint64 DlnaBackend::positionMs() const
{
    // between two polls the position runs on by the clock
    return m_playing ? m_position + m_positionAge.elapsed() : m_position;
}

qint64 DlnaBackend::durationMs() const
{
    if (m_cur.clipEndMs > 0)
        return m_cur.clipEndMs - m_cur.clipStartMs;
    const qint64 whole = m_rendererDuration > 0 ? m_rendererDuration : m_cur.durationMs;
    return qMax<qint64>(0, whole - m_cur.clipStartMs);
}

void DlnaBackend::setDeviceVolume(int percent)
{
    if (m_volume < 0)
        return;
    m_volume = qBound(0, percent, 100);
    Q_EMIT deviceVolumeChanged();
    const Renderer r = m_renderer;
    const int v = m_volume;
    remoteCall([r, v] { Upnp::setVolume(r, v); }, 0, true);
}

void DlnaBackend::poll()
{
    if (!m_loaded || m_polling || !m_worker)
        return;
    m_polling = true;
    QPointer<DlnaBackend> self(this);
    const Renderer r = m_renderer;
    const int generation = m_generation;
    m_worker->start([self, r, generation] {
        QString transport;
        Upnp::Position pos;
        bool ok = true;
        try {
            transport = Upnp::transportState(r);
            pos = Upnp::position(r);
        } catch (const UpnpError &) {
            ok = false;
        }
        QMetaObject::invokeMethod(qApp, [self, ok, generation, transport, pos] {
            if (!self)
                return;
            self->m_polling = false;
            if (ok)
                self->onPoll(generation, transport, pos);
        }, Qt::QueuedConnection);
    });
}

void DlnaBackend::onPoll(int generation, const QString &transport, const Upnp::Position &pos)
{
    if (generation != m_generation || !m_loaded)
        return;
    // the renderer moved on to the track it was given as "next"
    if (!m_nextUri.isEmpty() && pos.trackUri == m_nextUri && m_next.token != 0) {
        qCInfo(lcDlna) << m_renderer.name << "went on by itself";
        m_cur = m_next;
        m_next = Track();
        m_nextUri.clear();
        m_rendererDuration = 0;
        m_position = pos.positionMs;
        m_positionAge.restart();
        Q_EMIT started(m_cur.token);
    }
    if (pos.durationMs > 0)
        m_rendererDuration = pos.durationMs;
    if (transport == QLatin1String("PLAYING")) {
        const bool first = !m_sawPlaying;
        m_sawPlaying = m_playing = true;
        m_position = qMax<qint64>(0, pos.positionMs - m_cur.clipStartMs);
        m_positionAge.restart();
        if (first)
            Q_EMIT started(m_cur.token);
        offerNext();
        if (m_cur.clipEndMs > 0 && pos.positionMs >= m_cur.clipEndMs - 400)
            trackEnded();
    } else if (transport == QLatin1String("PAUSED_PLAYBACK")) {
        m_playing = false;
        m_position = qMax<qint64>(0, pos.positionMs - m_cur.clipStartMs);
        m_positionAge.restart();
    } else if (transport == QLatin1String("TRANSITIONING")) {
        m_playing = false;
    } else if (transport == QLatin1String("STOPPED") || transport == QLatin1String("NO_MEDIA_PRESENT")) {
        m_playing = false;
        if (m_sawPlaying && !m_paused)
            trackEnded();
    }
}

void DlnaBackend::trackEnded()
{
    if (m_next.token == 0) {
        ++m_generation;
        m_loaded = m_playing = false;
        m_pollTimer.stop();
        m_position = 0;
        Q_EMIT finished();
        return;
    }
    // the renderer did not take (or was not given) the next track: hand it over now
    m_cur = m_next;
    m_next = Track();
    load(0);
    Q_EMIT started(m_cur.token);
}

// ---------------- discovery and switching ----------------

Dlna::Dlna(Player *player, Backend *local, QObject *parent) : QObject(parent), m_player(player), m_local(local) {}

Dlna::~Dlna()
{
    if (m_active) {
        m_player->setBackend(m_local);
        delete m_active;
    }
}

QVariantList Dlna::devices() const
{
    QVariantList out;
    for (const Renderer &r : m_devices)
        out.append(QVariantMap{{QStringLiteral("udn"), r.udn}, {QStringLiteral("name"), r.name}, {QStringLiteral("model"), r.model}});
    return out;
}

void Dlna::scan()
{
    if (m_scanning)
        return;
    m_scanning = true;
    m_found.clear();
    Q_EMIT devicesChanged();
    static const QByteArray probe = "M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 2\r\n"
                                    "ST: urn:schemas-upnp-org:device:MediaRenderer:1\r\n\r\n";
    // one socket per network the device is on: renderers live on the LAN, whatever the default route is
    const auto interfaces = QNetworkInterface::allInterfaces();
    for (const QNetworkInterface &nif : interfaces) {
        const auto flags = nif.flags();
        if (!(flags & QNetworkInterface::IsUp) || !(flags & QNetworkInterface::CanMulticast) || (flags & QNetworkInterface::IsLoopBack))
            continue;
        for (const QNetworkAddressEntry &entry : nif.addressEntries()) {
            if (entry.ip().protocol() != QAbstractSocket::IPv4Protocol)
                continue;
            auto *socket = new QUdpSocket(this);
            if (!socket->bind(entry.ip(), 0)) {
                delete socket;
                continue;
            }
            socket->setMulticastInterface(nif);
            connect(socket, &QUdpSocket::readyRead, this, [this, socket] {
                while (socket->hasPendingDatagrams()) {
                    QByteArray data(int(socket->pendingDatagramSize()), Qt::Uninitialized);
                    socket->readDatagram(data.data(), data.size());
                    const QString location = Upnp::parseLocation(QString::fromLatin1(data));
                    if (!location.isEmpty() && !m_found.contains(location))
                        m_found << location;
                }
            });
            // twice: UDP loses packets, and some devices ignore the first probe
            socket->writeDatagram(probe, QHostAddress(QStringLiteral("239.255.255.250")), 1900);
            socket->writeDatagram(probe, QHostAddress(QStringLiteral("239.255.255.250")), 1900);
            m_sockets << socket;
        }
    }
    QTimer::singleShot(3500, this, [this] {
        qDeleteAll(m_sockets);
        m_sockets.clear();
        describe(m_found, true);
    });
}

void Dlna::addLocation(const QString &url) { describe({url}, false); }

void Dlna::describe(const QStringList &locations, bool replace)
{
    QPointer<Dlna> self(this);
    QThreadPool::globalInstance()->start([self, locations, replace] {
        QList<Renderer> found;
        for (const QString &location : locations) {
            try {
                const Renderer r = Upnp::describe(location);
                if (std::none_of(found.cbegin(), found.cend(), [&](const Renderer &o) { return o.udn == r.udn; }))
                    found << r;
            } catch (const UpnpError &e) {
                qCDebug(lcDlna) << "describe" << location << e.message;
            }
        }
        std::sort(found.begin(), found.end(), [](const Renderer &a, const Renderer &b) { return a.name.toLower() < b.name.toLower(); });
        QMetaObject::invokeMethod(qApp, [self, found, replace] {
            if (!self)
                return;
            QList<Renderer> list = found;
            // the one in use stays listed even when it did not answer this round
            const QList<Renderer> keep = replace ? (self->m_active ? QList<Renderer>{self->m_active->renderer()} : QList<Renderer>())
                                                 : self->m_devices;
            for (const Renderer &r : keep)
                if (std::none_of(list.cbegin(), list.cend(), [&](const Renderer &o) { return o.udn == r.udn; }))
                    list << r;
            self->m_devices = list;
            if (replace)
                self->m_scanning = false;
            qCInfo(lcDlna) << "renderers:" << list.size();
            Q_EMIT self->devicesChanged();
        }, Qt::QueuedConnection);
    });
}

void Dlna::select(const QString &udn)
{
    if (udn == activeUdn())
        return;
    DlnaBackend *old = m_active;
    m_active = nullptr;
    if (!udn.isEmpty()) {
        for (const Renderer &r : std::as_const(m_devices))
            if (r.udn == udn) {
                m_active = new DlnaBackend(r, this);
                connect(m_active, &DlnaBackend::deviceVolumeChanged, this, &Dlna::volumeChanged);
            }
    }
    m_player->setBackend(m_active ? static_cast<Backend *>(m_active) : m_local);
    if (old) {
        old->shutdown();
        old->deleteLater();
    }
    Q_EMIT activeChanged();
    Q_EMIT volumeChanged();
}

void Dlna::setVolume(int percent)
{
    if (m_active)
        m_active->setDeviceVolume(percent);
}
