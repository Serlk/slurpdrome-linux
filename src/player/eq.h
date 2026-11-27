#pragma once
#include <QJsonObject>
#include <QList>
#include <QString>
#include <array>
#include <atomic>
#include <vector>

// Parametric equaliser: profiles (the same JSON as the Android app keeps), their compiled
// form, and the realtime processor that runs them.

struct EqBand {
    enum Type { Peak, LowShelf, HighShelf };
    Type type = Peak;
    double freq = 1000, gainDb = 0, q = 1.41;
};

struct EqProfile {
    QString id, name;
    double preampDb = 0;
    QList<EqBand> bands;
    QString origin = QStringLiteral("manual");   // manual | builtin | autoeq
    bool limiter = true;

    QJsonObject toJson() const;
    static EqProfile fromJson(const QJsonObject &o);
    // Gain of the whole chain at one frequency, dB (what the curve on screen shows).
    double responseDb(double freq) const;

    static QList<EqProfile> builtins();
    // AutoEq "ParametricEQ.txt": Preamp + "Filter N: ON PK|LSC|HSC Fc … Hz Gain … dB Q …".
    // No recognisable filter: a profile with an empty id.
    static EqProfile parseAutoEq(const QString &id, const QString &name, const QString &text);
};

// What the audio thread runs: normalised biquad coefficients b0 b1 b2 a1 a2 per band.
struct EqConfig {
    static constexpr int MaxBands = 32;
    bool limiter = true;
    double preamp = 1.0;
    std::vector<std::array<double, 5>> coeffs;

    // Null when there is nothing to do (switched off, or a flat profile).
    static EqConfig *compile(const EqProfile &p, bool enabled, int rate);
};

// Cascaded RBJ biquads, preamp and a peak limiter with instant attack, so that boosts never
// clip. set() may be called from any thread at any time; process() belongs to the audio
// thread. Filter state survives a change of gains: no clicks while a slider moves.
class EqProcessor
{
public:
    ~EqProcessor();
    void set(EqConfig *config);   // takes ownership; null = bypass
    void process(float *interleaved, int frames, int rate);

private:
    std::atomic<EqConfig *> m_pending{nullptr}, m_trash{nullptr};
    std::atomic<bool> m_changed{false};
    EqConfig *m_cur = nullptr;
    double m_state[EqConfig::MaxBands * 2][4] = {};
    double m_limiterGain = 1.0;
};
