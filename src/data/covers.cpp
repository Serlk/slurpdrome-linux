#include "covers.h"
#include "core/gid.h"
#include "database.h"
#include "localscan.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QImageReader>
#include <QSaveFile>

Covers::Covers(const SourceStore *sources, const QString &cacheDir) : m_sources(sources), m_dir(cacheDir)
{
    QDir().mkpath(m_dir);
}

QString Covers::path(const QString &coverArt, int size) const
{
    const QByteArray hash = QCryptographicHash::hash(coverArt.toUtf8(), QCryptographicHash::Sha1).toHex().left(24);
    return QStringLiteral("%1/%2_%3").arg(m_dir, QString::fromLatin1(hash)).arg(size);
}

QString Covers::ensure(const QString &coverArt, int size) const
{
    if (coverArt.isEmpty())
        return {};
    const QString file = path(coverArt, size);
    if (QFile::exists(file))
        return file;
    if (Gid::isLocal(coverArt)) {
        // a file on the device: its embedded picture, or the cover lying next to it
        QSqlDatabase db = Database::get();
        QSqlQuery q = Database::exec(db, QStringLiteral("SELECT path FROM songs WHERE id = ?"), {coverArt});
        if (!q.next())
            return {};
        const QByteArray picture = LocalScan::cover(q.value(0).toString());
        if (picture.isEmpty())
            return {};
        QSaveFile out(file);
        if (!out.open(QIODevice::WriteOnly) || out.write(picture) != picture.size() || !out.commit())
            return {};
        return file;
    }
    Credentials creds;
    if (!m_sources->credentialsFor(coverArt, &creds))
        return {};
    try {
        SubsonicClient api(creds);
        const QByteArray bytes = api.fetch(SubsonicClient::coverArtUrl(creds, Gid::raw(coverArt), size), 20000);
        if (bytes.isEmpty() || bytes.startsWith('{'))   // a JSON error instead of a picture
            return {};
        QSaveFile out(file);
        if (!out.open(QIODevice::WriteOnly) || out.write(bytes) != bytes.size() || !out.commit())
            return {};
        return file;
    } catch (const SubsonicError &) {
        return {};
    }
}

namespace {
class CoverResponse : public QQuickImageResponse, public QRunnable
{
public:
    CoverResponse(const Covers *covers, const QString &id, const QSize &size) : m_covers(covers), m_id(id), m_size(size)
    {
        setAutoDelete(false);   // the QML engine owns the response
    }
    void run() override
    {
        m_image = CoverProvider::load(m_covers, m_id, m_size);
        Q_EMIT finished();
    }
    QQuickTextureFactory *textureFactory() const override { return QQuickTextureFactory::textureFactoryForImage(m_image); }
    QString errorString() const override { return m_image.isNull() ? QStringLiteral("no cover") : QString(); }

private:
    const Covers *m_covers;
    QString m_id;
    QSize m_size;
    QImage m_image;
};
}

CoverProvider::CoverProvider(const Covers *covers) : m_covers(covers)
{
    m_pool.setMaxThreadCount(4);
}

CoverProvider::~CoverProvider()
{
    m_pool.clear();
    m_pool.waitForDone();
}

QQuickImageResponse *CoverProvider::requestImageResponse(const QString &id, const QSize &requestedSize)
{
    auto *response = new CoverResponse(m_covers, id, requestedSize);
    m_pool.start(response);
    return response;
}

namespace {
QImage loadOne(const Covers *covers, const QString &id, int want)
{
    const int bucket = want > 0 && want <= 360 ? Covers::Small : Covers::Large;
    QString file = covers->path(id, bucket);
    if (!QFile::exists(file)) {
        // a bigger copy that is already here beats a download
        const QString large = covers->path(id, Covers::Large);
        file = bucket == Covers::Small && QFile::exists(large) ? large : covers->ensure(id, bucket);
    }
    QImage img;
    if (!file.isEmpty()) {
        QImageReader reader(file);
        reader.setAutoTransform(true);
        if (want > 0) {
            const QSize full = reader.size();
            if (full.isValid() && (full.width() > want || full.height() > want))
                reader.setScaledSize(full.scaled(want, want, Qt::KeepAspectRatioByExpanding));
        }
        img = reader.read();
    }
    return img;
}

// Centre-crops to a square of `side` pixels.
QImage square(const QImage &img, int side)
{
    if (img.isNull())
        return img;
    const QImage scaled = img.scaled(side, side, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    return scaled.copy((scaled.width() - side) / 2, (scaled.height() - side) / 2, side, side);
}

// Rounded corners are baked into the picture: a list of a hundred covers then costs nothing
// extra to draw (no clipping, no off-screen layers).
QImage rounded(const QImage &img, int percent)
{
    if (img.isNull() || percent <= 0)
        return img;
    QImage out(img.size(), QImage::Format_ARGB32_Premultiplied);
    out.fill(Qt::transparent);
    QPainter p(&out);
    p.setRenderHint(QPainter::Antialiasing);
    QPainterPath path;
    const qreal r = qMin(img.width(), img.height()) * percent / 100.0;
    path.addRoundedRect(QRectF(QPointF(0, 0), QSizeF(img.size())), r, r);
    p.setClipPath(path);
    p.drawImage(0, 0, img);
    return out;
}
}

QImage CoverProvider::load(const Covers *covers, const QString &request, const QSize &requestedSize)
{
    QString id = request;
    int radius = 0;
    const int mark = request.indexOf(QLatin1Char('?'));
    if (mark >= 0) {
        id = request.left(mark);
        for (const QString &opt : request.mid(mark + 1).split(QLatin1Char('&')))
            if (opt.startsWith(QLatin1String("r=")))
                radius = opt.mid(2).toInt();
    }
    const int want = qMax(requestedSize.width(), requestedSize.height());
    QImage img;
    if (id.startsWith(QLatin1String("mix:"))) {
        // four covers in a 2 × 2 collage; fewer than four repeat
        const QStringList arts = id.mid(4).split(QLatin1Char('|'), Qt::SkipEmptyParts);
        const int side = want > 0 ? want : 400, half = side / 2;
        QList<QImage> tiles;
        for (const QString &art : arts) {
            const QImage tile = square(loadOne(covers, art, half), half);
            if (!tile.isNull())
                tiles << tile;
        }
        if (!tiles.isEmpty()) {
            img = QImage(half * 2, half * 2, QImage::Format_ARGB32_Premultiplied);
            QPainter p(&img);
            for (int i = 0; i < 4; ++i)
                p.drawImage((i % 2) * half, (i / 2) * half, tiles.at(i % tiles.size()));
        }
    } else {
        img = loadOne(covers, id, want);
        // round at the size it is shown at: corners rounded on a small picture and then scaled
        // up would come out blurred
        if (radius > 0 && !img.isNull())
            img = square(img, want > 0 ? qMin(want, 1600) : qMin(img.width(), img.height()));
    }
    return rounded(img, radius);
}

// ---------------- ArtColor ----------------

namespace {
const Covers *g_covers = nullptr;
}

void ArtColor::setCovers(const Covers *covers) { g_covers = covers; }

// The most "present" vivid hue: pixels vote for one of 24 hue buckets with their saturation
// and brightness; the winner's average colour is returned. Grey covers give their mean grey.
QColor ArtColor::compute(const QImage &image)
{
    if (image.isNull())
        return {};
    const QImage small = image.scaled(32, 32, Qt::IgnoreAspectRatio, Qt::FastTransformation).convertToFormat(QImage::Format_RGB32);
    struct Bucket { double weight = 0, r = 0, g = 0, b = 0; } buckets[24];
    double grey[3] = {0, 0, 0};
    for (int y = 0; y < small.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(small.constScanLine(y));
        for (int x = 0; x < small.width(); ++x) {
            const QColor c = QColor::fromRgb(line[x]);
            grey[0] += c.red();
            grey[1] += c.green();
            grey[2] += c.blue();
            const float s = c.hsvSaturationF(), v = c.valueF();
            if (c.hsvHue() < 0 || s < 0.15f || v < 0.15f)
                continue;
            const double w = double(s) * s * v;
            Bucket &b = buckets[(c.hsvHue() / 15) % 24];
            b.weight += w;
            b.r += c.red() * w;
            b.g += c.green() * w;
            b.b += c.blue() * w;
        }
    }
    const Bucket *best = nullptr;
    for (const Bucket &b : buckets)
        if (!best || b.weight > best->weight)
            best = &b;
    const double n = small.width() * small.height();
    if (!best || best->weight < n * 0.01)
        return QColor(int(grey[0] / n), int(grey[1] / n), int(grey[2] / n));
    return QColor(int(best->r / best->weight), int(best->g / best->weight), int(best->b / best->weight));
}

void ArtColor::setArt(const QString &art)
{
    if (m_art == art)
        return;
    m_art = art;
    Q_EMIT artChanged();
    if (art.isEmpty() || !g_covers) {
        if (m_color.isValid()) {
            m_color = QColor();
            Q_EMIT colorChanged();
        }
        return;
    }
    QPointer<ArtColor> self(this);
    const Covers *covers = g_covers;
    QThreadPool::globalInstance()->start([self, covers, art] {
        const QColor color = compute(loadOne(covers, art, 64));
        QMetaObject::invokeMethod(qApp, [self, art, color] {
            if (!self || self->m_art != art || self->m_color == color)
                return;   // the track changed meanwhile
            self->m_color = color;
            Q_EMIT self->colorChanged();
        }, Qt::QueuedConnection);
    });
}
