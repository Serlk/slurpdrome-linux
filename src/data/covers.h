#pragma once
#include "sources.h"
#include <QColor>
#include <QQuickAsyncImageProvider>
#include <QThreadPool>

// Cover art by global id, kept on disk under <cache>/covers. Server covers are downloaded once
// per size bucket; nothing here ever hands a URL with credentials to anyone else.
class Covers
{
public:
    Covers(const SourceStore *sources, const QString &cacheDir);

    static constexpr int Small = 320;   // lists and grids
    static constexpr int Large = 800;   // the player, lock screens

    // Where the cached file is (whether or not it exists yet).
    QString path(const QString &coverArt, int size) const;
    // Blocking: returns the cached file, downloading it first when needed; empty on failure.
    // Not for the GUI thread.
    QString ensure(const QString &coverArt, int size) const;

private:
    const SourceStore *m_sources;
    QString m_dir;
};

// image://cover/<coverArt gid>. Each request is answered from a small thread pool of its own:
// a cover that has to be downloaded first never holds up Qt's image loader (or anything else).
class CoverProvider : public QQuickAsyncImageProvider
{
public:
    explicit CoverProvider(const Covers *covers);
    ~CoverProvider() override;
    QQuickImageResponse *requestImageResponse(const QString &id, const QSize &requestedSize) override;
    // The picture for one request (blocking; called on the pool's threads).
    // The id may carry options after '?': r=<corner radius, % of the side>. An id that starts
    // with "mix:" is a 2 × 2 collage of up to four covers separated by '|'.
    static QImage load(const Covers *covers, const QString &id, const QSize &requestedSize);

private:
    const Covers *m_covers;
    QThreadPool m_pool;
};

// The colour a cover "is": what the player's backdrop and the album header are tinted with.
// Computed off the GUI thread from a small copy of the picture; invalid until known.
class ArtColor : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString art READ art WRITE setArt NOTIFY artChanged)
    Q_PROPERTY(QColor color READ color NOTIFY colorChanged)
    Q_PROPERTY(bool known READ known NOTIFY colorChanged)
public:
    explicit ArtColor(QObject *parent = nullptr) : QObject(parent) {}
    static void setCovers(const Covers *covers);
    static QColor compute(const QImage &image);

    QString art() const { return m_art; }
    void setArt(const QString &art);
    QColor color() const { return m_color; }
    bool known() const { return m_color.isValid(); }

Q_SIGNALS:
    void artChanged();
    void colorChanged();

private:
    QString m_art;
    QColor m_color;
};
