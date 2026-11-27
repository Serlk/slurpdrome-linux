#pragma once
#include <QList>
#include <QString>

// A compact loudness profile of a track (one level per time bin) for the seek bar.
// It is computed once from the local file — sampled: a fifth of a second is decoded at the
// middle of every bin, so the cost does not grow with the length of the track — and kept on disk.
namespace Waveform {
inline constexpr int Bins = 160;
void setCacheDir(const QString &dir);
QList<float> cached(const QString &key);
// Blocking (about a second): for a worker thread. Empty when the file cannot be analysed.
QList<float> compute(const QString &key, const QString &file);
// Loudness → bar height 0.06 … 1. Loud masters vary only a few dB between verse and chorus, so
// the window spans this track's own spread (5th … 98th percentile, at least 6 dB), then a
// contrast curve separates the sections.
QList<float> shape(const QList<float> &rms);
}
