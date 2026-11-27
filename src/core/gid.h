#pragma once
#include <QString>

// Global ids: every entity id is "<sourceId>~<rawId>", so two servers can never collide and
// any id tells which API to talk to. Raw ids go over the wire, global ids live everywhere else.
namespace Gid {
inline const QChar Sep = u'~';
inline const QString LocalSource = QStringLiteral("local");
inline const QString Cue = QStringLiteral("#cue");

inline QString of(const QString &sourceId, const QString &raw) { return sourceId + Sep + raw; }
inline QString ofOrNull(const QString &sourceId, const QString &raw)
{
    return raw.trimmed().isEmpty() ? QString() : of(sourceId, raw);
}
inline QString source(const QString &id)
{
    const auto i = id.indexOf(Sep);
    return i < 0 ? QString() : id.left(i);
}
inline QString raw(const QString &id)
{
    const auto i = id.indexOf(Sep);
    return i < 0 ? id : id.mid(i + 1);
}
inline bool isLocal(const QString &id) { return source(id) == LocalSource; }

// Virtual CUE track ids look like "<parentGid>#cue<n>".
inline bool isVirtual(const QString &id) { return id.contains(Cue); }
inline QString parent(const QString &id)
{
    const auto i = id.indexOf(Cue);
    return i < 0 ? id : id.left(i);
}
// The album a split image became: "<source>~cue:<raw id of the file>".
inline bool isCueAlbum(const QString &id) { return raw(id).startsWith(QLatin1String("cue:")); }
// Exists only here: nothing about it can be told to a server.
inline bool isClientOnly(const QString &id) { return isLocal(id) || isVirtual(id) || isCueAlbum(id); }
inline QString virtualId(const QString &parentId, int n) { return parentId + Cue + QString::number(n); }
// Id to send to the server: the real file behind a virtual track.
inline QString serverRaw(const QString &id) { return raw(parent(id)); }
}
