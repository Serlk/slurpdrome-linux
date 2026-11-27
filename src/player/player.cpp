#include "player.h"
#include "data/audiobooks.h"
#include "core/gid.h"
#include "data/database.h"
#include "data/library.h"
#include "data/offline.h"
#include "data/sources.h"
#include "data/sync.h"
#include "net/fetch.h"
#include "settings.h"
#include "waveform.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QPointer>
#include <QRandomGenerator>
#include <QThreadPool>
#include <climits>
#include <cmath>

namespace {
constexpr qint64 kCopyPenaltyMs = 90000;   // a copy that just failed is avoided for a while
}

Player::Player(Backend *engine, SourceStore *sources, Settings *settings, Library *library, StreamCache *cache,
               QObject *parent)
    : QAbstractListModel(parent), m_engine(engine), m_sources(sources), m_settings(settings), m_library(library),
      m_cache(cache)
{
    attach();
    if (library)
        connect(library, &Library::starChanged, this, &Player::onStar);
    m_ticker.setInterval(250);
    connect(&m_ticker, &QTimer::timeout, this, &Player::tick);
    m_saver.setSingleShot(true);
    m_saver.setInterval(1500);
    connect(&m_saver, &QTimer::timeout, this, &Player::save);
    m_sleepTimer.setInterval(500);
    connect(&m_sleepTimer, &QTimer::timeout, this, &Player::sleepTick);
    if (library)
        connect(library, &Library::ratingChanged, this, [this](const QString &id, int rating) {
            for (int i = 0; i < m_items.size(); ++i)
                if (m_items.at(i).song.id == id) {
                    m_items[i].song.rating = rating;
                    if (i == m_index)
                        Q_EMIT currentChanged();
                }
        });
    m_repeat = settings->repeat();
    m_volume = settings->volume();
    engine->setVolume(float(m_volume));
    engine->setSpeed(settings->playbackSpeed());
    connect(settings, &Settings::changed, this, &Player::applySpeed);
    restore();
}

Player::~Player() { save(); }

// ---------------- model ----------------

int Player::rowCount(const QModelIndex &parent) const { return parent.isValid() ? 0 : int(m_items.size()); }

QVariant Player::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_items.size())
        return {};
    const Song &s = m_items.at(index.row()).song;
    switch (role) {
    case IdRole: return s.id;
    case TitleRole: return s.title;
    case ArtistRole: return s.artist;
    case AlbumRole: return s.album;
    case CoverArtRole: return s.coverArt;
    case DurationRole: return s.duration;
    case StarredRole: return s.starred;
    }
    return {};
}

QHash<int, QByteArray> Player::roleNames() const
{
    return {{IdRole, "id"}, {TitleRole, "title"}, {ArtistRole, "artist"}, {AlbumRole, "album"},
            {CoverArtRole, "coverArt"}, {DurationRole, "duration"}, {StarredRole, "starred"}};
}

QVariantMap Player::current() const
{
    if (!hasCurrent())
        return {};
    const Song &s = m_items.at(m_index).song;
    return {{QStringLiteral("id"), s.id},
            {QStringLiteral("title"), s.title},
            {QStringLiteral("artist"), s.artist},
            {QStringLiteral("album"), s.album},
            {QStringLiteral("albumId"), s.albumId},
            {QStringLiteral("artistId"), s.artistId},
            {QStringLiteral("coverArt"), s.coverArt},
            {QStringLiteral("duration"), s.duration},
            {QStringLiteral("starred"), s.starred},
            {QStringLiteral("rating"), s.rating},
            {QStringLiteral("suffix"), s.suffix},
            {QStringLiteral("bitRate"), s.bitRate}};
}

QVariantMap Player::upNext() const
{
    const int ni = followingIndex(m_index, true);
    if (ni < 0 || ni == m_index)
        return {};
    const Song &s = m_items.at(ni).song;
    return {{QStringLiteral("id"), s.id}, {QStringLiteral("title"), s.title}, {QStringLiteral("artist"), s.artist},
            {QStringLiteral("coverArt"), s.coverArt}};
}

QVariantMap Player::neighbour(int delta) const
{
    const int i = delta == 1 ? followingIndex(m_index, true) : m_index + delta;
    if (i < 0 || i >= m_items.size() || i == m_index)
        return {};
    const Song &s = m_items.at(i).song;
    return {{QStringLiteral("id"), s.id}, {QStringLiteral("title"), s.title}, {QStringLiteral("artist"), s.artist},
            {QStringLiteral("coverArt"), s.coverArt}};
}

void Player::skipBack()
{
    if (m_index > 0)
        startIndex(m_index - 1);
    else
        seek(0);
}

// ---- the current track's file: how much of it is here, and its loudness profile ----

void Player::setCurrentFile(const Handoff &h)
{
    m_file = h;
    m_waveKey = h.copyId + QLatin1Char(':') + QString::number(m_settings->maxBitRate()) + QLatin1Char(':')
        + QString::number(m_settings->maxBitRateMobile());
    m_waveAsked = false;
    m_waveform.clear();
    m_loadedShare = 0;
    // a profile computed before is there at once
    const QList<float> known = Gid::isVirtual(h.copyId) ? QList<float>() : Waveform::cached(m_waveKey);
    for (float v : known)
        m_waveform.append(double(v));
    updateFile();
    Q_EMIT fileChanged();
}

void Player::updateFile()
{
    double share = 0;
    QString whole;
    if (!m_file.file.isEmpty()) {
        share = 1;
        whole = m_file.file;
    } else if (m_file.fetch) {
        if (m_file.fetch->done()) {
            share = 1;
            whole = m_file.fetch->path();
        } else if (m_file.fetch->total() > 0) {
            share = double(m_file.fetch->have()) / double(m_file.fetch->total());
        }
    }
    const bool changed = !qFuzzyCompare(share + 1, m_loadedShare + 1);
    m_loadedShare = share;
    if (changed)
        Q_EMIT fileChanged();
    // the profile is that of a whole file: it says nothing about a track cut out of an image
    if (whole.isEmpty() || m_waveAsked || !m_waveform.isEmpty() || Gid::isVirtual(m_file.copyId))
        return;
    m_waveAsked = true;
    const QString key = m_waveKey;
    QPointer<Player> self(this);
    QThreadPool::globalInstance()->start([self, key, whole] {
        const QList<float> bins = Waveform::compute(key, whole);
        QMetaObject::invokeMethod(qApp, [self, key, bins] {
            if (!self || self->m_waveKey != key || bins.isEmpty())
                return;
            self->m_waveform.clear();
            for (float v : bins)
                self->m_waveform.append(double(v));
            Q_EMIT self->fileChanged();
        }, Qt::QueuedConnection);
    });
}

Song Player::currentSong() const { return hasCurrent() ? m_items.at(m_index).song : Song(); }

qint64 Player::duration() const
{
    if (m_duration > 0)
        return m_duration;
    return hasCurrent() ? qint64(m_items.at(m_index).song.duration) * 1000 : 0;
}

int Player::indexOfUid(quint64 uid) const
{
    for (int i = 0; i < m_items.size(); ++i)
        if (m_items.at(i).uid == uid)
            return i;
    return -1;
}

void Player::attach()
{
    connect(m_engine, &Backend::started, this, &Player::onStarted);
    connect(m_engine, &Backend::finished, this, &Player::onFinished);
    connect(m_engine, &Backend::failed, this, &Player::onFailed);
}

void Player::setBackend(Backend *backend)
{
    if (!backend || backend == m_engine)
        return;
    const bool wasPlaying = playing();
    const qint64 at = m_position;
    m_engine->stop();
    disconnect(m_engine, nullptr, this, nullptr);
    m_engine = backend;
    attach();
    m_engine->setVolume(float(m_volume));
    m_loaded = false;
    m_nextToken = m_nextUid = 0;
    m_skip.clear();          // what one place cannot play, the other may
    m_failedCopies.clear();
    m_failures = 0;
    setError({});
    applySpeed();
    Q_EMIT remoteChanged();
    Q_EMIT speedChanged();
    if (hasCurrent() && wasPlaying)
        startIndex(m_index, at);
    else
        Q_EMIT playingChanged();
}

// ---------------- what to stream ----------------

Backend::Track Player::makeTrack(const Song &song, quint64 token, qint64 startMs, QString *copyId)
{
    QSqlDatabase db = Database::get();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    // every copy of the recording, best first: a file on the device, then servers in their order
    QList<Song> copies = Store::copiesOf(db, song);
    const QList<Source> sources = m_sources->all();
    auto rank = [&](const Song &c) {
        if (Gid::isLocal(c.id))
            return -1;
        for (int i = 0; i < sources.size(); ++i)
            if (sources.at(i).id == c.sourceId)
                return sources.at(i).enabled ? i : 10000;
        return 10000;
    };
    std::stable_sort(copies.begin(), copies.end(), [&](const Song &a, const Song &b) {
        const bool af = now - m_failedCopies.value(a.id, 0) < kCopyPenaltyMs;
        const bool bf = now - m_failedCopies.value(b.id, 0) < kCopyPenaltyMs;
        if (af != bf)
            return bf;
        return rank(a) < rank(b);
    });
    Backend::Track t;
    // a copy that was downloaded on purpose beats everything a server could send
    QStringList copyIds;
    for (const Song &c : std::as_const(copies))
        copyIds << c.id;
    const QString downloaded = Downloads::fileFor(db, copyIds);
    const bool offline = m_settings->offlineMode();
    // A track cut out of an album image starts somewhere inside a big file: only the original
    // can be asked for from that point on, and it is not worth caching whole for one track.
    const bool clip = Gid::isVirtual(song.id);
    const int bitRate = clip ? 0 : Network::metered() ? m_settings->maxBitRateMobile() : m_settings->maxBitRate();
    const QString format = bitRate > 0 ? QStringLiteral("opus") : QStringLiteral("raw");
    for (const Song &c : std::as_const(copies)) {
        if (now - m_failedCopies.value(c.id, 0) < kCopyPenaltyMs || rank(c) >= 10000)
            continue;
        if (m_engine->remote()) {
            // A renderer fetches the stream by itself: it needs a plain server URL in a format
            // it surely knows. What exists only on this device cannot be played there.
            Credentials creds;
            if (Gid::isLocal(c.id) || !m_sources->credentialsFor(c.id, &creds))
                continue;
            static const QHash<QString, QString> native{
                {QStringLiteral("mp3"), QStringLiteral("audio/mpeg")}, {QStringLiteral("flac"), QStringLiteral("audio/flac")},
                {QStringLiteral("m4a"), QStringLiteral("audio/mp4")}, {QStringLiteral("aac"), QStringLiteral("audio/aac")},
                {QStringLiteral("wav"), QStringLiteral("audio/wav")}, {QStringLiteral("ogg"), QStringLiteral("audio/ogg")},
                {QStringLiteral("opus"), QStringLiteral("audio/ogg")}};
            const QString mime = native.value(c.suffix.toLower());
            const QString raw = Gid::serverRaw(c.id);
            t.url = (mime.isEmpty() ? SubsonicClient::streamUrl(creds, raw, 320, QStringLiteral("mp3"))
                                    : SubsonicClient::streamUrl(creds, raw, 0, QStringLiteral("raw"))).toString(QUrl::FullyEncoded);
            t.mime = mime.isEmpty() ? QStringLiteral("audio/mpeg") : mime;
            t.title = song.title;
            t.artist = song.artist;
            t.album = song.album;
            t.durationMs = qint64(c.duration) * 1000;
            if (!song.coverArt.isEmpty() && !Gid::isLocal(song.coverArt)) {
                Credentials art;
                if (m_sources->credentialsFor(song.coverArt, &art))
                    t.artUrl = SubsonicClient::coverArtUrl(art, Gid::raw(song.coverArt), 600).toString(QUrl::FullyEncoded);
            }
        } else if (Gid::isLocal(c.id)) {
            if (c.path.isEmpty())
                continue;
            t.url = c.path;
        } else if (!downloaded.isEmpty()) {
            t.url = downloaded;
        } else {
            Credentials creds;
            if (!m_sources->credentialsFor(c.id, &creds))
                continue;
            const QUrl url = SubsonicClient::streamUrl(creds, Gid::serverRaw(c.id), bitRate, format);
            const QString key = StreamCache::key(Gid::parent(c.id), bitRate, format);
            const QString cached = m_cache ? m_cache->lookup(key) : QString();
            if (!cached.isEmpty())
                t.url = cached;                       // played before: no traffic at all
            else if (offline)
                continue;                             // offline mode: nothing may be fetched
            else if (m_cache && m_cache->enabled() && !clip)
                t.fetch = m_cache->open(key, url);    // play it while it lands in the cache
            else
                t.url = url.toString(QUrl::FullyEncoded);
        }
        t.token = token;
        t.startMs = startMs;
        t.clipStartMs = c.clipStartMs;
        t.clipEndMs = c.clipEndMs;
        const int mode = m_settings->replayGain();
        if (mode != 0) {
            const bool album = mode == 2;
            double gain = 0;
            if (album ? c.hasAlbumGain : c.hasTrackGain)
                gain = album ? c.albumGain : c.trackGain;
            else if (album ? c.hasTrackGain : c.hasAlbumGain)
                gain = album ? c.trackGain : c.albumGain;
            // amplification above unity would clip without a limiter, so only attenuate
            t.gain = float(std::clamp(std::pow(10.0, gain / 20.0), 0.05, 1.0));
        }
        if (copyId)
            *copyId = c.id;
        break;
    }
    return t;
}

int Player::followingIndex(int from, bool manual) const
{
    const int n = int(m_items.size());
    if (n == 0 || from < 0)
        return -1;
    if (!manual && m_repeat == RepeatOne)
        return m_skip.contains(m_items.at(from).uid) ? -1 : from;
    for (int step = 1; step <= n; ++step) {
        int i = from + step;
        if (i >= n) {
            if (m_repeat != RepeatAll)
                return -1;
            i %= n;
        }
        if (!m_skip.contains(m_items.at(i).uid))
            return i;
    }
    return -1;
}

// How long the current track and `next` overlap; 0 = joined gaplessly.
qint64 Player::crossfadeInto(const Song &next) const
{
    const qint64 window = qint64(m_settings->crossfadeSec()) * 1000;
    if (window <= 0 || m_repeat == RepeatOne || m_sleepAtEnd || !hasCurrent() || m_isBook || m_engine->remote())
        return 0;
    const Song &cur = m_items.at(m_index).song;
    // albums meant to flow (live, concept, DJ mixes) stay gapless
    if (!cur.albumId.isEmpty() && cur.albumId == next.albumId)
        return 0;
    const qint64 shortest = window * 2 + 10000;
    if (qint64(cur.duration) * 1000 < shortest || qint64(next.duration) * 1000 < shortest)
        return 0;
    return window;
}

double Player::speed() const { return m_isBook ? m_settings->audiobookSpeed() : m_settings->playbackSpeed(); }

void Player::setSpeed(double speed)
{
    speed = qBound(0.5, qRound(speed * 20) / 20.0, 3.0);
    if (m_isBook)
        m_settings->setAudiobookSpeed(speed);
    else
        m_settings->setPlaybackSpeed(speed);   // either way applySpeed() follows the setting
}

void Player::applySpeed()
{
    const double want = qBound(0.5, speed(), 3.0);
    if (qAbs(want - m_engine->speed()) < 0.005)
        return;
    m_engine->setSpeed(want);
    Q_EMIT speedChanged();
}

void Player::setAudiobooks(Audiobooks *books)
{
    m_books = books;
    m_isBook = books && hasCurrent() && books->isAudiobook(m_items.at(m_index).song.id);
    applySpeed();
    Q_EMIT currentChanged();
}

void Player::saveBookPosition(bool tellServer)
{
    if (!m_books || !m_isBook || !hasCurrent())
        return;
    const Song song = m_items.at(m_index).song;
    m_bookSavedAt = QDateTime::currentMSecsSinceEpoch();
    m_books->savePosition(song, m_position);
    if (tellServer)
        m_books->pushServerBookmark(song, m_position);
}

void Player::scheduleNext(bool force)
{
    if (!m_loaded)
        return;
    for (int guard = 0; guard < 8; ++guard) {
        const int ni = followingIndex(m_index, false);
        if (ni < 0) {
            if (m_nextUid != 0 || force)
                m_engine->setNext({});
            m_nextUid = m_nextToken = 0;
            return;
        }
        const Item &item = m_items.at(ni);
        if (!force && item.uid == m_nextUid && m_nextToken != 0)
            return;   // already lined up
        QString copy;
        const quint64 token = ++m_token;
        Backend::Track t = makeTrack(item.song, token, 0, &copy);
        if (t.token == 0) {
            m_skip.insert(item.uid);
            continue;
        }
        t.fadeMs = crossfadeInto(item.song);
        m_handoffs.insert(token, {item.uid, copy, t.fetch ? QString() : (t.url.startsWith(QLatin1String("http")) ? QString() : t.url), t.fetch});
        m_nextToken = token;
        m_nextUid = item.uid;
        m_engine->setNext(t);
        return;
    }
}

// ---------------- transport ----------------

void Player::startIndex(int row, qint64 startMs)
{
    if (row < 0 || row >= m_items.size())
        return;
    // leaving a track by hand before its middle counts as a skip
    finishCurrent(false, duration() > 0 && m_listenedMs < duration() / 2);
    for (int guard = 0; guard < 8; ++guard) {
        const Item &item = m_items.at(row);
        QString copy;
        const quint64 token = ++m_token;
        const Backend::Track t = makeTrack(item.song, token, startMs, &copy);
        if (t.token == 0) {
            // no reachable copy of this one: try what follows
            m_skip.insert(item.uid);
            const int ni = followingIndex(row, true);
            if (ni < 0 || ni == row) {
                setError(tr("Nothing in the queue can be played: no source is available"));
                m_loaded = false;
                setWantPlay(false);
                return;
            }
            row = ni;
            startMs = 0;
            continue;
        }
        if (m_handoffs.size() > 64)
            m_handoffs.clear();
        m_handoffs.insert(token, {item.uid, copy, t.fetch ? QString() : (t.url.startsWith(QLatin1String("http")) ? QString() : t.url), t.fetch});
        m_currentToken = token;
        m_nextToken = m_nextUid = 0;
        m_index = row;
        m_loaded = true;
        m_playingCopy = copy;
        setCurrentFile(m_handoffs.value(token));
        m_engine->setPaused(false);
        m_engine->play(t);
        beginTrack(startMs);
        setWantPlay(true);
        Q_EMIT currentChanged();
        Q_EMIT playingChanged();
        scheduleNext(true);
        nowPlaying(copy);
        m_saver.start();
        maybeExtend();
        return;
    }
}

void Player::beginTrack(qint64 atMs)
{
    m_tracking = hasCurrent();
    if (m_tracking)
        m_tracked = m_items.at(m_index).song;
    m_listenedMs = 0;
    m_scrobbled = false;
    m_startedAt = QDateTime::currentMSecsSinceEpoch();
    m_position = atMs;
    m_duration = 0;
    m_tickClock.restart();
    m_isBook = m_books && hasCurrent() && m_books->isAudiobook(m_items.at(m_index).song.id);
    m_pausedAt = 0;
    applySpeed();
    Q_EMIT positionChanged();
    Q_EMIT durationChanged();
}

void Player::setWantPlay(bool want)
{
    const bool was = playing();
    m_wantPlay = want;
    if (playing())
        m_ticker.start();
    else
        m_ticker.stop();
    m_tickClock.restart();
    if (was != playing())
        Q_EMIT playingChanged();
}

void Player::setError(const QString &e)
{
    if (m_error == e)
        return;
    m_error = e;
    Q_EMIT errorChanged();
}

void Player::play()
{
    if (!hasCurrent())
        return;
    if (!m_loaded) {
        startIndex(m_index, m_position);
        return;
    }
    // back in a book after a long pause: a little earlier, to pick up the thread
    const qint64 rewind = qint64(m_settings->audiobookRewindSec()) * 1000;
    if (m_isBook && rewind > 0 && m_pausedAt > 0 && QDateTime::currentMSecsSinceEpoch() - m_pausedAt > 5 * 60000)
        seek(qMax<qint64>(0, m_position - rewind));
    m_pausedAt = 0;
    m_engine->setPaused(false);
    setWantPlay(true);
    maybeExtend();   // e.g. resumed on the last track of a restored queue
}

void Player::pause()
{
    if (!m_loaded)
        return;
    m_engine->setPaused(true);
    setWantPlay(false);
    m_pausedAt = QDateTime::currentMSecsSinceEpoch();
    saveBookPosition(true);
    save();
}

void Player::toggle()
{
    if (playing())
        pause();
    else
        play();
}

void Player::stop()
{
    m_engine->stop();
    m_loaded = false;
    m_position = 0;
    setWantPlay(false);
    Q_EMIT positionChanged();
    Q_EMIT playingChanged();
}

void Player::next()
{
    const int ni = followingIndex(m_index, true);
    if (ni >= 0)
        startIndex(ni);
}

void Player::previous()
{
    if (!hasCurrent())
        return;
    if (m_position > 3000 || m_index == 0)
        seek(0);
    else
        startIndex(m_index - 1);
}

void Player::seek(qint64 ms)
{
    if (!hasCurrent())
        return;
    const qint64 d = duration();
    ms = qBound<qint64>(0, ms, d > 0 ? qMax<qint64>(0, d - 500) : ms);
    m_position = ms;
    if (m_loaded)
        m_engine->seek(ms);
    Q_EMIT positionChanged();
    Q_EMIT seeked(ms);
}

void Player::seekBy(qint64 deltaMs) { seek(m_position + deltaMs); }

void Player::jumpTo(int row) { startIndex(row); }

void Player::cycleRepeat() { setRepeat((m_repeat + 1) % 3); }

void Player::setRepeat(int mode)
{
    mode = qBound(0, mode, 2);
    if (m_repeat == mode)
        return;
    m_repeat = mode;
    m_settings->setRepeat(mode);
    Q_EMIT modeChanged();
    scheduleNext();
    maybeExtend();
}

void Player::setVolume(double v)
{
    v = qBound(0.0, v, 1.0);
    if (qFuzzyCompare(m_volume, v))
        return;
    m_volume = v;
    m_engine->setVolume(float(v));
    m_settings->setVolume(v);
    Q_EMIT volumeChanged();
}

// ---------------- queue editing ----------------

void Player::appendItems(const QList<Song> &songs, int at)
{
    if (songs.isEmpty())
        return;
    at = qBound(0, at, int(m_items.size()));
    beginInsertRows({}, at, at + int(songs.size()) - 1);
    for (int i = 0; i < songs.size(); ++i) {
        const Item item{++m_uid, songs.at(i)};
        m_items.insert(at + i, item);
        if (m_shuffle)
            m_unshuffled.append(item.uid);
    }
    endInsertRows();
    if (m_index >= at)
        m_index += int(songs.size());
    Q_EMIT queueChanged();
}

void Player::playSongs(const QStringList &ids, int start, bool shuffled, const QString &context, qint64 positionMs)
{
    QSqlDatabase db = Database::get();
    QList<Song> songs = Store::songsByIds(db, ids);
    if (songs.isEmpty())
        return;
    // ids the library no longer knows were dropped: find the requested song again
    int row = 0;
    if (start >= 0 && start < ids.size())
        for (int i = 0; i < songs.size(); ++i)
            if (songs.at(i).id == ids.at(start))
                row = i;
    beginResetModel();
    m_items.clear();
    m_skip.clear();
    m_unshuffled.clear();
    for (const Song &s : std::as_const(songs))
        m_items.append({++m_uid, s});
    m_index = -1;
    if (shuffled) {
        for (const Item &it : std::as_const(m_items))
            m_unshuffled.append(it.uid);
        std::shuffle(m_items.begin(), m_items.end(), *QRandomGenerator::global());
        row = 0;
    }
    endResetModel();
    if (m_shuffle != shuffled) {
        m_shuffle = shuffled;
        Q_EMIT modeChanged();
    }
    setError({});
    m_failures = 0;
    finishCurrent(false, duration() > 0 && m_listenedMs < duration() / 2);
    m_context = context;
    m_radio = false;
    m_exhausted = m_extending = false;
    Q_EMIT modeChanged();
    Q_EMIT queueChanged();
    startIndex(row, qMax<qint64>(0, positionMs));
}

void Player::enqueue(const QStringList &ids)
{
    QSqlDatabase db = Database::get();
    const bool wasEmpty = m_items.isEmpty();
    appendItems(Store::songsByIds(db, ids), int(m_items.size()));
    if (wasEmpty && !m_items.isEmpty())
        startIndex(0);
    else
        scheduleNext();
    m_saver.start();
}

void Player::playNext(const QStringList &ids)
{
    QSqlDatabase db = Database::get();
    const bool wasEmpty = m_items.isEmpty();
    appendItems(Store::songsByIds(db, ids), m_index + 1);
    if (wasEmpty && !m_items.isEmpty())
        startIndex(0);
    else
        scheduleNext();
    m_saver.start();
}

void Player::removeAt(int row)
{
    if (row < 0 || row >= m_items.size())
        return;
    if (m_items.size() == 1) {
        clear();
        return;
    }
    const bool wasCurrent = row == m_index;
    const bool wasPlaying = playing();
    beginRemoveRows({}, row, row);
    m_unshuffled.removeAll(m_items.at(row).uid);
    m_items.removeAt(row);
    endRemoveRows();
    if (row < m_index)
        --m_index;
    Q_EMIT queueChanged();
    if (wasCurrent) {
        m_index = qMin(row, int(m_items.size()) - 1);
        if (wasPlaying) {
            startIndex(m_index);
        } else {
            m_engine->stop();
            m_loaded = false;
            m_position = 0;
            Q_EMIT positionChanged();
        }
    } else {
        scheduleNext();
    }
    Q_EMIT currentChanged();
    m_saver.start();
}

void Player::move(int from, int to)
{
    const int n = int(m_items.size());
    if (from < 0 || from >= n || to < 0 || to >= n || from == to)
        return;
    beginMoveRows({}, from, from, {}, to > from ? to + 1 : to);
    m_items.move(from, to);
    endMoveRows();
    if (m_index == from)
        m_index = to;
    else if (from < m_index && to >= m_index)
        --m_index;
    else if (from > m_index && to <= m_index)
        ++m_index;
    Q_EMIT currentChanged();
    Q_EMIT queueChanged();
    scheduleNext();
    m_saver.start();
}

void Player::clear()
{
    finishCurrent(false, false);
    m_context.clear();
    m_radio = false;
    m_exhausted = m_extending = false;
    m_engine->stop();
    beginResetModel();
    m_items.clear();
    m_unshuffled.clear();
    m_skip.clear();
    m_index = -1;
    endResetModel();
    m_loaded = false;
    m_position = 0;
    m_duration = 0;
    m_nextToken = m_nextUid = 0;
    setWantPlay(false);
    Q_EMIT queueChanged();
    Q_EMIT currentChanged();
    Q_EMIT positionChanged();
    Q_EMIT durationChanged();
    Q_EMIT playingChanged();
    m_saver.start();
}

void Player::setShuffle(bool on)
{
    if (m_shuffle == on)
        return;
    m_shuffle = on;
    if (!m_items.isEmpty()) {
        const quint64 currentUid = hasCurrent() ? m_items.at(m_index).uid : 0;
        Q_EMIT layoutAboutToBeChanged();
        if (on) {
            // the current track stays where it is; what comes after it is mixed
            m_unshuffled.clear();
            for (const Item &it : std::as_const(m_items))
                m_unshuffled.append(it.uid);
            std::shuffle(m_items.begin() + (m_index + 1), m_items.end(), *QRandomGenerator::global());
        } else {
            QHash<quint64, int> order;
            for (int i = 0; i < m_unshuffled.size(); ++i)
                order.insert(m_unshuffled.at(i), i);
            std::stable_sort(m_items.begin(), m_items.end(), [&](const Item &a, const Item &b) {
                return order.value(a.uid, INT_MAX) < order.value(b.uid, INT_MAX);
            });
            m_unshuffled.clear();
        }
        Q_EMIT layoutChanged();
        if (currentUid)
            m_index = indexOfUid(currentUid);
        Q_EMIT currentChanged();
        Q_EMIT queueChanged();
        scheduleNext();
        m_saver.start();
    }
    Q_EMIT modeChanged();
}

// ---------------- engine events ----------------

void Player::onStarted(quint64 token)
{
    m_failures = 0;
    setError({});
    if (token == m_currentToken) {
        m_duration = m_engine->durationMs();
        Q_EMIT durationChanged();
        return;
    }
    if (token != m_nextToken)
        return;   // something from before the last jump
    const Handoff h = m_handoffs.value(token);
    const int row = indexOfUid(h.uid);
    if (row < 0)
        return;
    // the next track became audible without a gap
    const Song before = currentSong();
    const bool wasBook = m_isBook;
    finishCurrent(true, false);
    // the last chapter ran out: what follows belongs to something else
    if (wasBook && m_books && before.albumId != m_items.at(row).song.albumId)
        m_books->savePosition(before, 0, true);
    if (m_sleepAtEnd) {   // "stop after this track": the next one is loaded, but waits
        m_sleepAtEnd = false;
        Q_EMIT sleepChanged();
        m_index = row;
        m_currentToken = token;
        m_nextToken = m_nextUid = 0;
        m_playingCopy = h.copyId;
        beginTrack(0);
        Q_EMIT currentChanged();
        pause();
        seek(0);
        scheduleNext();
        return;
    }
    m_index = row;
    m_currentToken = token;
    m_nextToken = m_nextUid = 0;
    m_playingCopy = h.copyId;
    setCurrentFile(h);
    beginTrack(0);
    m_duration = m_engine->durationMs();
    Q_EMIT durationChanged();
    Q_EMIT currentChanged();
    scheduleNext();
    nowPlaying(h.copyId);
    m_saver.start();
    maybeExtend();
}

void Player::onFinished()
{
    if (m_sleepAtEnd) {
        m_sleepAtEnd = false;
        Q_EMIT sleepChanged();
        finishCurrent(true, false);
        m_loaded = false;
        m_position = 0;
        setWantPlay(false);
        Q_EMIT positionChanged();
        Q_EMIT playingChanged();
        save();
        return;
    }
    // The engine ran dry. Normally that is the end of the queue — but it also happens when the
    // track that should have followed could not be lined up in time (its source just failed).
    finishCurrent(true, false);
    const int ni = followingIndex(m_index, false);
    if (m_isBook && m_books && hasCurrent() && (ni < 0 || m_items.at(ni).song.albumId != m_items.at(m_index).song.albumId))
        m_books->savePosition(m_items.at(m_index).song, 0, true);
    if (m_wantPlay && ni >= 0 && ++m_failures < 5) {
        startIndex(ni);
        return;
    }
    m_loaded = false;
    m_position = 0;
    setWantPlay(false);
    Q_EMIT positionChanged();
    Q_EMIT playingChanged();
    save();
}

void Player::onFailed(quint64 token, const QString &error)
{
    const auto it = m_handoffs.constFind(token);
    if (it == m_handoffs.constEnd())
        return;
    const Handoff h = *it;
    m_failedCopies.insert(h.copyId, QDateTime::currentMSecsSinceEpoch());
    const int row = indexOfUid(h.uid);
    if (row < 0)
        return;
    if (token == m_nextToken) {
        // makeTrack now avoids the failed copy; an item with no other copy gets skipped
        m_nextToken = m_nextUid = 0;
        scheduleNext(true);
        return;
    }
    if (token != m_currentToken)
        return;
    QString copy;
    const quint64 retry = ++m_token;
    const Backend::Track t = makeTrack(m_items.at(row).song, retry, m_position, &copy);
    if (t.token != 0) {   // another source has the same recording
        m_handoffs.insert(retry, {h.uid, copy, t.fetch ? QString() : (t.url.startsWith(QLatin1String("http")) ? QString() : t.url), t.fetch});
        m_currentToken = retry;
        m_playingCopy = copy;
        setCurrentFile(m_handoffs.value(retry));
        m_engine->play(t);
        scheduleNext(true);
        return;
    }
    setError(tr("Cannot play “%1”: %2").arg(m_items.at(row).song.title, error));
    m_skip.insert(h.uid);
    const int ni = followingIndex(row, true);
    if (ni >= 0 && ni != row && ++m_failures < 5) {
        startIndex(ni);
    } else {
        m_engine->stop();
        m_loaded = false;
        setWantPlay(false);
        Q_EMIT playingChanged();
    }
}

void Player::onStar(const QString &id, const QString &type, bool starred)
{
    if (type != QLatin1String("song"))
        return;
    for (int i = 0; i < m_items.size(); ++i) {
        if (m_items.at(i).song.id != id)
            continue;
        m_items[i].song.starred = starred;
        Q_EMIT dataChanged(QAbstractListModel::index(i), QAbstractListModel::index(i), {StarredRole});
        if (i == m_index)
            Q_EMIT currentChanged();
    }
}

// ---------------- ticking: position, statistics ----------------

void Player::tick()
{
    const qint64 elapsed = m_tickClock.restart();
    updateFile();
    const bool buffering = m_engine->buffering();
    if (buffering != m_buffering) {
        m_buffering = buffering;
        Q_EMIT bufferingChanged();
    }
    if (m_engine->audibleToken() == m_currentToken) {
        const qint64 pos = m_engine->positionMs();
        if (pos != m_position) {
            m_position = pos;
            Q_EMIT positionChanged();
        }
        const qint64 d = m_engine->durationMs();
        if (d > 0 && d != m_duration) {
            m_duration = d;
            Q_EMIT durationChanged();
        }
    }
    if (!hasCurrent() || buffering)
        return;
    if (m_isBook && playing() && QDateTime::currentMSecsSinceEpoch() - m_bookSavedAt > 10000)
        saveBookPosition(false);
    // listened time counts real time, so seeking forward doesn't fake a play
    m_listenedMs += qMin<qint64>(elapsed, 1000);
    const qint64 threshold = qMax<qint64>(30000, qMin<qint64>(duration() / 2, 240000));
    if (!m_scrobbled && m_listenedMs >= threshold) {
        m_scrobbled = true;
        const Song song = m_items.at(m_index).song;
        QSqlDatabase db = Database::get();
        Store::markPlayed(db, song, QDateTime::currentMSecsSinceEpoch());
        // a slice of an album image is not a play of that file as the server sees it
        if (m_settings->scrobble() && !m_playingCopy.isEmpty() && !Gid::isClientOnly(m_playingCopy)) {
            Store::addPending(db, PendingType::Scrobble, m_playingCopy, QStringLiteral("song"), m_startedAt);
            SourceStore *sources = m_sources;
            QThreadPool::globalInstance()->start([sources] { SyncJob::flushPending(*sources); });
        }
    }
    if (++m_ticksSinceSave >= 40) {   // every ten seconds
        m_ticksSinceSave = 0;
        save();
    }
}

void Player::nowPlaying(const QString &copyId)
{
    Credentials creds;
    if (!m_settings->scrobble() || Gid::isVirtual(copyId) || !m_sources->credentialsFor(copyId, &creds))
        return;
    const QString raw = Gid::serverRaw(copyId);
    QThreadPool::globalInstance()->start([creds, raw] {
        try {
            SubsonicClient(creds).scrobble(raw, QDateTime::currentMSecsSinceEpoch(), false);
        } catch (const SubsonicError &) {
            // "now playing" is not worth retrying
        }
    });
}

// ---------------- persistence ----------------

void Player::save()
{
    QSqlDatabase db = Database::get();
    if (!db.isOpen())
        return;
    Database::Transaction tx(db);
    Database::exec(db, QStringLiteral("DELETE FROM queue_items"));
    QSqlQuery q(db);
    q.prepare(QStringLiteral("INSERT INTO queue_items (position, songId) VALUES (?,?)"));
    for (int i = 0; i < m_items.size(); ++i) {
        q.addBindValue(i);
        q.addBindValue(m_items.at(i).song.id);
        q.exec();
    }
    Store::setMeta(db, QStringLiteral("queueIndex"), QString::number(m_index));
    Store::setMeta(db, QStringLiteral("queuePosition"), QString::number(m_position));
    Store::setMeta(db, QStringLiteral("queueContext"), m_context);
    tx.commit();
}

void Player::restore()
{
    QSqlDatabase db = Database::get();
    QStringList ids;
    QSqlQuery q = Database::exec(db, QStringLiteral("SELECT songId FROM queue_items ORDER BY position"));
    while (q.next())
        ids << q.value(0).toString();
    q.finish();
    const QList<Song> songs = Store::songsByIds(db, ids);
    if (songs.isEmpty())
        return;
    for (const Song &s : songs)
        m_items.append({++m_uid, s});
    // rows may have vanished from the library since: only trust the index if nothing did
    const bool intact = songs.size() == ids.size();
    m_index = intact ? qBound(0, Store::meta(db, QStringLiteral("queueIndex"), QStringLiteral("0")).toInt(),
                              int(m_items.size()) - 1) : 0;
    m_position = intact ? qMax<qint64>(0, Store::meta(db, QStringLiteral("queuePosition")).toLongLong()) : 0;
    m_context = Store::meta(db, QStringLiteral("queueContext"));
}

// ---------------- the listening log and endless playback ----------------

// Closes the listening session of the current track: one row in play_events, one entry in
// this session's history. Mixes and radio learn from both.
void Player::finishCurrent(bool completed, bool skipped)
{
    if (!m_tracking)
        return;
    m_tracking = false;
    if (m_listenedMs < 3000 && !completed)
        return;   // an accidental tap is not a signal
    m_session.append({m_tracked.id, skipped});
    while (m_session.size() > 30)
        m_session.removeFirst();
    QSqlDatabase db = Database::get();
    const qint64 durationMs = m_duration > 0 ? m_duration : qint64(m_tracked.duration) * 1000;
    Database::exec(db,
                   QStringLiteral("INSERT INTO play_events (songId, artistId, albumId, startedAt, listenedMs, durationMs, "
                                  "skipped, completed) VALUES (?,?,?,?,?,?,?,?)"),
                   {m_tracked.id, m_tracked.artistId.isEmpty() ? QVariant() : QVariant(m_tracked.artistId),
                    m_tracked.albumId.isEmpty() ? QVariant() : QVariant(m_tracked.albumId), m_startedAt, m_listenedMs,
                    durationMs, skipped, completed});
}

QList<QPair<QString, bool>> Player::sessionHistory() const
{
    if (!m_session.isEmpty())
        return m_session;
    // a fresh start with a restored queue: seed from what is queued up to the current track
    QList<QPair<QString, bool>> out;
    for (int i = qMax(0, m_index - 9); i <= m_index && i < m_items.size(); ++i)
        out.append({m_items.at(i).song.id, false});
    return out;
}

QStringList Player::queueIds() const
{
    QStringList ids;
    for (const Item &it : m_items)
        ids << it.song.id;
    return ids;
}

void Player::setRadio(bool on)
{
    if (m_radio == on)
        return;
    m_radio = on;
    m_exhausted = false;
    Q_EMIT modeChanged();
    maybeExtend();
}

// Endless playback. With fewer than three tracks left: radio (if switched on) → more of the same
// mix → nothing for the listener's own playlists → otherwise radio seeded by this session.
void Player::maybeExtend()
{
    if (!hasCurrent() || m_extending || m_exhausted || m_repeat != RepeatOff)
        return;
    if (m_items.size() - m_index - 1 >= 3)
        return;
    QString mode, key;
    if (m_radio || m_context == QLatin1String("radio")) {
        mode = QStringLiteral("radio");
    } else if (m_context.startsWith(QLatin1String("mix:"))) {
        mode = QStringLiteral("mix");
        key = m_context.mid(4);
    } else if (m_context == QLatin1String("playlist")) {
        return;
    } else if (m_settings->autoplay()) {
        mode = QStringLiteral("radio");
    } else {
        return;
    }
    m_extending = true;
    Q_EMIT continuationNeeded(mode, key);
}

void Player::appendContinuation(const QStringList &ids)
{
    if (!m_extending)
        return;   // the queue was replaced meanwhile
    m_extending = false;
    QSqlDatabase db = Database::get();
    const QStringList inQueue = queueIds();
    const QSet<QString> queued(inQueue.cbegin(), inQueue.cend());
    QList<Song> songs;
    for (const Song &s : Store::songsByIds(db, ids))
        if (!queued.contains(s.id))
            songs.append(s);
    if (songs.isEmpty()) {
        m_exhausted = true;   // nothing left to add: do not ask again for this queue
        return;
    }
    appendItems(songs, int(m_items.size()));
    scheduleNext();
    m_saver.start();
}

// ---------------- sleep timer ----------------

int Player::sleepRemaining() const
{
    if (m_sleepEndsAt <= 0)
        return 0;
    return int(qMax<qint64>(1, (m_sleepEndsAt - QDateTime::currentMSecsSinceEpoch() + 999) / 1000));
}

void Player::sleepIn(int minutes)
{
    cancelSleep();
    if (minutes <= 0)
        return;
    m_sleepEndsAt = QDateTime::currentMSecsSinceEpoch() + qint64(minutes) * 60000;
    m_sleepTimer.start();
    Q_EMIT sleepChanged();
}

void Player::sleepAfterThisTrack()
{
    cancelSleep();
    m_sleepAtEnd = true;
    Q_EMIT sleepChanged();
}

void Player::cancelSleep()
{
    const bool was = m_sleepEndsAt > 0 || m_sleepAtEnd;
    m_sleepEndsAt = 0;
    m_sleepAtEnd = false;
    m_sleepTimer.stop();
    m_engine->setVolume(float(m_volume));   // also when cancelled in the middle of the fade
    if (was)
        Q_EMIT sleepChanged();
}

void Player::sleepTick()
{
    const qint64 left = m_sleepEndsAt - QDateTime::currentMSecsSinceEpoch();
    if (left <= 0) {
        pause();
        cancelSleep();
        return;
    }
    if (left < 15000)   // the last quarter of a minute fades out
        m_engine->setVolume(float(m_volume * double(left) / 15000.0));
    Q_EMIT sleepChanged();
}
