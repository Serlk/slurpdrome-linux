#pragma once
#include <QHash>
#include <QList>
#include <QPair>
#include <QString>

// The parts of UPnP AV a controller needs: describing a MediaRenderer and driving its
// AVTransport and RenderingControl services over SOAP. Blocking; every thread that uses it
// gets its own network access manager.

struct Renderer {
    QString udn, name, model, location, avTransportUrl, renderingControlUrl;
    bool valid() const { return !avTransportUrl.isEmpty(); }
};

struct UpnpError {
    QString message;
};

namespace Upnp {
using Args = QList<QPair<QString, QString>>;

// LOCATION of an SSDP reply (header names vary in case between devices); empty if none.
QString parseLocation(const QString &reply);
// Finds the MediaRenderer device (it may be nested) and its control URLs.
Renderer parseDescription(const QString &xml, const QString &location);
// The arguments of an <u:…Response> as a flat map.
QHash<QString, QString> parseResponse(const QString &xml);
// "H:MM:SS(.fff)" ↔ milliseconds; NOT_IMPLEMENTED and the like are 0.
qint64 parseTime(const QString &s);
QString formatTime(qint64 ms);
// DIDL-Lite for one track, so that renderers show title, artist and cover.
QString didl(const QString &title, const QString &artist, const QString &album, const QString &artUrl,
             const QString &uri, const QString &mime, qint64 durationMs);

Renderer describe(const QString &location);   // throws UpnpError
// One SOAP call; returns the response arguments, throws UpnpError on a fault.
QHash<QString, QString> soap(const QString &url, const QString &service, const QString &action, const Args &args);

struct Position {
    qint64 positionMs = 0, durationMs = 0;
    QString trackUri;
};
// AVTransport
void setUri(const Renderer &r, const QString &uri, const QString &didl);
void setNextUri(const Renderer &r, const QString &uri, const QString &didl);
void play(const Renderer &r);
void pause(const Renderer &r);
void stop(const Renderer &r);
void seek(const Renderer &r, qint64 ms);
QString transportState(const Renderer &r);   // PLAYING, PAUSED_PLAYBACK, STOPPED, TRANSITIONING, NO_MEDIA_PRESENT
Position position(const Renderer &r);
// RenderingControl; -1 / nothing when the renderer has none
int volume(const Renderer &r);
void setVolume(const Renderer &r, int percent);
}
