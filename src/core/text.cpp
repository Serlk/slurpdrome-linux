#include "text.h"
#include <QDateTime>
#include <QRegularExpression>

namespace {
// The part of CP1251 that matters for tags; everything else stays as it was.
char16_t cp1251(uchar c)
{
    if (c >= 0xC0)
        return char16_t(0x0410 + (c - 0xC0));
    switch (c) {
    case 0xA8: return 0x0401;   // Ё
    case 0xB8: return 0x0451;   // ё
    case 0xAA: return 0x0404;
    case 0xBA: return 0x0454;
    case 0xAF: return 0x0407;
    case 0xBF: return 0x0457;
    case 0xB2: return 0x0406;
    case 0xB3: return 0x0456;
    case 0xA5: return 0x0490;
    case 0xB4: return 0x0491;
    case 0xB9: return 0x2116;   // №
    case 0x96: return 0x2013;
    case 0x97: return 0x2014;
    case 0x85: return 0x2026;
    case 0x91: return 0x2018;
    case 0x92: return 0x2019;
    case 0x93: return 0x201C;
    case 0x94: return 0x201D;
    default: return c;
    }
}
bool isCyrillic(QChar c) { return c.unicode() >= 0x0400 && c.unicode() <= 0x04FF; }
}

QString Text::fixMojibake(const QString &s)
{
    if (s.isEmpty())
        return s;
    int high = 0, letters = 0;
    for (QChar c : s) {
        if (c.unicode() > 0xFF)
            return s;
        if (c.unicode() >= 0xC0)
            ++high;
        if (c.isLetter())
            ++letters;
    }
    if (high < 3 || high < letters * 0.6)
        return s;
    QString fixed;
    fixed.reserve(s.size());
    int cyr = 0;
    for (QChar c : s) {
        const QChar f(cp1251(uchar(c.unicode())));
        if (isCyrillic(f))
            ++cyr;
        fixed += f;
    }
    return cyr >= high * 0.9 ? fixed : s;
}

qint64 Text::parseIso(const QString &s)
{
    if (s.trimmed().isEmpty())
        return 0;
    const QDateTime t = QDateTime::fromString(s, Qt::ISODateWithMs);
    return t.isValid() ? t.toMSecsSinceEpoch() : 0;
}

QString Text::norm(const QString &s)
{
    static const QRegularExpression marks(QStringLiteral("\\p{M}+"));
    static const QRegularExpression nonWord(QStringLiteral("[^\\p{L}\\p{N}]+"));
    QString b = s.toLower();
    b.replace(QChar(0x0451), QChar(0x0435));
    b = b.normalized(QString::NormalizationForm_KD);
    b.remove(marks);
    b.replace(QLatin1Char('&'), QLatin1String(" and "));
    b.replace(nonWord, QStringLiteral(" "));
    b = b.trimmed();
    if (b.startsWith(QLatin1String("the ")))
        b.remove(0, 4);
    return b;
}

QString Text::cleanEdition(const QString &title)
{
    static const QRegularExpression edition(
        QStringLiteral("\\s*[(\\[][^)\\]]*\\b(remaster(ed)?|deluxe|expanded|edition|anniversary|bonus|special|reissue"
                       "|version\\s+\\d{4}|\\d{4}\\s+remaster)\\b[^)\\]]*[)\\]]"),
        QRegularExpression::CaseInsensitiveOption);
    QString t = title;
    t.remove(edition);
    return t.trimmed();
}

QString Text::duration(qint64 seconds)
{
    if (seconds < 0)
        seconds = 0;
    const qint64 h = seconds / 3600, m = (seconds / 60) % 60, s = seconds % 60;
    if (h > 0)
        return QStringLiteral("%1:%2:%3").arg(h).arg(m, 2, 10, QLatin1Char('0')).arg(s, 2, 10, QLatin1Char('0'));
    return QStringLiteral("%1:%2").arg(m).arg(s, 2, 10, QLatin1Char('0'));
}
