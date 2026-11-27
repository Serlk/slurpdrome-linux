#include "upnp.h"
#include <QEventLoop>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QThreadStorage>
#include <QTimer>
#include <QUrl>
#include <QXmlStreamReader>

namespace {
const QString kAvt = QStringLiteral("urn:schemas-upnp-org:service:AVTransport:1");
const QString kRc = QStringLiteral("urn:schemas-upnp-org:service:RenderingControl:1");

QNetworkAccessManager &net()
{
    static QThreadStorage<QNetworkAccessManager *> store;
    if (!store.hasLocalData())
        store.setLocalData(new QNetworkAccessManager);
    return *store.localData();
}

// Waits for a reply; renderers are on the local network, so the limits are short.
QByteArray finish(QNetworkReply *reply, int timeoutMs, int *status, QString *error)
{
    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
    timer.start(timeoutMs);
    if (!reply->isFinished())
        loop.exec();
    const bool timedOut = !reply->isFinished();
    if (timedOut)
        reply->abort();
    *status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QByteArray body = reply->readAll();
    if (timedOut)
        *error = QStringLiteral("no answer");
    else if (reply->error() != QNetworkReply::NoError && *status == 0)
        *error = reply->errorString();
    reply->deleteLater();
    return body;
}

QString escape(const QString &s)
{
    QString out = s;
    out.replace(QLatin1Char('&'), QLatin1String("&amp;")).replace(QLatin1Char('<'), QLatin1String("&lt;"))
        .replace(QLatin1Char('>'), QLatin1String("&gt;")).replace(QLatin1Char('"'), QLatin1String("&quot;"))
        .replace(QLatin1Char('\''), QLatin1String("&apos;"));
    return out;
}

QHash<QString, QString> av(const Renderer &r, const QString &action, Upnp::Args args = {})
{
    args.prepend({QStringLiteral("InstanceID"), QStringLiteral("0")});
    return Upnp::soap(r.avTransportUrl, kAvt, action, args);
}
}

QString Upnp::parseLocation(const QString &reply)
{
    const QStringList lines = reply.split(QLatin1Char('\n'));
    for (const QString &raw : lines) {
        const QString line = raw.trimmed();
        if (!line.startsWith(QLatin1String("location:"), Qt::CaseInsensitive))
            continue;
        const QString value = line.mid(9).trimmed();
        return value.startsWith(QLatin1String("http")) ? value : QString();
    }
    return {};
}

Renderer Upnp::parseDescription(const QString &xml, const QString &location)
{
    // A flat walk: devices nest through <deviceList>, each has simple fields and a <serviceList>.
    struct Device {
        QHash<QString, QString> fields;
        QList<QHash<QString, QString>> services;
    };
    QList<Device> done;
    QList<Device> open;
    QString base;
    QHash<QString, QString> service;
    bool inService = false;
    QXmlStreamReader r(xml);
    while (!r.atEnd()) {
        r.readNext();
        const QString name = r.name().toString();
        if (r.isStartElement()) {
            if (name == QLatin1String("device")) {
                open.append(Device());
            } else if (name == QLatin1String("service")) {
                inService = true;
                service.clear();
            } else if (name == QLatin1String("URLBase")) {
                base = r.readElementText().trimmed();
            } else if (name != QLatin1String("deviceList") && name != QLatin1String("serviceList")
                       && name != QLatin1String("iconList") && name != QLatin1String("icon") && !open.isEmpty()) {
                if (inService) {
                    service.insert(name, r.readElementText(QXmlStreamReader::SkipChildElements).trimmed());
                } else if (name == QLatin1String("deviceType") || name == QLatin1String("friendlyName")
                           || name == QLatin1String("manufacturer") || name == QLatin1String("modelName")
                           || name == QLatin1String("UDN")) {
                    open.last().fields.insert(name, r.readElementText(QXmlStreamReader::SkipChildElements).trimmed());
                }
            }
        } else if (r.isEndElement()) {
            if (name == QLatin1String("service") && !open.isEmpty()) {
                open.last().services.append(service);
                inService = false;
            } else if (name == QLatin1String("device") && !open.isEmpty()) {
                done.append(open.takeLast());
            }
        }
    }
    const QUrl baseUrl(base.isEmpty() ? location : base);
    for (const Device &d : std::as_const(done)) {
        if (!d.fields.value(QStringLiteral("deviceType")).contains(QLatin1String("MediaRenderer")))
            continue;
        auto control = [&](const char *type) {
            for (const auto &s : d.services)
                if (s.value(QStringLiteral("serviceType")).contains(QLatin1String(type)) && !s.value(QStringLiteral("controlURL")).isEmpty())
                    return baseUrl.resolved(QUrl(s.value(QStringLiteral("controlURL")))).toString();
            return QString();
        };
        Renderer out;
        out.avTransportUrl = control("AVTransport");
        if (out.avTransportUrl.isEmpty())
            continue;
        out.renderingControlUrl = control("RenderingControl");
        out.udn = d.fields.value(QStringLiteral("UDN"), location);
        out.name = d.fields.value(QStringLiteral("friendlyName"), QUrl(location).host());
        out.model = (d.fields.value(QStringLiteral("manufacturer")) + QLatin1Char(' ') + d.fields.value(QStringLiteral("modelName"))).trimmed();
        out.location = location;
        return out;
    }
    return {};
}

QHash<QString, QString> Upnp::parseResponse(const QString &xml)
{
    QHash<QString, QString> out;
    QXmlStreamReader r(xml);
    int depth = 0;   // Envelope 1, Body 2, the response 3, its arguments 4
    while (!r.atEnd()) {
        r.readNext();
        if (r.isStartElement()) {
            ++depth;
            if (depth == 4) {
                out.insert(r.name().toString(), r.readElementText(QXmlStreamReader::IncludeChildElements));
                --depth;
            }
        } else if (r.isEndElement()) {
            --depth;
        }
    }
    return out;
}

qint64 Upnp::parseTime(const QString &s)
{
    const QStringList p = s.trimmed().split(QLatin1Char(':'));
    if (p.size() != 3)
        return 0;
    bool okH = false, okM = false, okS = false;
    const qint64 h = p.at(0).toLongLong(&okH), m = p.at(1).toLongLong(&okM);
    const double sec = p.at(2).toDouble(&okS);
    return okH && okM && okS ? h * 3600000 + m * 60000 + qint64(sec * 1000) : 0;
}

QString Upnp::formatTime(qint64 ms)
{
    const qint64 t = qMax<qint64>(0, ms) / 1000;
    return QStringLiteral("%1:%2:%3").arg(t / 3600).arg(t / 60 % 60, 2, 10, QLatin1Char('0')).arg(t % 60, 2, 10, QLatin1Char('0'));
}

QString Upnp::didl(const QString &title, const QString &artist, const QString &album, const QString &artUrl,
                   const QString &uri, const QString &mime, qint64 durationMs)
{
    QString x = QStringLiteral("<DIDL-Lite xmlns=\"urn:schemas-upnp-org:metadata-1-0/DIDL-Lite/\" "
                               "xmlns:dc=\"http://purl.org/dc/elements/1.1/\" "
                               "xmlns:upnp=\"urn:schemas-upnp-org:metadata-1-0/upnp/\">"
                               "<item id=\"0\" parentID=\"-1\" restricted=\"1\">");
    x += QStringLiteral("<dc:title>%1</dc:title>").arg(escape(title));
    if (!artist.isEmpty())
        x += QStringLiteral("<dc:creator>%1</dc:creator><upnp:artist>%1</upnp:artist>").arg(escape(artist));
    if (!album.isEmpty())
        x += QStringLiteral("<upnp:album>%1</upnp:album>").arg(escape(album));
    if (!artUrl.isEmpty())
        x += QStringLiteral("<upnp:albumArtURI>%1</upnp:albumArtURI>").arg(escape(artUrl));
    x += QStringLiteral("<upnp:class>object.item.audioItem.musicTrack</upnp:class>");
    x += QStringLiteral("<res protocolInfo=\"http-get:*:%1:*\"%2>%3</res></item></DIDL-Lite>")
             .arg(escape(mime), durationMs > 0 ? QStringLiteral(" duration=\"%1.000\"").arg(formatTime(durationMs)) : QString(),
                  escape(uri));
    return x;
}

Renderer Upnp::describe(const QString &location)
{
    int status = 0;
    QString error;
    QNetworkRequest req{QUrl(location)};
    const QByteArray body = finish(net().get(req), 4000, &status, &error);
    if (!error.isEmpty() || status != 200)
        throw UpnpError{error.isEmpty() ? QStringLiteral("HTTP %1").arg(status) : error};
    const Renderer r = parseDescription(QString::fromUtf8(body), location);
    if (!r.valid())
        throw UpnpError{QStringLiteral("not a media renderer")};
    return r;
}

QHash<QString, QString> Upnp::soap(const QString &url, const QString &service, const QString &action, const Args &args)
{
    QString body = QStringLiteral("<?xml version=\"1.0\" encoding=\"utf-8\"?>"
                                  "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
                                  "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body>"
                                  "<u:%1 xmlns:u=\"%2\">").arg(action, service);
    for (const auto &a : args)
        body += QStringLiteral("<%1>%2</%1>").arg(a.first, escape(a.second));
    body += QStringLiteral("</u:%1></s:Body></s:Envelope>").arg(action);
    QNetworkRequest req{QUrl(url)};
    req.setHeader(QNetworkRequest::ContentTypeHeader, QByteArrayLiteral("text/xml; charset=\"utf-8\""));
    req.setRawHeader("SOAPACTION", QStringLiteral("\"%1#%2\"").arg(service, action).toUtf8());
    int status = 0;
    QString error;
    const QString text = QString::fromUtf8(finish(net().post(req, body.toUtf8()), 6000, &status, &error));
    if (!error.isEmpty())
        throw UpnpError{QStringLiteral("%1: %2").arg(action, error)};
    if (status < 200 || status >= 300) {
        static const QRegularExpression code(QStringLiteral("<errorCode>(\\d+)</errorCode>"));
        const auto m = code.match(text);
        throw UpnpError{QStringLiteral("%1: HTTP %2%3").arg(action).arg(status)
                            .arg(m.hasMatch() ? QStringLiteral(", UPnP error ") + m.captured(1) : QString())};
    }
    return parseResponse(text);
}

void Upnp::setUri(const Renderer &r, const QString &uri, const QString &didl)
{
    av(r, QStringLiteral("SetAVTransportURI"), {{QStringLiteral("CurrentURI"), uri}, {QStringLiteral("CurrentURIMetaData"), didl}});
}
void Upnp::setNextUri(const Renderer &r, const QString &uri, const QString &didl)
{
    av(r, QStringLiteral("SetNextAVTransportURI"), {{QStringLiteral("NextURI"), uri}, {QStringLiteral("NextURIMetaData"), didl}});
}
void Upnp::play(const Renderer &r) { av(r, QStringLiteral("Play"), {{QStringLiteral("Speed"), QStringLiteral("1")}}); }
void Upnp::pause(const Renderer &r) { av(r, QStringLiteral("Pause")); }
void Upnp::stop(const Renderer &r) { av(r, QStringLiteral("Stop")); }
void Upnp::seek(const Renderer &r, qint64 ms)
{
    av(r, QStringLiteral("Seek"), {{QStringLiteral("Unit"), QStringLiteral("REL_TIME")}, {QStringLiteral("Target"), formatTime(ms)}});
}
QString Upnp::transportState(const Renderer &r)
{
    return av(r, QStringLiteral("GetTransportInfo")).value(QStringLiteral("CurrentTransportState"));
}
Upnp::Position Upnp::position(const Renderer &r)
{
    const auto m = av(r, QStringLiteral("GetPositionInfo"));
    return {parseTime(m.value(QStringLiteral("RelTime"))), parseTime(m.value(QStringLiteral("TrackDuration"))),
            m.value(QStringLiteral("TrackURI")).trimmed()};
}
int Upnp::volume(const Renderer &r)
{
    if (r.renderingControlUrl.isEmpty())
        return -1;
    bool ok = false;
    const int v = soap(r.renderingControlUrl, kRc, QStringLiteral("GetVolume"),
                       {{QStringLiteral("InstanceID"), QStringLiteral("0")}, {QStringLiteral("Channel"), QStringLiteral("Master")}})
                      .value(QStringLiteral("CurrentVolume")).toInt(&ok);
    return ok ? v : -1;
}
void Upnp::setVolume(const Renderer &r, int percent)
{
    if (r.renderingControlUrl.isEmpty())
        return;
    soap(r.renderingControlUrl, kRc, QStringLiteral("SetVolume"),
         {{QStringLiteral("InstanceID"), QStringLiteral("0")}, {QStringLiteral("Channel"), QStringLiteral("Master")},
          {QStringLiteral("DesiredVolume"), QString::number(qBound(0, percent, 100))}});
}
