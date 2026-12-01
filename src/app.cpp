#include "app.h"
#include "data/audiobooks.h"
#include "dlna/dlna.h"
#include "data/covers.h"
#include "data/database.h"
#include "core/gid.h"
#include "data/library.h"
#include "data/localscan.h"
#include "data/lyrics.h"
#include "data/mixes.h"
#include "data/offline.h"
#include "data/sync.h"
#include "player/engine.h"
#include "player/equalizer.h"
#include "player/output.h"
#include "sys/device.h"
#include "sys/inhibit.h"
#include "player/mpris.h"
#include "player/player.h"
#include "player/waveform.h"
#include "settings.h"
#include <QCoreApplication>
#include <QPointer>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QStandardPaths>
#include <QThreadPool>
#include <QUrl>

App::Paths App::Paths::standard()
{
    return {QStandardPaths::writableLocation(QStandardPaths::AppDataLocation),
            QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation),
            QStandardPaths::writableLocation(QStandardPaths::CacheLocation)};
}

App::Paths App::Paths::under(const QString &root)
{
    return {root + QStringLiteral("/data"), root + QStringLiteral("/config"), root + QStringLiteral("/cache")};
}

App::App(const Paths &paths, std::unique_ptr<AudioOutput> output, QObject *parent) : QObject(parent)
{
    m_ok = Database::init(paths.data + QStringLiteral("/library.db"), &m_startupError);
    if (!m_ok)
        return;
    m_settings = new Settings(paths.config + QStringLiteral("/settings.ini"), this);
    m_sources = new SourceStore(paths.config + QStringLiteral("/sources.json"), this);
    m_sync = new SyncManager(m_sources, this);
    m_library = new Library(m_sources, this);
    m_covers = std::make_unique<Covers>(m_sources, paths.cache + QStringLiteral("/covers"));
    Network::watch();
    Waveform::setCacheDir(paths.cache + QStringLiteral("/waveforms"));
    m_cache = std::make_unique<StreamCache>(paths.cache + QStringLiteral("/stream"));
    m_cache->setLimitMb(m_settings->streamCacheMb());
    connect(m_settings, &Settings::changed, this, [this] {
        m_cache->setLimitMb(m_settings->streamCacheMb());
        m_cache->trim();
    });
    m_downloads = new Downloads(m_sources, m_settings, m_cache.get(), paths.data + QStringLiteral("/downloads"), this);
    const bool realOutput = output != nullptr;
    m_engine = new Engine(std::move(output), this);
    m_engine->setSkipSilence(m_settings->skipSilence());
    connect(m_settings, &Settings::changed, m_engine, [this] { m_engine->setSkipSilence(m_settings->skipSilence()); });
    m_equalizer = new Equalizer(m_engine, paths.config + QStringLiteral("/equalizer.json"), paths.cache, this);
    m_player = new Player(m_engine, m_sources, m_settings, m_library, m_cache.get(), this);
    m_dlna = new Dlna(m_player, m_engine, this);
    m_device = new Device(m_settings, this);
    m_books = new Audiobooks(m_sources, m_settings, this);
    m_player->setAudiobooks(m_books);
    connect(m_sync, &SyncManager::libraryChanged, m_books, [this] {
        m_books->libraryChanged();
        m_books->pullServerBookmarks();   // where another device stopped
    });
    m_mixes = new Mixes(m_sources, m_settings, m_player, this);
    m_lyrics = new Lyrics(m_sources, m_player, this);
    connect(m_sync, &SyncManager::libraryChanged, m_mixes, &Mixes::invalidate);
    m_mpris = new Mpris(m_player, m_covers.get(), this);
    connect(m_sync, &SyncManager::libraryChanged, m_library, &Library::refresh);
    // new tracks in a pinned album, a playlist that changed, a favourite added: fetch them
    connect(m_sync, &SyncManager::libraryChanged, m_downloads, &Downloads::reconcile);
    connect(m_library, &Library::starChanged, m_downloads, [this](const QString &, const QString &type) {
        if (type == QLatin1String("song") && m_settings->autoDownloadFavorites())
            m_downloads->reconcile();
    });
    connect(m_downloads, &Downloads::songChanged, m_library, &Library::downloadChanged);
    connect(m_mpris, &Mpris::raiseRequested, this, &App::raiseRequested);

    // the output device: equaliser profiles follow it, and music does not go on through the
    // speaker when the headphones are gone
    if (AudioOutput *out = m_engine->output())
        out->watchDevice([eq = QPointer<Equalizer>(m_equalizer)](const AudioOutput::Device &d) {
            const QString key = QString::fromStdString(d.key), label = QString::fromStdString(d.label);
            QMetaObject::invokeMethod(qApp, [eq, key, label, external = d.external] {
                if (eq)
                    eq->setDevice(key, label, external);
            }, Qt::QueuedConnection);
        });
    connect(m_equalizer, &Equalizer::deviceLost, this, [this] {
        if (m_settings->pauseOnDisconnect() && m_player->playing())
            m_player->pause();
    });
    if (realOutput) {
        m_inhibitor = new SleepInhibitor(this);
        auto update = [this] { m_inhibitor->setActive(m_player->playing() && m_settings->keepAwake()); };
        connect(m_player, &Player::playingChanged, this, update);
        connect(m_settings, &Settings::changed, this, update);
    }
    connect(m_mpris, &Mpris::quitRequested, qApp, &QCoreApplication::quit, Qt::QueuedConnection);
}

App::~App()
{
    // the workers that may still run use these objects: let them finish first
    if (m_sync)
        m_sync->cancel();
    QThreadPool::globalInstance()->waitForDone(5000);
}

QString App::version() const { return QStringLiteral(SLURPDROME_VERSION); }

void App::expose(QQmlApplicationEngine *engine)
{
    qmlRegisterType<LibraryModel>("Slurpdrome", 1, 0, "LibraryModel");
    qmlRegisterType<ArtColor>("Slurpdrome", 1, 0, "ArtColor");
    ArtColor::setCovers(m_covers.get());
    QQmlContext *ctx = engine->rootContext();
    ctx->setContextProperty(QStringLiteral("app"), this);
    ctx->setContextProperty(QStringLiteral("settings"), m_settings);
    ctx->setContextProperty(QStringLiteral("sources"), m_sources);
    ctx->setContextProperty(QStringLiteral("sync"), m_sync);
    ctx->setContextProperty(QStringLiteral("library"), m_library);
    ctx->setContextProperty(QStringLiteral("player"), m_player);
    ctx->setContextProperty(QStringLiteral("downloads"), m_downloads);
    ctx->setContextProperty(QStringLiteral("mixes"), m_mixes);
    ctx->setContextProperty(QStringLiteral("lyrics"), m_lyrics);
    ctx->setContextProperty(QStringLiteral("equalizer"), m_equalizer);
    ctx->setContextProperty(QStringLiteral("audiobooks"), m_books);
    ctx->setContextProperty(QStringLiteral("dlna"), m_dlna);
    ctx->setContextProperty(QStringLiteral("device"), m_device);
    engine->addImageProvider(QStringLiteral("cover"), new CoverProvider(m_covers.get()));
}

void App::addServer(const QString &url, const QString &username, const QString &password, const QString &name)
{
    if (m_busy)
        return;
    if (url.trimmed().isEmpty() || username.trimmed().isEmpty()) {
        Q_EMIT serverRejected(tr("Enter the server address and the user name"));
        return;
    }
    m_busy = true;
    Q_EMIT busyChanged();
    const Credentials creds = Credentials::create(url, username, password);
    const QString id = m_sources->nextServerId();
    QThreadPool::globalInstance()->start([this, creds, id, name] {
        QString error;
        try {
            SubsonicClient(creds).call(QStringLiteral("ping"), {}, false);
        } catch (const SubsonicError &e) {
            error = e.message;
        }
        QMetaObject::invokeMethod(this, [this, creds, id, name, error] {
            m_busy = false;
            Q_EMIT busyChanged();
            if (!error.isEmpty()) {
                Q_EMIT serverRejected(error);
                return;
            }
            Source s;
            s.id = id;
            s.name = name.trimmed().isEmpty() ? QUrl(creds.baseUrl).host() : name.trimmed();
            s.baseUrl = creds.baseUrl;
            s.username = creds.username;
            s.token = creds.token;
            s.salt = creds.salt;
            m_sources->upsert(s);
            Q_EMIT serverAdded(id);
            m_sync->sync(id);
        }, Qt::QueuedConnection);
    });
}

double App::cacheMegabytes() const { return double(m_cache->usedBytes()) / (1024.0 * 1024.0); }

void App::clearCache()
{
    m_cache->clear();
    Q_EMIT storageChanged();
}

void App::removeSource(const QString &id)
{
    m_sync->cancel();
    m_sync->wait();
    m_sources->remove(id);
    m_sync->purge(id);
    QSqlDatabase db = Database::get();
    QStringList gone;
    QSqlQuery q = Database::exec(db, QStringLiteral("SELECT songId FROM downloads WHERE songId LIKE ?"), {id + QStringLiteral("~%")});
    while (q.next())
        gone << q.value(0).toString();
    q.finish();
    m_downloads->remove(gone);
}

bool App::localMusic() const
{
    Source s;
    return m_sources->find(Gid::LocalSource, &s);
}

QStringList App::localFolders() const
{
    Source s;
    if (m_sources->find(Gid::LocalSource, &s) && !s.folders.isEmpty())
        return s.folders;
    return LocalScan::defaultFolders();
}

void App::setLocalMusic(bool on, const QStringList &folders)
{
    if (!on) {
        if (localMusic())
            removeSource(Gid::LocalSource);
        return;
    }
    Source s;
    s.id = Gid::LocalSource;
    s.server = false;
    s.name = tr("This device");
    s.folders = folders;
    m_sources->upsert(s);
    m_sync->sync(s.id);
}
