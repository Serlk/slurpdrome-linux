#pragma once
#include "sources.h"
#include <QObject>
#include <QVariantList>

class Player;

// Lyrics of the track that is playing: fetched from its server (structured, synced when the
// server has them; plain text otherwise), kept in the library database for offline use.
class Lyrics : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantList lines READ lines NOTIFY changed)   // [{ t: ms or -1, v: text }]
    Q_PROPERTY(bool synced READ synced NOTIFY changed)
    Q_PROPERTY(bool loading READ loading NOTIFY changed)
    Q_PROPERTY(bool available READ available NOTIFY changed)
    Q_PROPERTY(int current READ current NOTIFY currentChanged)  // the line being sung, -1 before the first
    Q_PROPERTY(bool wanted READ wanted WRITE setWanted NOTIFY wantedChanged)
public:
    Lyrics(SourceStore *sources, Player *player, QObject *parent = nullptr);

    QVariantList lines() const { return m_lines; }
    bool synced() const { return m_synced; }
    bool loading() const { return m_loading; }
    bool available() const { return !m_lines.isEmpty(); }
    int current() const { return m_current; }
    // Nothing is fetched until someone wants to see lyrics.
    bool wanted() const { return m_wanted; }
    void setWanted(bool wanted);

    struct Line { qint64 t = -1; QString v; };
    // LRC text ("[mm:ss.xx] line", several stamps per line allowed); empty when it is not LRC.
    static QList<Line> parseLrc(const QString &text);
    // The index of the last line that starts at or before the position, -1 before the first.
    static int lineAt(const QList<qint64> &starts, qint64 positionMs);

Q_SIGNALS:
    void changed();
    void currentChanged();
    void wantedChanged();

private:
    void load();
    void follow();
    SourceStore *m_sources;
    Player *m_player;
    QString m_songId;
    QVariantList m_lines;
    QList<qint64> m_starts;
    bool m_synced = false, m_loading = false, m_wanted = false;
    int m_current = -1;
};
