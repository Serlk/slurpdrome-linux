#include "waveform.h"
#include "decoder.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QMutex>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace {
QString g_dir;
QMutex g_mutex;

QString fileFor(const QString &key)
{
    QMutexLocker lock(&g_mutex);
    return g_dir + QLatin1Char('/')
        + QString::fromLatin1(QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Sha1).toHex().left(24)) + QStringLiteral(".v1.wf");
}
}

void Waveform::setCacheDir(const QString &dir)
{
    QDir().mkpath(dir);
    QMutexLocker lock(&g_mutex);
    g_dir = dir;
}

QList<float> Waveform::cached(const QString &key)
{
    QFile f(fileFor(key));
    if (!f.open(QIODevice::ReadOnly))
        return {};
    const QByteArray bytes = f.readAll();
    if (bytes.size() != qsizetype(Bins * sizeof(float)))
        return {};
    QList<float> out(Bins);
    std::memcpy(out.data(), bytes.constData(), size_t(bytes.size()));
    return out;
}

QList<float> Waveform::shape(const QList<float> &rms)
{
    const int n = int(rms.size());
    if (n == 0)
        return {};
    QList<float> raw(n), db(n);
    for (int i = 0; i < n; ++i)
        raw[i] = 20.0f * std::log10(std::max(rms.at(i), 1e-5f));
    // light 1-2-1 smoothing: keeps sections and drops, removes beat-sampling jitter
    for (int i = 0; i < n; ++i)
        db[i] = (raw.at(std::max(i - 1, 0)) + 2 * raw.at(i) + raw.at(std::min(i + 1, n - 1))) / 4;
    QList<float> sorted = db;
    std::sort(sorted.begin(), sorted.end());
    const auto pct = [&](float q) { return sorted.at(int((n - 1) * q)); };
    const float hi = pct(0.98f);
    const float window = std::max(hi - pct(0.05f), 6.0f);
    const float lo = hi - window;
    QList<float> out(n);
    for (int i = 0; i < n; ++i) {
        const float v = std::clamp((db.at(i) - lo) / window, 0.0f, 1.0f);
        out[i] = 0.06f + 0.94f * std::pow(v, 1.6f);
    }
    return out;
}

QList<float> Waveform::compute(const QString &key, const QString &file)
{
    QList<float> known = cached(key);
    if (!known.isEmpty())
        return known;
    Decoder dec;
    if (!dec.open(file, 0, 0, nullptr, nullptr))
        return {};
    const qint64 duration = dec.durationMs();
    if (duration <= 0)
        return {};
    const int want = Decoder::Rate / 5;   // ~200 ms per point
    std::vector<float> buf(size_t(want) * Decoder::Channels);
    QList<float> rms(Bins);
    int measured = 0;
    for (int bin = 0; bin < Bins; ++bin) {
        // some files cannot be sought to every spot (very short ones, damaged ones): such a
        // bin takes its neighbour's level instead of spoiling the whole profile
        const int got = dec.seek(qint64((bin + 0.5) / Bins * duration)) ? dec.read(buf.data(), want) : 0;
        if (got <= 0) {
            rms[bin] = bin > 0 ? rms.at(bin - 1) : 0.0f;
            continue;
        }
        double sum = 0;
        for (int i = 0; i < got; ++i)
            sum += double(buf[size_t(i) * 2]) * buf[size_t(i) * 2];
        rms[bin] = float(std::sqrt(sum / got));
        ++measured;
    }
    if (measured < Bins / 4)
        return {};
    const QList<float> out = shape(rms);
    QFile f(fileFor(key));
    if (f.open(QIODevice::WriteOnly))
        f.write(reinterpret_cast<const char *>(out.constData()), qsizetype(out.size() * sizeof(float)));
    return out;
}
