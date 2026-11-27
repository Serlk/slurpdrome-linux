#pragma once
#include "sources.h"
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QSqlDatabase>
#include <atomic>
#include <functional>

// Album images: one long file holding a whole album, with a cue sheet that says where each
// track begins. They are split into virtual tracks ("<file id>#cue<n>") that play a part of
// the file; the file itself disappears from the lists.

struct CueTrack {
    int number = 0;
    QString title, performer;
    qint64 startMs = 0, endMs = 0;   // from the beginning of the file
};

struct CueAlbum {
    QString title, performer, genre;
    int year = 0;
    QList<CueTrack> tracks;
    bool valid() const { return tracks.size() >= 2; }
    QJsonObject toJson() const;
    static CueAlbum fromJson(const QJsonObject &o);
};

namespace CueSheet {
// Cue text: TITLE / PERFORMER / REM DATE / REM GENRE, then TRACK nn + INDEX 01 mm:ss:ff
// (75 frames a second). `tags` fill in what the sheet does not say (ALBUM, ARTIST, DATE, GENRE).
CueAlbum parseText(const QString &text, qint64 totalMs, const QHash<QString, QString> &tags = {});
// UTF-8, or the Windows-1251 most old rips were written in.
QString decode(const QByteArray &bytes);
// The sheet embedded in a FLAC file: the CUESHEET text tag (titles, performers) or the native
// CUESHEET block (offsets only). Reads the metadata at the start of the file and nothing else:
// `read(n)` returns the next n bytes (fewer = the end), `skip(n)` passes over n bytes.
CueAlbum fromFlac(const std::function<QByteArray(qint64)> &read, const std::function<bool(qint64)> &skip,
                  qint64 totalMs);
CueAlbum fromFlacFile(const QString &path, qint64 totalMs);
// A sheet lying next to a local file: "album.cue" or "album.flac.cue".
CueAlbum fromSidecar(const QString &audioPath, qint64 totalMs);
}

namespace CueSplitter {
// Looks into the long single files nobody has looked into yet (each is checked once; "no
// sheet" is checked again after a day). Returns how many images were found.
int scan(QSqlDatabase &db, const QList<Source> &sources, const std::atomic<bool> &cancel,
         const std::function<void(int done, int total)> &progress = {});
// (Re)creates the virtual tracks and albums of every image whose file is still in the
// library, keeping their stars, ratings and play counts; drops those of files that are gone.
void materialize(QSqlDatabase &db);
// The files themselves (and albums consisting only of them) leave the lists.
void hideImages(QSqlDatabase &db);
}
