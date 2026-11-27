#include "eq.h"
#include <QJsonArray>
#include <QRegularExpression>
#include <cmath>
#include <cstring>

namespace {
constexpr double kCeiling = 0.977;   // ≈ −0.2 dBFS

// RBJ Audio-EQ-Cookbook: b0 b1 b2 a0 a1 a2.
std::array<double, 6> design(const EqBand &b, double rate)
{
    const double a = std::pow(10.0, b.gainDb / 40.0);
    const double w0 = 2 * M_PI * b.freq / rate;
    const double cw = std::cos(w0), sw = std::sin(w0);
    const double alpha = sw / (2 * std::max(b.q, 0.1));
    switch (b.type) {
    case EqBand::LowShelf: {
        const double s = 2 * std::sqrt(a) * alpha;
        return {a * ((a + 1) - (a - 1) * cw + s), 2 * a * ((a - 1) - (a + 1) * cw), a * ((a + 1) - (a - 1) * cw - s),
                (a + 1) + (a - 1) * cw + s, -2 * ((a - 1) + (a + 1) * cw), (a + 1) + (a - 1) * cw - s};
    }
    case EqBand::HighShelf: {
        const double s = 2 * std::sqrt(a) * alpha;
        return {a * ((a + 1) + (a - 1) * cw + s), -2 * a * ((a - 1) + (a + 1) * cw), a * ((a + 1) + (a - 1) * cw - s),
                (a + 1) - (a - 1) * cw + s, 2 * ((a - 1) - (a + 1) * cw), (a + 1) - (a - 1) * cw - s};
    }
    case EqBand::Peak: break;
    }
    return {1 + alpha * a, -2 * cw, 1 - alpha * a, 1 + alpha / a, -2 * cw, 1 - alpha / a};
}

QString typeName(EqBand::Type t)
{
    return t == EqBand::LowShelf ? QStringLiteral("LOW_SHELF")
           : t == EqBand::HighShelf ? QStringLiteral("HIGH_SHELF") : QStringLiteral("PEAK");
}

EqProfile graphic(const char *id, const char *name, std::initializer_list<double> gains, double preamp)
{
    static const double freqs[] = {31, 62, 125, 250, 500, 1000, 2000, 4000, 8000, 16000};
    EqProfile p;
    p.id = QLatin1String(id);
    p.name = QLatin1String(name);
    p.preampDb = preamp;
    p.origin = QStringLiteral("builtin");
    int i = 0;
    for (double g : gains)
        p.bands.append({EqBand::Peak, freqs[i++], g, 1.41});
    return p;
}
}

QJsonObject EqProfile::toJson() const
{
    QJsonArray arr;
    for (const EqBand &b : bands)
        arr.append(QJsonObject{{QStringLiteral("type"), typeName(b.type)}, {QStringLiteral("freq"), b.freq},
                               {QStringLiteral("gainDb"), b.gainDb}, {QStringLiteral("q"), b.q}});
    return {{QStringLiteral("id"), id}, {QStringLiteral("name"), name}, {QStringLiteral("preampDb"), preampDb},
            {QStringLiteral("bands"), arr}, {QStringLiteral("origin"), origin}, {QStringLiteral("limiter"), limiter}};
}

EqProfile EqProfile::fromJson(const QJsonObject &o)
{
    EqProfile p;
    p.id = o.value(QLatin1String("id")).toString();
    p.name = o.value(QLatin1String("name")).toString();
    p.preampDb = o.value(QLatin1String("preampDb")).toDouble();
    p.origin = o.value(QLatin1String("origin")).toString(QStringLiteral("manual"));
    p.limiter = o.value(QLatin1String("limiter")).toBool(true);
    const QJsonArray arr = o.value(QLatin1String("bands")).toArray();
    for (const QJsonValue &v : arr) {
        const QJsonObject b = v.toObject();
        const QString t = b.value(QLatin1String("type")).toString();
        EqBand band;
        band.type = t == QLatin1String("LOW_SHELF") ? EqBand::LowShelf
                    : t == QLatin1String("HIGH_SHELF") ? EqBand::HighShelf : EqBand::Peak;
        band.freq = b.value(QLatin1String("freq")).toDouble(1000);
        band.gainDb = b.value(QLatin1String("gainDb")).toDouble();
        band.q = b.value(QLatin1String("q")).toDouble(1.41);
        p.bands.append(band);
    }
    return p;
}

double EqProfile::responseDb(double freq) const
{
    constexpr double rate = 48000.0;
    const double w = 2 * M_PI * freq / rate;
    auto mag = [w](double c0, double c1, double c2) {
        return std::hypot(c0 + c1 * std::cos(w) + c2 * std::cos(2 * w), c1 * std::sin(w) + c2 * std::sin(2 * w));
    };
    double db = preampDb;
    for (const EqBand &b : bands) {
        if (b.gainDb == 0 || b.freq >= rate / 2)
            continue;
        const auto k = design(b, rate);
        db += 20 * std::log10(mag(k[0], k[1], k[2]) / mag(k[3], k[4], k[5]));
    }
    return db;
}

QList<EqProfile> EqProfile::builtins()
{
    return {
        graphic("flat", "Flat", {0, 0, 0, 0, 0, 0, 0, 0, 0, 0}, 0),
        graphic("bass", "Bass boost", {6, 5, 4, 2, 0, 0, 0, 0, 0, 0}, -4),
        graphic("treble", "Treble boost", {0, 0, 0, 0, 0, 0, 1.5, 3, 4.5, 5}, -4),
        graphic("vocal", "Vocal", {-2, -2, -1, 1, 3, 3.5, 3, 1.5, 0, -1}, -3),
        graphic("loudness", "Loudness", {6, 4, 2, 0, -1, 0, 0, 2, 4, 5}, -5),
        graphic("rock", "Rock", {4, 3, 1.5, 0, -1, -0.5, 1, 2.5, 3.5, 4}, -4),
        graphic("electronic", "Electronic", {5, 4, 1, 0, -2, 1, 0, 1, 4, 5}, -5),
        graphic("podcast", "Speech", {-6, -4, -2, 0, 2, 3, 3, 2, 0, -2}, -3),
    };
}

EqProfile EqProfile::parseAutoEq(const QString &id, const QString &name, const QString &text)
{
    static const QRegularExpression preamp(QStringLiteral(R"(Preamp:\s*(-?[\d.]+)\s*dB)"));
    static const QRegularExpression filter(QStringLiteral(
        R"(Filter\s+\d+:\s+ON\s+(PK|LSC|HSC|LS|HS)\s+Fc\s+([\d.]+)\s*Hz\s+Gain\s+(-?[\d.]+)\s*dB(?:\s+Q\s+([\d.]+))?)"));
    EqProfile p;
    p.name = name;
    p.origin = QStringLiteral("autoeq");
    const QStringList lines = text.split(QLatin1Char('\n'));
    for (const QString &line : lines) {
        if (const auto m = preamp.match(line); m.hasMatch())
            p.preampDb = m.captured(1).toDouble();
        if (const auto m = filter.match(line); m.hasMatch()) {
            const QString t = m.captured(1);
            EqBand b;
            b.type = t.startsWith(QLatin1String("LS")) ? EqBand::LowShelf
                     : t.startsWith(QLatin1String("HS")) ? EqBand::HighShelf : EqBand::Peak;
            b.freq = m.captured(2).toDouble();
            b.gainDb = m.captured(3).toDouble();
            b.q = m.captured(4).isEmpty() ? 0.71 : m.captured(4).toDouble();
            p.bands.append(b);
        }
    }
    if (!p.bands.isEmpty())
        p.id = id;
    return p;
}

EqConfig *EqConfig::compile(const EqProfile &p, bool enabled, int rate)
{
    if (!enabled)
        return nullptr;
    auto cfg = std::make_unique<EqConfig>();
    cfg->limiter = p.limiter;
    cfg->preamp = std::pow(10.0, p.preampDb / 20.0);
    for (const EqBand &b : p.bands) {
        if (b.gainDb == 0 || b.freq <= 0 || b.freq >= rate / 2.0 || int(cfg->coeffs.size()) >= MaxBands)
            continue;
        const auto k = design(b, rate);
        cfg->coeffs.push_back({k[0] / k[3], k[1] / k[3], k[2] / k[3], k[4] / k[3], k[5] / k[3]});
    }
    if (cfg->coeffs.empty() && p.preampDb == 0)
        return nullptr;
    return cfg.release();
}

EqProcessor::~EqProcessor()
{
    delete m_pending.load();
    delete m_trash.load();
    delete m_cur;
}

void EqProcessor::set(EqConfig *config)
{
    delete m_trash.exchange(nullptr);
    delete m_pending.exchange(config);
    m_changed.store(true);
}

void EqProcessor::process(float *x, int frames, int rate)
{
    if (m_changed.exchange(false)) {
        EqConfig *next = m_pending.exchange(nullptr);
        const size_t before = m_cur ? m_cur->coeffs.size() : 0, after = next ? next->coeffs.size() : 0;
        if (before != after)
            std::memset(m_state, 0, sizeof m_state);
        if (!next)
            m_limiterGain = 1.0;
        // freeing memory is not for this thread: the next set() does it
        EqConfig *old = m_trash.exchange(m_cur);
        m_cur = next;
        if (old)   // two changes between two set() calls cannot happen, but never leak
            delete old;
    }
    const EqConfig *c = m_cur;
    if (!c)
        return;
    const int bands = int(c->coeffs.size());
    const double release = 1.0 - 1.0 / (0.08 * rate);   // ~80 ms
    for (int i = 0; i < frames * 2; ++i) {
        const int ch = i & 1;
        double v = double(x[i]) * c->preamp;
        for (int b = 0; b < bands; ++b) {
            const auto &k = c->coeffs[size_t(b)];
            double *st = m_state[b * 2 + ch];
            const double y = k[0] * v + k[1] * st[0] + k[2] * st[1] - k[3] * st[2] - k[4] * st[3];
            st[1] = st[0];
            st[0] = v;
            st[3] = st[2];
            st[2] = y;
            v = y;
        }
        if (c->limiter) {
            const double peak = std::abs(v);
            if (peak * m_limiterGain > kCeiling)
                m_limiterGain = kCeiling / peak;                            // instant attack
            else
                m_limiterGain = std::min(1.0, m_limiterGain / release);    // smooth release
            v *= m_limiterGain;
        }
        x[i] = float(v);
    }
}
