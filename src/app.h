#pragma once
#include <QObject>
#include <memory>

class Settings;
class SourceStore;
class SyncManager;
class Library;
class Covers;
class StreamCache;
class Downloads;
class Mixes;
class Lyrics;
class Audiobooks;
class Dlna;
class Device;
class Engine;
class Equalizer;
class SleepInhibitor;
class Player;
class Mpris;
class QQmlApplicationEngine;
class AudioOutput;

// Owns the pieces and wires them together; also what QML calls for things that span several
// of them (adding or removing a server).
class App : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString version READ version CONSTANT)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
public:
    struct Paths {
        QString data, config, cache;
        static Paths standard();
        static Paths under(const QString &root);   // everything below one directory (tests)
    };
    // A null output keeps the engine silent: the caller pulls the audio (tests).
    App(const Paths &paths, std::unique_ptr<AudioOutput> output, QObject *parent = nullptr);
    ~App() override;

    QString version() const;
    bool busy() const { return m_busy; }
    bool ok() const { return m_ok; }
    QString startupError() const { return m_startupError; }

    // Publishes the objects to QML (context properties: app, settings, sources, sync, library,
    // player, downloads) and installs the cover image provider.
    void expose(QQmlApplicationEngine *engine);

    Settings *settings() const { return m_settings; }
    SourceStore *sources() const { return m_sources; }
    SyncManager *sync() const { return m_sync; }
    Library *library() const { return m_library; }
    Player *player() const { return m_player; }
    Engine *engine() const { return m_engine; }
    Mpris *mpris() const { return m_mpris; }
    Covers *covers() const { return m_covers.get(); }
    Downloads *downloads() const { return m_downloads; }
    Mixes *mixes() const { return m_mixes; }
    Lyrics *lyrics() const { return m_lyrics; }
    Audiobooks *audiobooks() const { return m_books; }
    Dlna *dlna() const { return m_dlna; }
    Equalizer *equalizer() const { return m_equalizer; }
    StreamCache *cache() const { return m_cache.get(); }

    Q_INVOKABLE double cacheMegabytes() const;
    Q_INVOKABLE void clearCache();

    // Checks the credentials against the server, then adds it and starts the first sync.
    Q_INVOKABLE void addServer(const QString &url, const QString &username, const QString &password,
                               const QString &name = {});
    Q_INVOKABLE void removeSource(const QString &id);
    // Music on this device: the folders to look in (empty list = the standard Music folder).
    // Switching it on scans at once; switching it off drops its tracks from the library.
    Q_INVOKABLE void setLocalMusic(bool on, const QStringList &folders = {});
    Q_INVOKABLE bool localMusic() const;
    Q_INVOKABLE QStringList localFolders() const;

Q_SIGNALS:
    void busyChanged();
    void serverAdded(const QString &id);
    void serverRejected(const QString &error);
    void raiseRequested();
    void storageChanged();

private:
    bool m_ok = false, m_busy = false;
    QString m_startupError;
    Settings *m_settings = nullptr;
    SourceStore *m_sources = nullptr;
    SyncManager *m_sync = nullptr;
    Library *m_library = nullptr;
    std::unique_ptr<Covers> m_covers;
    std::unique_ptr<StreamCache> m_cache;
    Downloads *m_downloads = nullptr;
    Mixes *m_mixes = nullptr;
    Lyrics *m_lyrics = nullptr;
    Audiobooks *m_books = nullptr;
    Dlna *m_dlna = nullptr;
    Device *m_device = nullptr;
    Engine *m_engine = nullptr;
    Equalizer *m_equalizer = nullptr;
    SleepInhibitor *m_inhibitor = nullptr;
    Player *m_player = nullptr;
    Mpris *m_mpris = nullptr;
};
