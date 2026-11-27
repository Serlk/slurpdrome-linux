#pragma once
#include "player/backend.h"
#include "upnp.h"
#include <QElapsedTimer>
#include <QThreadPool>
#include <QTimer>
#include <QVariantList>
#include <functional>
#include <memory>

class Player;
class QUdpSocket;

// Plays on a UPnP / DLNA renderer (a receiver, a network speaker, a TV). The renderer gets
// one track at a time plus the one after it (SetNextAVTransportURI), so that it can go on by
// itself; renderers that ignore "next" are moved on when a track stops.
// Network calls run one after another on a worker; all state lives on the owner's thread.
class DlnaBackend : public Backend
{
    Q_OBJECT
public:
    explicit DlnaBackend(const Renderer &renderer, QObject *parent = nullptr);
    ~DlnaBackend() override;

    void play(const Track &track) override;
    void setNext(const Track &track) override;
    void setPaused(bool paused) override;
    void seek(qint64 ms) override;
    void stop() override;
    void setVolume(float) override {}   // the renderer has a volume of its own: deviceVolume
    void setSpeed(double) override {}
    double speed() const override { return 1.0; }
    quint64 audibleToken() const override { return m_loaded ? m_cur.token : 0; }
    qint64 positionMs() const override;
    qint64 durationMs() const override;
    bool buffering() const override { return m_loaded && !m_paused && !m_playing; }
    bool remote() const override { return true; }

    const Renderer &renderer() const { return m_renderer; }
    int deviceVolume() const { return m_volume; }   // 0 … 100, −1 = the renderer has no volume control
    void setDeviceVolume(int percent);
    // Stops the renderer; what is still on its way to it is finished in the background.
    void shutdown();

Q_SIGNALS:
    void deviceVolumeChanged();

private:
    // Runs `work` on the worker; a failure is reported for `token` unless it is quiet.
    void remoteCall(std::function<void()> work, quint64 token = 0, bool quiet = false);
    void load(qint64 startMs);
    void offerNext();
    void poll();
    void onPoll(int generation, const QString &transport, const Upnp::Position &pos);
    void trackEnded();
    static QString didlOf(const Track &t);
    static bool clipped(const Track &t) { return t.clipStartMs > 0 || t.clipEndMs > 0; }

    Renderer m_renderer;
    std::unique_ptr<QThreadPool> m_worker;
    QTimer m_pollTimer;
    Track m_cur, m_next;
    bool m_loaded = false, m_paused = false, m_playing = false, m_sawPlaying = false, m_polling = false;
    int m_generation = 0;        // bumped by every load: answers to older polls are dropped
    QString m_nextUri;           // what the renderer was told to play next
    qint64 m_position = 0, m_rendererDuration = 0;
    QElapsedTimer m_positionAge;
    int m_volume = -1;
    int m_failures = 0;
};

// Finds renderers on the local network and switches the player between this device and one
// of them.
class Dlna : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantList devices READ devices NOTIFY devicesChanged)   // [{ udn, name, model }]
    Q_PROPERTY(bool scanning READ scanning NOTIFY devicesChanged)
    Q_PROPERTY(QString activeUdn READ activeUdn NOTIFY activeChanged)     // "" = this device
    Q_PROPERTY(QString activeName READ activeName NOTIFY activeChanged)
    Q_PROPERTY(int volume READ volume WRITE setVolume NOTIFY volumeChanged)   // of the renderer; −1 = none
public:
    Dlna(Player *player, Backend *local, QObject *parent = nullptr);
    ~Dlna() override;

    QVariantList devices() const;
    bool scanning() const { return m_scanning; }
    QString activeUdn() const { return m_active ? m_active->renderer().udn : QString(); }
    QString activeName() const { return m_active ? m_active->renderer().name : QString(); }
    int volume() const { return m_active ? m_active->deviceVolume() : -1; }
    void setVolume(int percent);

    // One M-SEARCH round (about three seconds); the list is replaced when it ends.
    Q_INVOKABLE void scan();
    // Plays on this renderer from now on ("" = back on this device); what is playing moves along.
    Q_INVOKABLE void select(const QString &udn);
    // A renderer by the address of its description (no discovery needed). Answers through devices.
    Q_INVOKABLE void addLocation(const QString &url);

Q_SIGNALS:
    void devicesChanged();
    void activeChanged();
    void volumeChanged();

private:
    void describe(const QStringList &locations, bool replace);
    Player *m_player;
    Backend *m_local;
    QList<Renderer> m_devices;
    DlnaBackend *m_active = nullptr;
    bool m_scanning = false;
    QList<QUdpSocket *> m_sockets;
    QStringList m_found;
};
