#pragma once
#include <QSqlDatabase>
#include <QStringList>

// Merges the same artist / album / recording found on several sources into one visible entry.
//
// Every row gets a mergeKey; within a group one row is the representative (isPrimary) chosen by
// source priority, then quality. Lists show representatives only; album/artist pages gather the
// whole group via groupAlbumId / groupArtistId; playback picks the best *available* copy.
namespace Deduper {
struct Result {
    int songs = 0, unique = 0, changed = 0;
};
// sourceOrder: source ids, most preferred first (local files always win unless listed).
Result run(QSqlDatabase &db, const QStringList &sourceOrder, bool merge = true);
}
