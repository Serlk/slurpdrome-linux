#pragma once
#include "sources.h"
#include <QObject>
#include <QPair>
#include <QSet>
#include <QSqlDatabase>
#include <QVariantList>
#include <atomic>

class Settings;
class Player;

// Personal recommendations computed on the device from the local listening log.
//
// The model, in short:
//  - every play is an implicit rating: completed ≈ +1, an early skip ≈ −0.8, partial ≈ +0.3,
//    decayed with a 21-day half-life (recent taste matters more);
//  - explicit signals: favourite (+2), star rating (centred on 3), the server's play count;
//  - artist and genre affinities are aggregated from those song scores;
//  - the server's "similar songs" (Last.fm via Navidrome) add a collaborative signal when it
//    is reachable;
//  - candidates are drawn by weighted sampling without replacement, so mixes vary but stay
//    on taste; a last pass keeps the same artist from appearing within three slots.
namespace MixEngine {
struct Options {
    double discovery = 0.3;       // share of never-played tracks in "My mix"
    int excludeRecentHours = 48;
    int size = 50;
    bool online = true;           // may ask the servers for similar songs
    quint64 seed = 0;             // 0 = random; tests pass a fixed one
};
struct Mix {
    QString key;       // my | discovery | forgotten | genre:<name> | artist:<id> | random
    QString name;      // the genre or the artist the mix is about
    QStringList songIds, coverArts;
};
struct Seed {
    enum Kind { Song, Album, Artist, Genre } kind = Song;
    QString id;   // a library id, or the genre name
};

QList<Mix> build(QSqlDatabase &db, const SourceStore &sources, const Options &opts);
// More of the same mix over songs that were not in the queue yet. Empty when exhausted.
QStringList extend(QSqlDatabase &db, const SourceStore &sources, const Options &opts, const QString &key,
                   const QSet<QString> &exclude, int size = 25);
// An instant mix / radio around a seed (a seed song comes first).
QStringList instantMix(QSqlDatabase &db, const SourceStore &sources, const Options &opts, const Seed &seed, int size = 60,
                       const QSet<QString> &avoidArtists = {}, const QSet<QString> &exclude = {});
// Endless continuation, seeded by what was actually enjoyed this session (song id, skipped?)
// and steering away from artists the listener skipped twice.
QStringList continueRadio(QSqlDatabase &db, const SourceStore &sources, const Options &opts,
                          const QList<QPair<QString, bool>> &history, const QSet<QString> &queued, int size = 25);
}

// QML-facing: the list of mixes for the home page, and starting mixes and radios.
class Mixes : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantList list READ list NOTIFY changed)
    Q_PROPERTY(bool loading READ loading NOTIFY changed)
public:
    Mixes(SourceStore *sources, Settings *settings, Player *player, QObject *parent = nullptr);
    ~Mixes() override;

    QVariantList list() const { return m_list; }
    bool loading() const { return m_loading; }

    // Builds the mixes in the background (they are kept for half an hour unless forced).
    Q_INVOKABLE void refresh(bool force = false);
    Q_INVOKABLE void play(const QString &key, bool shuffled = false, int startIndex = 0);
    Q_INVOKABLE QVariantMap mix(const QString &key) const;         // one entry of `list`, or {}
    Q_INVOKABLE QStringList songIds(const QString &key) const;
    // kind: song | album | artist | genre. Builds the mix in the background, then plays it.
    Q_INVOKABLE void playInstant(const QString &kind, const QString &id);
    // The library changed: the next refresh computes everything anew.
    void invalidate() { m_builtAt = 0; }

Q_SIGNALS:
    void changed();
    void instantReady(int count);   // 0: nothing could be built

private:
    MixEngine::Options options() const;
    void onContinuationNeeded(const QString &mode, const QString &key);
    QString title(const MixEngine::Mix &m) const;
    QString subtitle(const MixEngine::Mix &m) const;

    SourceStore *m_sources;
    Settings *m_settings;
    Player *m_player;
    QVariantList m_list;
    QHash<QString, QStringList> m_ids;
    bool m_loading = false;
    qint64 m_builtAt = 0;
    std::atomic<int> m_jobs{0};
};
