#pragma once
#include "store.h"
#include <QObject>
#include <QSet>
#include <QVariantList>
#include <QVariantMap>

class Settings;
class SourceStore;

// Long-form listening: audiobooks, radio plays, podcasts kept as albums. Remembers where the
// listener is in each book (album), mirrors that to the server's bookmarks so that another
// device continues at the same spot, and keeps the listener's own bookmarks inside chapters.
class Audiobooks : public QObject
{
    Q_OBJECT
public:
    Audiobooks(SourceStore *sources, Settings *settings, QObject *parent = nullptr);

    // By genre (the list in the settings), or — if that is switched on — by shape: a track of
    // ten minutes or more in an album of at least three that average twenty. A single-file
    // album image or a DJ mix is music, not a book.
    Q_INVOKABLE bool isAudiobook(const QString &songId) const;
    Q_INVOKABLE bool isBookAlbum(const QString &albumId) const;

    // Where to go on in this album: { songId, positionMs, finished, chapter (1-based), chapters,
    // title } — empty when it was never started.
    Q_INVOKABLE QVariantMap resume(const QString &albumId) const;
    // Books that were started and not finished, the latest first:
    // { albumId, name, artist, coverArt, songId, positionMs, chapter, chapters }.
    Q_INVOKABLE QVariantList inProgress(int limit = 12) const;
    Q_INVOKABLE void forget(const QString &albumId);

    Q_INVOKABLE QVariantList bookmarks(const QString &songId) const;   // { id, positionMs, note }
    Q_INVOKABLE void addBookmark(const QString &songId, qint64 positionMs, const QString &note);
    Q_INVOKABLE void deleteBookmark(qint64 id);

    void savePosition(const Song &song, qint64 positionMs, bool finishedBook = false);
    // Tells the server (a bookmark on the track), off the calling thread.
    void pushServerBookmark(const Song &song, qint64 positionMs);
    // Fetches the servers' bookmarks in the background; newer ones win over what is kept here.
    void pullServerBookmarks();
    void libraryChanged();

Q_SIGNALS:
    void changed();

private:
    QStringList genres() const;
    const QSet<QString> &longAlbums() const;
    SourceStore *m_sources;
    Settings *m_settings;
    mutable QSet<QString> m_longAlbums;
    mutable bool m_longKnown = false;
};
