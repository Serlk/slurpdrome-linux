#pragma once
#include "sources.h"
#include "sync.h"
#include <QByteArray>

// Music that lives on the device: the folders of the "local" source are walked, tags are read
// with FFmpeg, and the files join the library next to the servers' (ids "local~<hash of the
// path>"). Plays, stars and ratings made here are kept across rescans.
namespace LocalScan {
struct Tags {
    QString title, artist, album, albumArtist, genre;
    int track = 0, disc = 0, year = 0, durationSec = 0, bitRate = 0;
    bool hasTrackGain = false, hasAlbumGain = false;
    double trackGain = 0, albumGain = 0;
};
bool readTags(const QString &file, Tags *tags);
// The picture inside the file, or cover.jpg / folder.jpg / front.jpg next to it. Empty: none.
QByteArray cover(const QString &file);
// Returns the number of tracks found. Unchanged files (same size and time) are not read again.
int scan(const Source &source, const std::atomic<bool> &cancel, const SyncJob::Report &report);
QStringList defaultFolders();
}
