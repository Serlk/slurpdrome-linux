#pragma once
#include <QObject>
#include <QSettings>

// User preferences, kept in <config>/slurpdrome/settings.ini.
class Settings : public QObject
{
    Q_OBJECT
#define SLURP_SETTING(Type, name, Setter, key, fallback)                                             \
    Q_PROPERTY(Type name READ name WRITE Setter NOTIFY changed)                                       \
public:                                                                                              \
    Type name() const { return m_store.value(QStringLiteral(key), fallback).value<Type>(); }         \
    void Setter(const Type &v)                                                                       \
    {                                                                                                \
        if (name() == v)                                                                             \
            return;                                                                                  \
        m_store.setValue(QStringLiteral(key), v);                                                    \
        Q_EMIT changed();                                                                            \
    }

    SLURP_SETTING(int, replayGain, setReplayGain, "player/replayGain", 0)          // 0 off, 1 track, 2 album
    SLURP_SETTING(bool, scrobble, setScrobble, "player/scrobble", true)
    SLURP_SETTING(int, maxBitRate, setMaxBitRate, "stream/maxBitRate", 0)          // kbit/s, 0 = original
    SLURP_SETTING(QString, streamFormat, setStreamFormat, "stream/format", QStringLiteral("raw"))
    SLURP_SETTING(int, maxBitRateMobile, setMaxBitRateMobile, "stream/maxBitRateMobile", 0)   // on metered networks
    SLURP_SETTING(int, streamCacheMb, setStreamCacheMb, "stream/cacheMb", 1024)       // 0 = no cache
    SLURP_SETTING(int, downloadBitRate, setDownloadBitRate, "offline/bitRate", 0)     // 0 = original files
    SLURP_SETTING(int, downloadNetwork, setDownloadNetwork, "offline/network", 0)     // 0 unmetered only, 1 any
    SLURP_SETTING(bool, autoDownloadFavorites, setAutoDownloadFavorites, "offline/autoFavorites", false)
    SLURP_SETTING(bool, offlineMode, setOfflineMode, "offline/mode", false)
    SLURP_SETTING(bool, autoplay, setAutoplay, "player/autoplay", true)               // radio after the queue ends
    SLURP_SETTING(int, crossfadeSec, setCrossfadeSec, "player/crossfadeSec", 0)        // 0 = gapless
    SLURP_SETTING(double, playbackSpeed, setPlaybackSpeed, "player/speed", 1.0)
    SLURP_SETTING(bool, skipSilence, setSkipSilence, "player/skipSilence", false)
    SLURP_SETTING(bool, pauseOnDisconnect, setPauseOnDisconnect, "player/pauseOnDisconnect", true)
    SLURP_SETTING(bool, keepAwake, setKeepAwake, "player/keepAwake", true)             // no suspend while playing
    SLURP_SETTING(QString, audiobookGenres, setAudiobookGenres, "books/genres",
                  QStringLiteral("audiobook, audiobooks, аудиокнига, аудиокниги, spoken word, радиоспектакль"))
    SLURP_SETTING(bool, audiobookLongTracks, setAudiobookLongTracks, "books/longTracks", true)
    SLURP_SETTING(double, audiobookSpeed, setAudiobookSpeed, "books/speed", 1.0)
    SLURP_SETTING(int, audiobookRewindSec, setAudiobookRewindSec, "books/rewindSec", 15)   // after a long pause
    SLURP_SETTING(int, mixDiscovery, setMixDiscovery, "mix/discovery", 30)            // % of unheard tracks in "My Mix"
    SLURP_SETTING(int, mixExcludeRecentHours, setMixExcludeRecentHours, "mix/excludeRecentHours", 48)
    SLURP_SETTING(int, mixSize, setMixSize, "mix/size", 50)
    SLURP_SETTING(int, autoSyncHours, setAutoSyncHours, "sync/autoHours", 12)
    SLURP_SETTING(int, seekStepSec, setSeekStepSec, "player/seekStep", 10)
    SLURP_SETTING(double, volume, setVolume, "player/volume", 1.0)
    SLURP_SETTING(int, repeat, setRepeat, "player/repeat", 0)                      // 0 off, 1 all, 2 one
    SLURP_SETTING(int, theme, setTheme, "ui/theme", 0)                             // 0 system, 1 light, 2 dark
    SLURP_SETTING(QString, accent, setAccent, "ui/accent", QStringLiteral("#ff6b35"))
    SLURP_SETTING(bool, reduceMotion, setReduceMotion, "ui/reduceMotion", false)
    SLURP_SETTING(bool, pureBlack, setPureBlack, "ui/pureBlack", false)
    SLURP_SETTING(int, layout, setLayout, "ui/layout", 0)                          // 0 automatic, 1 phone, 2 desktop
    SLURP_SETTING(bool, blur, setBlur, "ui/blur", true)                           // frosted glass behind the bars
    SLURP_SETTING(QString, albumSort, setAlbumSort, "ui/albumSort", QStringLiteral("name"))
#undef SLURP_SETTING

public:
    explicit Settings(const QString &file, QObject *parent = nullptr)
        : QObject(parent), m_store(file, QSettings::IniFormat) {}

Q_SIGNALS:
    void changed();

private:
    QSettings m_store;
};
