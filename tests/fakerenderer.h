// A UPnP MediaRenderer for the tests: answers the description and the AVTransport /
// RenderingControl actions and "plays" by the clock — every track lasts trackMs.
#pragma once
#include <QElapsedTimer>
#include <QRegularExpression>
#include <QTcpServer>
#include <QTcpSocket>

class FakeRenderer : public QObject
{
public:
    int trackMs = 1500;
    bool supportsNext = true;       // false: SetNextAVTransportURI is accepted and ignored
    int volume = 40;
    QString uri, nextUri, state = QStringLiteral("NO_MEDIA_PRESENT");
    QStringList calls;              // "Play", "SetAVTransportURI <uri>", "Seek 0:00:01", …

    explicit FakeRenderer(QObject *parent = nullptr) : QObject(parent)
    {
        connect(&m_server, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket *s = m_server.nextPendingConnection()) {
                connect(s, &QTcpSocket::readyRead, this, [this, s] { onData(s); });
                connect(s, &QTcpSocket::disconnected, this, [this, s] {
                    m_buf.remove(s);
                    s->deleteLater();
                });
            }
        });
        m_server.listen(QHostAddress::LocalHost);
    }
    QString location() const { return QStringLiteral("http://127.0.0.1:%1/desc.xml").arg(m_server.serverPort()); }
    qint64 positionMs()
    {
        advance();
        return m_base + (state == QLatin1String("PLAYING") ? m_clock.elapsed() : 0);
    }

private:
    // before the server: its sockets report "disconnected" while it is destroyed, and the
    // handler still looks into this
    QHash<QTcpSocket *, QByteArray> m_buf;
    QTcpServer m_server;
    QElapsedTimer m_clock;
    qint64 m_base = 0;

    // What the clock did since the last request: the track ran out, the next one began.
    void advance()
    {
        if (state != QLatin1String("PLAYING") || m_base + m_clock.elapsed() < trackMs)
            return;
        if (supportsNext && !nextUri.isEmpty()) {
            uri = nextUri;
            nextUri.clear();
            m_base = 0;
            m_clock.restart();
        } else {
            state = QStringLiteral("STOPPED");
            m_base = 0;
        }
    }
    static QString arg(const QString &body, const char *name)
    {
        const QRegularExpression re(QStringLiteral("<%1>(.*?)</%1>").arg(QLatin1String(name)),
                                    QRegularExpression::DotMatchesEverythingOption);
        QString v = re.match(body).captured(1);
        v.replace(QLatin1String("&lt;"), QLatin1String("<")).replace(QLatin1String("&gt;"), QLatin1String(">"))
            .replace(QLatin1String("&quot;"), QLatin1String("\"")).replace(QLatin1String("&apos;"), QLatin1String("'"))
            .replace(QLatin1String("&amp;"), QLatin1String("&"));
        return v;
    }
    static QString time(qint64 ms)
    {
        const qint64 t = ms / 1000;
        return QStringLiteral("%1:%2:%3").arg(t / 3600).arg(t / 60 % 60, 2, 10, QLatin1Char('0')).arg(t % 60, 2, 10, QLatin1Char('0'));
    }
    void send(QTcpSocket *s, int status, const QByteArray &body)
    {
        s->write("HTTP/1.1 " + QByteArray::number(status) + (status == 200 ? " OK" : " Error")
                 + "\r\nContent-Type: text/xml; charset=\"utf-8\"\r\nContent-Length: " + QByteArray::number(body.size())
                 + "\r\n\r\n" + body);
    }
    void answer(QTcpSocket *s, const QString &service, const QString &action, const QString &args = {})
    {
        send(s, 200,
             QStringLiteral("<?xml version=\"1.0\"?><s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\"><s:Body>"
                            "<u:%1Response xmlns:u=\"urn:schemas-upnp-org:service:%2:1\">%3</u:%1Response></s:Body></s:Envelope>")
                 .arg(action, service, args).toUtf8());
    }
    void onData(QTcpSocket *s)
    {
        QByteArray &buf = m_buf[s];
        buf += s->readAll();
        for (;;) {
            const qsizetype end = buf.indexOf("\r\n\r\n");
            if (end < 0)
                return;
            const QByteArray head = buf.left(end);
            qsizetype length = 0;
            QByteArray soapAction;
            const QList<QByteArray> lines = head.split('\n');
            for (const QByteArray &l : lines) {
                if (l.toLower().startsWith("content-length:"))
                    length = l.mid(15).trimmed().toLongLong();
                if (l.toLower().startsWith("soapaction:"))
                    soapAction = l.mid(11).trimmed();
            }
            if (buf.size() < end + 4 + length)
                return;
            const QString body = QString::fromUtf8(buf.mid(end + 4, length));
            buf.remove(0, end + 4 + length);
            const QByteArray path = lines.value(0).trimmed().split(' ').value(1);
            const QString action = QString::fromLatin1(soapAction).remove(QLatin1Char('"')).section(QLatin1Char('#'), 1);
            if (path == "/desc.xml")
                send(s, 200,
                     "<?xml version=\"1.0\"?><root xmlns=\"urn:schemas-upnp-org:device-1-0\"><device>"
                     "<deviceType>urn:schemas-upnp-org:device:MediaServer:1</deviceType><friendlyName>Box</friendlyName>"
                     "<UDN>uuid:box</UDN><deviceList><device>"
                     "<deviceType>urn:schemas-upnp-org:device:MediaRenderer:1</deviceType>"
                     "<friendlyName>Living Room</friendlyName><manufacturer>Acme</manufacturer><modelName>Speaker 5</modelName>"
                     "<UDN>uuid:fake-renderer</UDN>"
                     "<iconList><icon><mimetype>image/png</mimetype><url>/icon.png</url></icon></iconList>"
                     "<serviceList><service><serviceType>urn:schemas-upnp-org:service:RenderingControl:1</serviceType>"
                     "<controlURL>/rc</controlURL></service>"
                     "<service><serviceType>urn:schemas-upnp-org:service:AVTransport:1</serviceType>"
                     "<controlURL>av</controlURL></service></serviceList>"
                     "</device></deviceList></device></root>");
            else if (path == "/av")
                transport(s, action, body);
            else if (path == "/rc")
                rendering(s, action, body);
            else
                send(s, 404, "<nothing/>");
        }
    }
    void transport(QTcpSocket *s, const QString &action, const QString &body)
    {
        advance();
        const QString svc = QStringLiteral("AVTransport");
        if (action == QLatin1String("SetAVTransportURI")) {
            uri = arg(body, "CurrentURI");
            nextUri.clear();
            m_base = 0;
            state = QStringLiteral("STOPPED");
            calls << action + QLatin1Char(' ') + uri;
        } else if (action == QLatin1String("SetNextAVTransportURI")) {
            nextUri = arg(body, "NextURI");
            calls << action + QLatin1Char(' ') + nextUri;
        } else if (action == QLatin1String("Play")) {
            if (uri.isEmpty()) {
                send(s, 500, "<s:Envelope><s:Body><s:Fault><detail><UPnPError><errorCode>701</errorCode></UPnPError>"
                             "</detail></s:Fault></s:Body></s:Envelope>");
                return;
            }
            if (state != QLatin1String("PLAYING"))
                m_clock.restart();
            state = QStringLiteral("PLAYING");
            calls << action;
        } else if (action == QLatin1String("Pause")) {
            if (state == QLatin1String("PLAYING"))
                m_base += m_clock.elapsed();
            state = QStringLiteral("PAUSED_PLAYBACK");
            calls << action;
        } else if (action == QLatin1String("Stop")) {
            state = QStringLiteral("STOPPED");
            m_base = 0;
            calls << action;
        } else if (action == QLatin1String("Seek")) {
            const QStringList p = arg(body, "Target").split(QLatin1Char(':'));
            m_base = (p.value(0).toLongLong() * 3600 + p.value(1).toLongLong() * 60 + p.value(2).toLongLong()) * 1000;
            m_clock.restart();
            calls << action + QLatin1Char(' ') + arg(body, "Target");
        } else if (action == QLatin1String("GetTransportInfo")) {
            answer(s, svc, action,
                   QStringLiteral("<CurrentTransportState>%1</CurrentTransportState>"
                                  "<CurrentTransportStatus>OK</CurrentTransportStatus><CurrentSpeed>1</CurrentSpeed>").arg(state));
            return;
        } else if (action == QLatin1String("GetPositionInfo")) {
            QString escaped = uri;
            escaped.replace(QLatin1Char('&'), QLatin1String("&amp;"));
            const qint64 pos = positionMs();
            answer(s, svc, action,
                   QStringLiteral("<Track>1</Track><TrackDuration>%1</TrackDuration><TrackURI>%2</TrackURI><RelTime>%3.%4</RelTime>")
                       .arg(time(trackMs), escaped, time(pos)).arg(pos % 1000, 3, 10, QLatin1Char('0')));
            return;
        }
        answer(s, svc, action);
    }
    void rendering(QTcpSocket *s, const QString &action, const QString &body)
    {
        if (action == QLatin1String("GetVolume")) {
            answer(s, QStringLiteral("RenderingControl"), action, QStringLiteral("<CurrentVolume>%1</CurrentVolume>").arg(volume));
            return;
        }
        if (action == QLatin1String("SetVolume")) {
            volume = arg(body, "DesiredVolume").toInt();
            calls << QStringLiteral("SetVolume %1").arg(volume);
        }
        answer(s, QStringLiteral("RenderingControl"), action);
    }
};
