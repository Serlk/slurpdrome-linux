#pragma once
#include <QString>

namespace Text {
// Repairs Cyrillic tags written in CP1251 but read as Latin-1 ("Îìè ðîòÿò" → "Они ротят").
// Only touches strings that have no Cyrillic, are mostly À–ÿ letters and decode into mostly
// Cyrillic — so real "Björk", "Café", "Motörhead" stay untouched.
QString fixMojibake(const QString &s);

// ISO-8601 timestamp → epoch milliseconds, 0 when absent or unparsable.
qint64 parseIso(const QString &s);

// Case/diacritics/punctuation-insensitive form ("Björk" == "bjork", "ё" == "е").
QString norm(const QString &s);

// Drops "(Remastered 2011)", "[Deluxe Edition]" … but keeps "(Live)", "(Remix)".
QString cleanEdition(const QString &title);

// 225 → "3:45", 3725 → "1:02:05"
QString duration(qint64 seconds);
}
