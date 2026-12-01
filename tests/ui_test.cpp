// The whole application against the in-process fake server, with the real QML UI rendered
// offscreen: sync, keyboard navigation, playback with a gapless change of track, failover to
// another source, queue editing, restoring the queue. Screenshots land in <build>/screens.
#include "app.h"
#include "data/audiobooks.h"
#include "data/covers.h"
#include "data/database.h"
#include "data/library.h"
#include "data/lyrics.h"
#include "data/mixes.h"
#include "data/smart.h"
#include "data/offline.h"
#include "data/sync.h"
#include "dlna/dlna.h"
#include "fakerenderer.h"
#include "fakeserver.h"
#include "player/engine.h"
#include "player/equalizer.h"
#include "player/output.h"
#include "player/player.h"
#include "settings.h"
#include <QDir>
#include <QImage>
#include <QElapsedTimer>
#include <QPointingDevice>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlExpression>
#include "sys/device.h"
#include <QCursor>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTranslator>

static QStringList g_warnings;
static QtMessageHandler g_previous = nullptr;
static void collect(QtMsgType type, const QMessageLogContext &ctx, const QString &msg)
{
    if (type == QtWarningMsg || type == QtCriticalMsg)
        g_warnings << msg;
    if (g_previous)
        g_previous(type, ctx, msg);
}

class UiTest : public QObject
{
    Q_OBJECT
    QTemporaryDir m_dir;
    FakeServer m_good;   // has the audio files
    FakeServer m_bad;    // same catalogue, but every stream is a 404
    std::unique_ptr<App> m_app;
    std::unique_ptr<QQmlApplicationEngine> m_qml;
    QQuickWindow *m_win = nullptr;
    QString m_tone;

    Source source(const QString &id, const FakeServer &server)
    {
        const Credentials c = Credentials::create(server.url(), QStringLiteral("demo"), QStringLiteral("demo"));
        Source s;
        s.id = id;
        s.name = id == QLatin1String("s1") ? QStringLiteral("Flaky") : QStringLiteral("Solid");
        s.baseUrl = c.baseUrl;
        s.username = c.username;
        s.token = c.token;
        s.salt = c.salt;
        return s;
    }
    QVariant js(const QString &code)
    {
        QQmlExpression e(qmlContext(m_win), m_win, code);
        const QVariant v = e.evaluate();
        if (e.hasError())
            qWarning() << "js error:" << e.error().toString();
        return v;
    }
    // By object name through the visual tree (delegates of a Repeater are no QObject children).
    static QQuickItem *findItem(QQuickItem *root, const QString &name)
    {
        if (root->objectName() == name)
            return root;
        const auto children = root->childItems();
        for (QQuickItem *c : children)
            if (QQuickItem *hit = findItem(c, name))
                return hit;
        return nullptr;
    }
    void shot(const QString &name)
    {
        QTest::qWait(250);   // transitions, asynchronous covers
        QDir().mkpath(QStringLiteral(SCREENS));
        QVERIFY(m_win->grabWindow().save(QStringLiteral(SCREENS "/%1.png").arg(name)));
    }
    // Plays the role of the sound card: pulls audio in real time until the condition holds.
    template <typename Cond> bool listenUntil(Cond done, int timeoutMs = 15000)
    {
        std::vector<float> buf(960);
        QElapsedTimer t;
        t.start();
        qint64 frames = 0;
        while (!done()) {
            if (t.elapsed() > timeoutMs) {
                qWarning() << "listenUntil timed out: audible" << m_app->engine()->audibleToken() << "engine pos"
                           << m_app->engine()->positionMs() << "buffering" << m_app->engine()->buffering() << "player index"
                           << m_app->player()->index() << "pos" << m_app->player()->position() << "playing"
                           << m_app->player()->playing() << "error" << m_app->player()->error() << "good" << m_good.calls
                           << "bad" << m_bad.calls;
                return false;
            }
            if (frames * 1000 / 48000 <= t.elapsed())
                frames += 480, m_app->engine()->render(buf.data(), 480);
            else
                QTest::qWait(2);
            QCoreApplication::processEvents();
        }
        return true;
    }
    void startApp()
    {
        m_app = std::make_unique<App>(App::Paths::under(m_dir.path()), nullptr);
        QVERIFY2(m_app->ok(), qPrintable(m_app->startupError()));
    }
    void startUi()
    {
        m_qml = std::make_unique<QQmlApplicationEngine>();
        m_app->expose(m_qml.get());
        m_qml->load(QUrl(QStringLiteral("qrc:/qml/Main.qml")));
        QVERIFY(!m_qml->rootObjects().isEmpty());
        m_win = qobject_cast<QQuickWindow *>(m_qml->rootObjects().constFirst());
        QVERIFY(m_win);
        QVERIFY(QTest::qWaitForWindowExposed(m_win));
        m_win->requestActivate();
        QTest::qWait(100);
    }
    void stopAll()
    {
        QTest::qWait(300);   // let background pings to the in-process server finish
        m_qml.reset();
        m_win = nullptr;
        m_app.reset();
    }

private Q_SLOTS:
    void initTestCase()
    {
        m_tone = m_dir.filePath(QStringLiteral("tone.flac"));
        if (QProcess::execute(QStringLiteral("ffmpeg"),
                              {QStringLiteral("-v"), QStringLiteral("error"), QStringLiteral("-f"), QStringLiteral("lavfi"),
                               QStringLiteral("-i"), QStringLiteral("sine=frequency=440:duration=1"), QStringLiteral("-y"), m_tone}) != 0)
            QSKIP("the ffmpeg command-line tool is needed to generate a test tone");
        for (int n = 0; n < m_good.songCount(); ++n)
            m_good.files.insert(QStringLiteral("so%1").arg(n), m_tone);
        QQuickStyle::setStyle(QStringLiteral("Basic"));
        g_previous = qInstallMessageHandler(collect);
        static QTranslator en;
        if (en.load(QStringLiteral(":/i18n/slurpdrome_en.qm")))
            QCoreApplication::installTranslator(&en);
        qputenv("SLURPDROME_UI", "phone");   // whatever machine the tests run on
        startApp();
        m_app->settings()->setAutoplay(false);   // the first tests look at plain queues; radio has its own test
    }

    void firstRunShowsTheWelcome()
    {
        startUi();
        QCOMPARE(js(QStringLiteral("stack.currentItem.empty")).toBool(), true);
        shot(QStringLiteral("01-welcome"));
        // Enter on the focused "Add a server" button opens the login form
        QTest::keyClick(m_win, Qt::Key_Return);
        QTRY_COMPARE(js(QStringLiteral("stack.depth")).toInt(), 2);
        shot(QStringLiteral("02-add-server"));
    }

    void wrongPasswordIsShownAndRightOneSyncs()
    {
        QSignalSpy rejected(m_app.get(), &App::serverRejected);
        m_app->addServer(m_bad.url(), QStringLiteral("demo"), QStringLiteral("wrong"));
        QVERIFY(rejected.wait(10000));
        QVERIFY(rejected.at(0).at(0).toString().contains(QStringLiteral("Wrong username")));
        QCOMPARE(m_app->sources()->count(), 0);

        QSignalSpy synced(m_app->sync(), &SyncManager::libraryChanged);
        m_app->addServer(m_bad.url(), QStringLiteral("demo"), QStringLiteral("demo"), QStringLiteral("Flaky"));
        QVERIFY(synced.wait(20000));
        QCOMPARE(m_app->sources()->count(), 1);
        QCOMPARE(m_app->library()->songCount(), 60);
        // the login form closed itself; home now has content
        QTRY_COMPARE(js(QStringLiteral("stack.depth")).toInt(), 1);
        QCOMPARE(js(QStringLiteral("stack.currentItem.empty")).toBool(), false);

        // a second server with the same catalogue: merged, not doubled
        m_app->sources()->upsert(source(QStringLiteral("s2"), m_good));
        m_app->sync()->sync();
        QVERIFY(synced.wait(20000));
        QCOMPARE(m_app->library()->songCount(), 60);
        QCOMPARE(m_app->library()->albumCount(), 12);
        shot(QStringLiteral("03-home"));
    }

    void libraryTabsAndFilter()
    {
        js(QStringLiteral("go(1)"));
        QTRY_COMPARE(js(QStringLiteral("stack.currentItem.tab")).toInt(), 0);
        shot(QStringLiteral("04-library-albums"));
        js(QStringLiteral("stack.currentItem.tab = 1"));
        shot(QStringLiteral("05-library-artists"));
        js(QStringLiteral("stack.currentItem.tab = 2"));
        shot(QStringLiteral("06-library-tracks"));
        js(QStringLiteral("stack.currentItem.tab = 4"));
        shot(QStringLiteral("07-library-playlists"));
    }

    void albumPlaysFromTheKeyboardAndJoinsTracks()
    {
        js(QStringLiteral("openAlbum('s1~al0_0')"));
        QTRY_COMPARE(js(QStringLiteral("stack.depth")).toInt(), 2);
        QTest::qWait(200);
        Player *p = m_app->player();
        QTest::keyClick(m_win, Qt::Key_Down);     // second track
        QTest::keyClick(m_win, Qt::Key_Return);
        QTRY_VERIFY(p->playing());
        QCOMPARE(p->count(), 5);
        QCOMPARE(p->index(), 1);
        QCOMPARE(p->current().value(QStringLiteral("title")).toString(), QStringLiteral("Song 1"));
        // s1 (first in the order) answers 404 for every stream: the copy on s2 is used instead
        QVERIFY(listenUntil([&] { return p->position() > 300; }));
        QVERIFY(m_good.calls.contains(QStringLiteral("stream so1")));
        QVERIFY2(p->error().isEmpty(), qPrintable(p->error()));
        // the file is on the device by now: the seek bar knows it, and gets the loudness profile
        QTRY_COMPARE_WITH_TIMEOUT(p->loaded(), 1.0, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(p->waveform().size(), 160, 3000);
        shot(QStringLiteral("08-album-playing"));
        // the one-second tone ends: the next track follows without a gap
        QVERIFY(listenUntil([&] { return p->index() == 2; }));
        QVERIFY(p->playing());
        QVERIFY(p->position() < 600);
        QCOMPARE(p->duration(), 1000);
        QTRY_VERIFY(m_good.calls.contains(QStringLiteral("scrobble so2 submission=false")));   // "now playing"
    }

    void hotkeys()
    {
        Player *p = m_app->player();
        QTest::keyClick(m_win, Qt::Key_Space);
        QTRY_VERIFY(!p->playing());
        QTest::keyClick(m_win, Qt::Key_K);
        QTRY_VERIFY(p->playing());
        QTest::keyClick(m_win, Qt::Key_N);
        QTRY_COMPARE(p->index(), 3);
        QTest::keyClick(m_win, Qt::Key_BracketLeft);
        QTRY_COMPARE(p->index(), 2);
        QTest::keyClick(m_win, Qt::Key_R);
        QTRY_COMPARE(p->repeat(), int(Player::RepeatAll));
        QTest::keyClick(m_win, Qt::Key_R);
        QTest::keyClick(m_win, Qt::Key_R);
        QTRY_COMPARE(p->repeat(), int(Player::RepeatOff));
        // F stars the current track here and on the servers that have it
        m_good.calls.clear();
        m_bad.calls.clear();
        QTest::keyClick(m_win, Qt::Key_F);
        QTRY_VERIFY(p->current().value(QStringLiteral("starred")).toBool());
        QTRY_VERIFY(m_good.calls.contains(QStringLiteral("star so2")));
        QTRY_VERIFY(m_bad.calls.contains(QStringLiteral("star so2")));
        QTest::keyClick(m_win, Qt::Key_F);
        QTRY_VERIFY(!p->current().value(QStringLiteral("starred")).toBool());

        QTest::keyClick(m_win, Qt::Key_V);
        QTRY_VERIFY(js(QStringLiteral("playerSheet.shown")).toBool());
        shot(QStringLiteral("09-player"));
        QTest::keyClick(m_win, Qt::Key_Q);
        QTRY_VERIFY(js(QStringLiteral("playerSheet.queueShown")).toBool());
        shot(QStringLiteral("10-queue"));
        QTest::keyClick(m_win, Qt::Key_Escape);
        QTRY_VERIFY(!js(QStringLiteral("playerSheet.shown")).toBool());
        QTest::keyClick(m_win, Qt::Key_Question);
        QTRY_VERIFY(js(QStringLiteral("helpSheet.shown")).toBool());
        shot(QStringLiteral("11-help"));
        QTest::keyClick(m_win, Qt::Key_Escape);
        QTRY_VERIFY(!js(QStringLiteral("helpSheet.shown")).toBool());
    }

    // What was found by hand on the phone: a finger's tap must open the thing (not its menu), a
    // long press opens the menu, and nothing under the open player may react to a press on it.
    void touchGoesWhereItIsAimed()
    {
        static QPointingDevice *finger = QTest::createTouchDevice();
        Player *p = m_app->player();
        js(QStringLiteral("playerSheet.close()"));
        js(QStringLiteral("go(1)"));
        QTRY_COMPARE(js(QStringLiteral("stack.depth")).toInt(), 1);
        QTest::qWait(400);
        const QPoint card(90, 300);   // the first album in the grid
        QTest::touchEvent(m_win, finger).press(1, card, m_win);
        QTest::qWait(60);
        QTest::touchEvent(m_win, finger).release(1, card, m_win);
        QTRY_COMPARE(js(QStringLiteral("stack.depth")).toInt(), 2);
        QVERIFY(!js(QStringLiteral("actionSheet.shown")).toBool());
        js(QStringLiteral("back()"));
        QTRY_COMPARE(js(QStringLiteral("stack.depth")).toInt(), 1);
        QTest::qWait(400);
        QTest::touchEvent(m_win, finger).press(1, card, m_win);
        QTest::qWait(1100);
        QTest::touchEvent(m_win, finger).release(1, card, m_win);
        QTRY_VERIFY(js(QStringLiteral("actionSheet.shown")).toBool());
        QCOMPARE(js(QStringLiteral("stack.depth")).toInt(), 1);
        shot(QStringLiteral("19-actions"));
        // a tap outside the sheet closes it and does nothing else
        QTest::touchEvent(m_win, finger).press(1, QPoint(360, 40), m_win);
        QTest::touchEvent(m_win, finger).release(1, QPoint(360, 40), m_win);
        QTRY_VERIFY(!js(QStringLiteral("actionSheet.shown")).toBool());
        QCOMPARE(js(QStringLiteral("stack.depth")).toInt(), 1);

        // the open player: every press stays in it
        js(QStringLiteral("playerSheet.open(false)"));
        QTRY_COMPARE(js(QStringLiteral("playerSheet.progress")).toDouble(), 1.0);
        const bool wasPlaying = p->playing();
        const int index = p->index(), count = p->count();
        const QPoint play = m_win->contentItem()->mapFromItem(
            m_win->findChild<QQuickItem *>(QStringLiteral("playButton")), QPointF(36, 36)).toPoint();
        QTRY_COMPARE(js(QStringLiteral("playerSheet.queue")).toDouble(), 0.0);   // the queue panel is down
        QTest::touchEvent(m_win, finger).press(1, play, m_win);
        QTest::qWait(40);
        QTest::touchEvent(m_win, finger).release(1, play, m_win);
        QTRY_COMPARE(p->playing(), !wasPlaying);
        // the artwork, the empty margins, the gap under the header — not the "artist · album" line,
        // which is a link to the album on purpose
        for (const QPoint &spot : {QPoint(360, 250), QPoint(690, 300), QPoint(30, 300), QPoint(40, 600), QPoint(680, 600)}) {
            QTest::touchEvent(m_win, finger).press(1, spot, m_win);
            QTest::qWait(40);
            QTest::touchEvent(m_win, finger).release(1, spot, m_win);
            QTest::qWait(120);
        }
        QCOMPARE(js(QStringLiteral("stack.depth")).toInt(), 1);
        QCOMPARE(js(QStringLiteral("tab")).toInt(), 1);
        QVERIFY(!js(QStringLiteral("actionSheet.shown")).toBool());
        QCOMPARE(p->index(), index);
        QCOMPARE(p->count(), count);
        if (p->playing() != wasPlaying)
            p->toggle();

        // dragging the artwork sideways turns the page to the next track, and back
        p->pause();   // the one-second test tones must not change the track by themselves meanwhile
        QVERIFY(p->index() + 1 < p->count());
        const int from = p->index();
        QTest::touchEvent(m_win, finger).press(1, QPoint(520, 250), m_win);
        for (int x = 520; x > 180; x -= 40) {
            QTest::touchEvent(m_win, finger).move(1, QPoint(x, 250), m_win);
            QTest::qWait(16);
        }
        QTest::touchEvent(m_win, finger).release(1, QPoint(180, 250), m_win);
        QTRY_COMPARE(p->index(), from + 1);
        QTRY_COMPARE(js(QStringLiteral("playerSheet.shown")).toBool(), true);
        QTest::qWait(400);
        QTest::touchEvent(m_win, finger).press(1, QPoint(200, 250), m_win);
        for (int x = 200; x < 540; x += 40) {
            QTest::touchEvent(m_win, finger).move(1, QPoint(x, 250), m_win);
            QTest::qWait(16);
        }
        QTest::touchEvent(m_win, finger).release(1, QPoint(540, 250), m_win);
        QTRY_COMPARE(p->index(), from);
        QTest::qWait(400);

        // pulling the bar up with a finger opens the player; a flick down closes it
        js(QStringLiteral("playerSheet.close()"));
        QTRY_COMPARE(js(QStringLiteral("playerSheet.progress")).toDouble(), 0.0);
        const int barY = m_win->height() - 58 - 32;
        QTest::touchEvent(m_win, finger).press(1, QPoint(200, barY), m_win);
        for (int y = barY; y > 150; y -= 40) {
            QTest::touchEvent(m_win, finger).move(1, QPoint(200, y), m_win);
            QTest::qWait(16);
        }
        QVERIFY(js(QStringLiteral("playerSheet.progress")).toDouble() > 0.5);   // it follows the finger
        QTest::touchEvent(m_win, finger).release(1, QPoint(200, 150), m_win);
        QTRY_COMPARE(js(QStringLiteral("playerSheet.progress")).toDouble(), 1.0);
        QVERIFY(js(QStringLiteral("playerSheet.shown")).toBool());
        QTest::touchEvent(m_win, finger).press(1, QPoint(200, 30), m_win);
        for (int y = 30; y < 500; y += 60) {
            QTest::touchEvent(m_win, finger).move(1, QPoint(200, y), m_win);
            QTest::qWait(16);
        }
        QTest::touchEvent(m_win, finger).release(1, QPoint(200, 500), m_win);
        QTRY_COMPARE(js(QStringLiteral("playerSheet.progress")).toDouble(), 0.0);
        QVERIFY(!js(QStringLiteral("playerSheet.shown")).toBool());
        if (wasPlaying && !p->playing())
            p->play();   // as the next test expects to find it
    }

    void queueEditing()
    {
        Player *p = m_app->player();
        const QString playing = p->current().value(QStringLiteral("id")).toString();
        QCOMPARE(p->index(), 2);
        p->move(2, 0);
        QCOMPARE(p->index(), 0);
        QCOMPARE(p->current().value(QStringLiteral("id")).toString(), playing);
        p->removeAt(1);
        QCOMPARE(p->count(), 4);
        QCOMPARE(p->index(), 0);
        p->enqueue({QStringLiteral("s1~so30")});
        p->playNext({QStringLiteral("s1~so40")});
        QCOMPARE(p->count(), 6);
        QCOMPARE(p->data(p->QAbstractListModel::index(1), Player::TitleRole).toString(), QStringLiteral("Song 40"));
        QCOMPARE(p->data(p->QAbstractListModel::index(5), Player::TitleRole).toString(), QStringLiteral("Song 30"));
        // what was lined up to follow changed: the inserted track is what comes next
        QVERIFY(listenUntil([&] { return p->index() == 1; }));
        QCOMPARE(p->current().value(QStringLiteral("title")).toString(), QStringLiteral("Song 40"));

        p->setShuffle(true);
        QCOMPARE(p->index(), 1);
        QCOMPARE(p->current().value(QStringLiteral("title")).toString(), QStringLiteral("Song 40"));
        p->setShuffle(false);
        QCOMPARE(p->data(p->QAbstractListModel::index(5), Player::TitleRole).toString(), QStringLiteral("Song 30"));
        QCOMPARE(p->current().value(QStringLiteral("title")).toString(), QStringLiteral("Song 40"));

        // the last track ends: playback stops, the queue stays
        p->jumpTo(5);
        QVERIFY(listenUntil([&] { return !p->playing(); }));
        QCOMPARE(p->index(), 5);
        QCOMPARE(p->count(), 6);
        // with "repeat all" it would have wrapped around
        p->setRepeat(Player::RepeatAll);
        p->play();
        QVERIFY(listenUntil([&] { return p->index() == 0 && p->playing(); }));
        p->setRepeat(Player::RepeatOff);
        p->pause();
    }

    void searchByTyping()
    {
        QTest::keyClick(m_win, Qt::Key_Slash);
        QTRY_COMPARE(js(QStringLiteral("tab")).toInt(), 2);
        QTest::qWait(150);
        for (const QChar c : QStringLiteral("ALBUM 1.2"))
            QTest::keyClick(m_win, c.toLatin1());
        QTRY_COMPARE(js(QStringLiteral("stack.currentItem.query")).toString().toLower(), QStringLiteral("album 1.2"));
        QTest::qWait(200);
        shot(QStringLiteral("12-search"));
        // typing letters into the field must not have triggered the player shortcuts
        QVERIFY(!m_app->player()->playing());
        QCOMPARE(m_app->player()->repeat(), int(Player::RepeatOff));
    }

    void settingsPage()
    {
        js(QStringLiteral("go(3)"));
        shot(QStringLiteral("13-settings"));
        // a setting opens as a drop-down list: Enter opens, arrows move, Enter picks
        auto *theme = m_win->findChild<QQuickItem *>(QStringLiteral("themeChoice"));
        QVERIFY(theme);
        theme->forceActiveFocus();
        QTest::qWait(100);
        QCOMPARE(m_app->settings()->theme(), 0);
        QTest::keyClick(m_win, Qt::Key_Return);
        QTest::qWait(200);
        shot(QStringLiteral("17-dropdown"));
        QCOMPARE(m_app->settings()->theme(), 0);          // opening changes nothing
        QTest::keyClick(m_win, Qt::Key_R);                // a player hotkey must not fire meanwhile
        QCOMPARE(m_app->player()->repeat(), int(Player::RepeatOff));
        QTest::keyClick(m_win, Qt::Key_Down);
        QTest::keyClick(m_win, Qt::Key_Down);
        QTest::keyClick(m_win, Qt::Key_Return);
        QTRY_COMPARE(m_app->settings()->theme(), 2);
        QTRY_VERIFY(theme->hasActiveFocus());             // the keyboard is back on the row
        QTRY_COMPARE(js(QStringLiteral("openLists")).toInt(), 0);
        QTest::keyClick(m_win, Qt::Key_Return);           // open again, Esc: stays on the page, value kept
        QTRY_COMPARE(js(QStringLiteral("openLists")).toInt(), 1);
        QTest::qWait(150);
        QTest::keyClick(m_win, Qt::Key_Escape);
        QTRY_COMPARE(js(QStringLiteral("openLists")).toInt(), 0);
        QCOMPARE(js(QStringLiteral("tab")).toInt(), 3);
        QCOMPARE(m_app->settings()->theme(), 2);
        QTest::keyClick(m_win, Qt::Key_Left);             // Left / Right still step without opening
        QTest::keyClick(m_win, Qt::Key_Left);
        QTRY_COMPARE(m_app->settings()->theme(), 0);
        QTranslator ru;
        if (ru.load(QStringLiteral(":/i18n/slurpdrome_ru.qm"))) {
            QCoreApplication::installTranslator(&ru);
            m_qml->retranslate();
            shot(QStringLiteral("15-settings-ru"));
            js(QStringLiteral("go(1)"));
            shot(QStringLiteral("16-library-ru"));
            QCoreApplication::removeTranslator(&ru);
            m_qml->retranslate();
        }
        js(QStringLiteral("openSmartEditor('')"));
        QTRY_COMPARE(js(QStringLiteral("stack.depth")).toInt(), 2);
        js(QStringLiteral("stack.currentItem.load(stack.currentItem.templates[0].spec)"));
        shot(QStringLiteral("18-smart-editor"));
        js(QStringLiteral("back()"));
        QTRY_COMPARE(js(QStringLiteral("stack.depth")).toInt(), 1);
        m_app->settings()->setTheme(1);
        js(QStringLiteral("go(0)"));
        QTRY_VERIFY_WITH_TIMEOUT(!m_app->mixes()->loading() && !m_app->mixes()->list().isEmpty(), 20000);
        shot(QStringLiteral("14-home-light"));
        m_app->settings()->setTheme(0);
    }

    void equaliserSpeedAndDevices()
    {
        Equalizer *eq = m_app->equalizer();
        Player *p = m_app->player();
        auto press = [&](const char *name) {
            auto *item = findItem(m_win->contentItem(), QLatin1String(name));
            QVERIFY2(item, name);
            item->forceActiveFocus();
            QTest::qWait(50);
            QTest::keyClick(m_win, Qt::Key_Return);
        };
        QVERIFY(!eq->enabled());
        QCOMPARE(eq->activeId(), QStringLiteral("flat"));
        js(QStringLiteral("openEqualizer()"));
        QTRY_COMPARE(js(QStringLiteral("stack.depth")).toInt(), 2);
        QTest::qWait(400);
        press("eqSwitch");
        QTRY_VERIFY(eq->enabled());
        press("eqProfile-rock");
        QTRY_COMPARE(eq->activeId(), QStringLiteral("rock"));
        shot(QStringLiteral("32-equaliser"));

        // moving a band of a built-in profile and saving makes a personal copy
        auto *band = findItem(m_win->contentItem(), QStringLiteral("eqBand0"));
        QVERIFY(band);
        band->forceActiveFocus();
        QTest::keyClick(m_win, Qt::Key_Left);
        QTest::keyClick(m_win, Qt::Key_Left);
        QTRY_VERIFY(js(QStringLiteral("stack.currentItem.dirty")).toBool());
        QCOMPARE(js(QStringLiteral("stack.currentItem.draft.bands[0].gainDb")).toDouble(), 3.0);
        QCOMPARE(eq->activeId(), QStringLiteral("rock"));        // nothing saved yet
        press("eqSave");
        QTRY_VERIFY(eq->activeId().startsWith(QLatin1String("custom:")));
        const QString mine = eq->activeId();
        QCOMPARE(eq->activeName(), QStringLiteral("Rock (mine)"));
        QCOMPARE(eq->activeProfile().bands.first().gainDb, 3.0);
        QCOMPARE(eq->profiles().size(), 9);
        QVERIFY(!js(QStringLiteral("stack.currentItem.dirty")).toBool());

        // headphones get a profile of their own; the speaker keeps another one
        eq->setDevice(QStringLiteral("bt:Cans"), QStringLiteral("Cans"), true);
        QTest::qWait(100);
        press("eqBind");
        QTRY_VERIFY(eq->deviceBound());
        shot(QStringLiteral("33-equaliser-device"));
        p->jumpTo(0);
        QVERIFY(listenUntil([&] { return p->playing() && p->position() > 100; }));
        eq->setDevice(QStringLiteral("sink:speaker"), QStringLiteral("Speaker"), false);
        QTRY_VERIFY(!p->playing());                               // the headphones went away
        QVERIFY(!eq->deviceBound());
        eq->select(QStringLiteral("flat"));
        QCOMPARE(eq->activeId(), QStringLiteral("flat"));
        eq->setDevice(QStringLiteral("bt:Cans"), QStringLiteral("Cans"), true);
        QCOMPARE(eq->activeId(), mine);
        eq->setDevice(QStringLiteral("sink:speaker"), QStringLiteral("Speaker"), false);
        QCOMPARE(eq->activeId(), QStringLiteral("flat"));

        // what was set up survives a restart of the equaliser
        {
            Equalizer again(m_app->engine(), m_dir.path() + QStringLiteral("/config/equalizer.json"), m_dir.path());
            QVERIFY(again.enabled());
            QCOMPARE(again.profiles().size(), 9);
            again.setDevice(QStringLiteral("bt:Cans"), QStringLiteral("Cans"), true);
            QCOMPARE(again.activeId(), mine);
        }
        eq->remove(mine);
        QCOMPARE(eq->profiles().size(), 8);
        eq->setEnabled(false);
        eq->endPreview();

        const auto index = Equalizer::parseIndex(QStringLiteral(
            "# Index\n- [Sennheiser HD 600](./oratory1990/over-ear/Sennheiser%20HD%20600) by oratory1990 on GRAS 45BC\n"
            "- [AKG K240](./Rtings/over-ear/AKG%20K240) by Rtings\nnot an entry\n"));
        QCOMPARE(index.size(), 2);
        QCOMPARE(index.at(0).name, QStringLiteral("Sennheiser HD 600"));
        QCOMPARE(index.at(0).path, QStringLiteral("oratory1990/over-ear/Sennheiser%20HD%20600"));
        QCOMPARE(index.at(1).source, QStringLiteral("Rtings"));
        js(QStringLiteral("back()"));
        QTRY_COMPARE(js(QStringLiteral("stack.depth")).toInt(), 1);

        // speed: chosen from the player's menu, kept between launches
        js(QStringLiteral("showSpeedOptions()"));
        shot(QStringLiteral("34-speed"));
        js(QStringLiteral("back()"));
        js(QStringLiteral("player.speed = 1.5"));
        QCOMPARE(m_app->engine()->speed(), 1.5);
        QCOMPARE(m_app->settings()->playbackSpeed(), 1.5);
        p->jumpTo(0);
        QVERIFY(listenUntil([&] { return p->playing() && p->position() > 300; }));
        js(QStringLiteral("playerSheet.open()"));
        shot(QStringLiteral("35-player-speed"));
        js(QStringLiteral("playerSheet.close()"));
        js(QStringLiteral("player.speed = 1"));
        QCOMPARE(m_app->settings()->playbackSpeed(), 1.0);
        p->pause();
    }

    void audiobooksResumeAndBookmarks()
    {
        Player *p = m_app->player();
        Audiobooks *books = m_app->audiobooks();
        Settings *st = m_app->settings();
        const QStringList queueBefore = p->queueIds();
        const QString chapter = QStringLiteral("s1~so1"), album = QStringLiteral("s1~al0_0");
        QVERIFY(!books->isAudiobook(chapter));
        st->setAudiobookGenres(QStringLiteral("Audiobook,  jazz "));   // the even albums of the fake library
        QVERIFY(books->isAudiobook(chapter));
        QVERIFY(!books->isAudiobook(QStringLiteral("s1~so5")));
        QVERIFY(books->isBookAlbum(album));
        QVERIFY(books->resume(album).isEmpty());

        // a book has a speed of its own
        const QStringList chapters = m_app->library()->albumSongIds(album);
        QCOMPARE(chapters.size(), 5);
        p->playSongs(chapters, 1);
        QVERIFY(listenUntil([&] { return p->playing() && p->position() > 150; }));
        QVERIFY(p->audiobook());
        js(QStringLiteral("player.speed = 1.25"));
        QCOMPARE(st->audiobookSpeed(), 1.25);
        QCOMPARE(st->playbackSpeed(), 1.0);
        QCOMPARE(m_app->engine()->speed(), 1.25);

        // pausing remembers the place, here and on the server
        m_bad.calls.clear();
        m_good.calls.clear();
        QVERIFY(listenUntil([&] { return p->position() > 400; }));
        p->pause();
        const qint64 stoppedAt = p->position();
        QVariantMap r = books->resume(album);
        QCOMPARE(r.value(QStringLiteral("songId")).toString(), chapter);
        QCOMPARE(r.value(QStringLiteral("chapter")).toInt(), 2);
        QCOMPARE(r.value(QStringLiteral("chapters")).toInt(), 5);
        QCOMPARE(r.value(QStringLiteral("positionMs")).toLongLong(), stoppedAt);
        QTRY_VERIFY((m_bad.calls + m_good.calls).join(QLatin1Char(' ')).contains(QStringLiteral("createBookmark id=so1")));
        QCOMPARE(books->inProgress().size(), 1);

        // music in between plays at its own speed; then the book goes on from the album's page
        p->playSongs({QStringLiteral("s1~so5")}, 0);
        QVERIFY(listenUntil([&] { return p->playing() && p->position() > 200; }));
        QVERIFY(!p->audiobook());
        QCOMPARE(m_app->engine()->speed(), 1.0);
        p->pause();
        js(QStringLiteral("go(0)"));
        shot(QStringLiteral("36-home-books"));
        js(QStringLiteral("openAlbum('%1')").arg(album));
        QTRY_COMPARE(js(QStringLiteral("stack.depth")).toInt(), 2);
        QTest::qWait(300);
        QQuickItem *go = findItem(m_win->contentItem(), QStringLiteral("continueBook"));
        QVERIFY(go && go->isVisible());
        shot(QStringLiteral("37-book-album"));
        go->forceActiveFocus();
        QTest::keyClick(m_win, Qt::Key_Return);
        QTRY_COMPARE(p->current().value(QStringLiteral("id")).toString(), chapter);
        QCOMPARE(p->index(), 1);
        QCOMPARE(p->count(), 5);
        QVERIFY(listenUntil([&] { return p->playing() && p->position() >= stoppedAt; }));
        QVERIFY2(p->position() < stoppedAt + 400, qPrintable(QString::number(p->position())));
        QCOMPARE(m_app->engine()->speed(), 1.25);
        p->pause();

        // bookmarks inside a chapter
        books->addBookmark(chapter, 1234, QStringLiteral("the twist"));
        js(QStringLiteral("showBookmarks()"));
        shot(QStringLiteral("38-bookmarks"));
        js(QStringLiteral("back()"));
        const QVariantList marks = books->bookmarks(chapter);
        QCOMPARE(marks.size(), 1);
        QCOMPARE(marks.first().toMap().value(QStringLiteral("note")).toString(), QStringLiteral("the twist"));
        books->deleteBookmark(marks.first().toMap().value(QStringLiteral("id")).toLongLong());
        QVERIFY(books->bookmarks(chapter).isEmpty());

        // another device got further in another book: the server's bookmark is taken over,
        // while one on ordinary music is not
        m_good.bookmarks = QJsonArray{
            QJsonObject{{QStringLiteral("position"), 77000}, {QStringLiteral("changed"), QStringLiteral("2031-01-01T10:00:00Z")},
                        {QStringLiteral("entry"), QJsonObject{{QStringLiteral("id"), QStringLiteral("so12")}, {QStringLiteral("albumId"), QStringLiteral("al0_2")}}}},
            QJsonObject{{QStringLiteral("position"), 5000}, {QStringLiteral("changed"), QStringLiteral("2031-01-01T10:00:00Z")},
                        {QStringLiteral("entry"), QJsonObject{{QStringLiteral("id"), QStringLiteral("so6")}, {QStringLiteral("albumId"), QStringLiteral("al0_1")}}}}};
        books->pullServerBookmarks();
        QTRY_COMPARE(books->inProgress().size(), 2);
        r = books->resume(QStringLiteral("s1~al0_2"));
        QCOMPARE(r.value(QStringLiteral("positionMs")).toLongLong(), 77000);
        QCOMPARE(r.value(QStringLiteral("chapter")).toInt(), 3);
        QVERIFY(books->resume(QStringLiteral("s1~al0_1")).isEmpty());
        m_good.bookmarks = {};

        // the last chapter running out finishes the book
        p->playSongs(chapters, 4);
        QVERIFY(listenUntil([&] { return !p->playing() && p->position() == 0; }, 20000));
        QVERIFY(books->resume(album).value(QStringLiteral("finished")).toBool());
        QCOMPARE(books->inProgress().size(), 1);

        js(QStringLiteral("back()"));
        QTRY_COMPARE(js(QStringLiteral("stack.depth")).toInt(), 1);
        books->forget(album);
        books->forget(QStringLiteral("s1~al0_2"));
        st->setAudiobookGenres(QStringLiteral("audiobook"));
        st->setAudiobookSpeed(1.0);
        st->setAutoplay(false);
        p->playSongs(queueBefore, 0);
        p->pause();
    }

    void playlistsOnTheDevice()
    {
        Library *lib = m_app->library();
        auto count = [](const QString &sql) {
            QSqlDatabase db = Database::get();
            QSqlQuery q = Database::exec(db, sql);
            return q.next() ? q.value(0).toInt() : -1;
        };
        // tracks of both servers side by side
        const QString id = lib->createLocalPlaylist(QStringLiteral(" Mine "), {QStringLiteral("s1~so3"), QStringLiteral("s2~so40"),
                                                                             QStringLiteral("s1~so7"), QStringLiteral("nowhere~x")});
        QCOMPARE(lib->localPlaylist(id).value(QStringLiteral("name")).toString(), QStringLiteral("Mine"));
        QCOMPARE(lib->localPlaylistSongIds(id), (QStringList{QStringLiteral("s1~so3"), QStringLiteral("s2~so40"), QStringLiteral("s1~so7")}));
        lib->addToLocalPlaylist(id, {QStringLiteral("s1~so9")});
        lib->moveInLocalPlaylist(id, 0, 2);
        QCOMPARE(lib->localPlaylistSongIds(id), (QStringList{QStringLiteral("s2~so40"), QStringLiteral("s1~so7"), QStringLiteral("s1~so3"),
                                                              QStringLiteral("s1~so9")}));
        lib->removeFromLocalPlaylist(id, 1);
        QCOMPARE(lib->localPlaylist(id).value(QStringLiteral("count")).toInt(), 3);
        QCOMPARE(lib->localPlaylist(id).value(QStringLiteral("duration")).toInt(), 540);

        // a track that left its server is replaced by a copy of the same recording
        {
            QSqlDatabase db = Database::get();
            Database::exec(db, QStringLiteral("UPDATE local_playlist_entries SET songId = 'gone~so40' WHERE playlistId = ? AND songId = 's2~so40'"),
                           {id.toLongLong()});
        }
        QCOMPARE(lib->localPlaylistSongIds(id).first(), QStringLiteral("s1~so40"));
        lib->removeFromLocalPlaylist(id, 2);   // rows are those shown, whatever is stored
        QCOMPARE(lib->localPlaylistSongIds(id), (QStringList{QStringLiteral("s1~so40"), QStringLiteral("s1~so3")}));

        // in the list of playlists: after the smart ones, before the servers'
        {
            LibraryModel lists;
            lists.setKind(QStringLiteral("playlists"));
            lists.componentComplete();
            QStringList types;
            for (int i = 0; i < lists.count(); ++i)
                types << lists.get(i).value(QStringLiteral("type")).toString();
            QVERIFY2(types.contains(QStringLiteral("local")), qPrintable(types.join(QLatin1Char(' '))));
            QVERIFY(types.indexOf(QStringLiteral("local")) < types.indexOf(QStringLiteral("playlist")));
            QCOMPARE(lists.get(int(types.indexOf(QStringLiteral("local")))).value(QStringLiteral("count")).toInt(), 2);
        }

        // a server's playlist copied here, and this one sent to a server
        const QString copy = lib->importServerPlaylist(QStringLiteral("s2~pl1"));
        QVERIFY(!copy.isEmpty());
        QCOMPARE(lib->localPlaylistSongIds(copy).size(), 3);
        QCOMPARE(lib->localPlaylists().size(), 2);
        QSignalSpy exported(lib, &Library::playlistExported);
        m_good.calls.clear();
        lib->exportLocalPlaylist(id, QStringLiteral("s2"));
        QVERIFY(exported.wait(10000));
        QVERIFY2(exported.first().at(0).toBool(), qPrintable(exported.first().at(1).toString()));
        QCOMPARE(exported.first().at(2).toInt(), 2);
        QCOMPARE(exported.first().at(3).toInt(), 0);
        QVERIFY2(m_good.calls.join(QLatin1Char(' ')).contains(QStringLiteral("createPlaylist")), qPrintable(m_good.calls.join(QLatin1Char(' '))));

        {   // (the copy on the server is not needed by the tests that follow)
            QString sent;
            {
                QSqlDatabase db = Database::get();
                QSqlQuery q = Database::exec(db, QStringLiteral("SELECT id FROM playlists WHERE sourceId = 's2' AND name = 'Mine'"));
                QVERIFY(q.next());
                sent = q.value(0).toString();
            }
            QCOMPARE(lib->playlistSongIds(sent).size(), 2);
            QSignalSpy done(lib, &Library::playlistDone);
            lib->deletePlaylist(sent);
            QVERIFY(done.wait(10000));
            QVERIFY(lib->playlist(sent).isEmpty());
        }

        // kept offline like any other playlist
        const int before = count(QStringLiteral("SELECT COUNT(*) FROM downloads"));
        m_app->downloads()->setPinned(QStringLiteral("localplaylist"), id, true);
        QTRY_COMPARE(count(QStringLiteral("SELECT COUNT(*) FROM downloads")), before + 2);
        m_app->downloads()->setPinned(QStringLiteral("localplaylist"), id, false);
        QTRY_COMPARE(count(QStringLiteral("SELECT COUNT(*) FROM downloads")), before);

        js(QStringLiteral("go(1)"));
        js(QStringLiteral("openLocalPlaylist('%1')").arg(id));
        QTRY_COMPARE(js(QStringLiteral("stack.depth")).toInt(), 2);
        shot(QStringLiteral("39-device-playlist"));
        js(QStringLiteral("showActions(stack.currentItem.asItem)"));
        shot(QStringLiteral("40-device-playlist-actions"));
        js(QStringLiteral("back()"));
        lib->renameLocalPlaylist(id, QStringLiteral("Mine too"));
        QCOMPARE(lib->localPlaylist(id).value(QStringLiteral("name")).toString(), QStringLiteral("Mine too"));
        lib->deleteLocalPlaylist(id);
        QTRY_COMPARE(js(QStringLiteral("stack.depth")).toInt(), 1);   // its page closes
        lib->deleteLocalPlaylist(copy);
        QVERIFY(lib->localPlaylists().isEmpty());
        js(QStringLiteral("go(0)"));
    }

    void playsOnADlnaRenderer()
    {
        // the wire format first
        QCOMPARE(Upnp::parseLocation(QStringLiteral("HTTP/1.1 200 OK\r\nST: x\r\nLoCaTion: http://10.0.0.5:49152/d.xml\r\n\r\n")),
                 QStringLiteral("http://10.0.0.5:49152/d.xml"));
        QVERIFY(Upnp::parseLocation(QStringLiteral("HTTP/1.1 200 OK\r\nST: x\r\n")).isEmpty());
        QCOMPARE(Upnp::parseTime(QStringLiteral("1:02:03.500")), 3723500);
        QCOMPARE(Upnp::parseTime(QStringLiteral("NOT_IMPLEMENTED")), 0);
        QCOMPARE(Upnp::formatTime(3723500), QStringLiteral("1:02:03"));
        QVERIFY(Upnp::didl(QStringLiteral("A & B"), QStringLiteral("X"), {}, {}, QStringLiteral("http://h/s?a=1&b=2"),
                           QStringLiteral("audio/flac"), 61000)
                    .contains(QStringLiteral("<dc:title>A &amp; B</dc:title>")));

        Player *p = m_app->player();
        Dlna *dlna = m_app->dlna();
        const QStringList queueBefore = p->queueIds();
        FakeRenderer box;
        dlna->addLocation(box.location());
        QTRY_COMPARE(dlna->devices().size(), 1);
        const QVariantMap found = dlna->devices().first().toMap();
        QCOMPARE(found.value(QStringLiteral("name")).toString(), QStringLiteral("Living Room"));   // the nested renderer, not the box around it
        QCOMPARE(found.value(QStringLiteral("model")).toString(), QStringLiteral("Acme Speaker 5"));
        const QString udn = found.value(QStringLiteral("udn")).toString();
        QCOMPARE(udn, QStringLiteral("uuid:fake-renderer"));

        // music playing here moves to the renderer and goes on from the same place
        p->playSongs(m_app->library()->albumSongIds(QStringLiteral("s1~al1_1")), 0);
        QVERIFY(listenUntil([&] { return p->playing() && p->position() > 200; }));
        js(QStringLiteral("showOutputs(false)"));
        shot(QStringLiteral("41-outputs"));
        js(QStringLiteral("back()"));
        dlna->select(udn);
        QVERIFY(p->remote());
        QCOMPARE(dlna->activeName(), QStringLiteral("Living Room"));
        QTRY_COMPARE(box.state, QStringLiteral("PLAYING"));
        QVERIFY2(box.uri.contains(QStringLiteral("/rest/stream")) && box.uri.contains(QStringLiteral("id=so25")), qPrintable(box.uri));
        QVERIFY(box.calls.join(QLatin1Char('|')).contains(QStringLiteral("SetAVTransportURI")));
        QTRY_VERIFY(p->playing() && p->position() > 300);
        QTRY_COMPARE(dlna->volume(), 40);
        dlna->setVolume(55);
        QTRY_COMPARE(box.volume, 55);

        // it is told what follows and goes on by itself; the player notices
        QTRY_VERIFY(box.nextUri.contains(QStringLiteral("id=so26")) || p->index() == 1);
        QTRY_COMPARE_WITH_TIMEOUT(p->index(), 1, 8000);
        QVERIFY(box.uri.contains(QStringLiteral("id=so26")));
        QTRY_VERIFY(box.nextUri.contains(QStringLiteral("id=so27")) || p->index() == 2);

        // pause, resume, seek
        p->pause();
        QTRY_COMPARE(box.state, QStringLiteral("PAUSED_PLAYBACK"));
        QVERIFY(!p->playing());
        const qint64 held = p->position();
        QTest::qWait(400);
        QCOMPARE(p->position(), held);
        p->play();
        QTRY_COMPARE(box.state, QStringLiteral("PLAYING"));
        p->seek(0);
        QTRY_VERIFY(box.calls.join(QLatin1Char('|')).contains(QStringLiteral("Seek 0:00:00")));

        // a renderer that ignores "next": the player hands the tracks over one by one, to the end
        box.supportsNext = false;
        p->jumpTo(3);
        QTRY_VERIFY(box.uri.contains(QStringLiteral("id=so28")));
        QTRY_COMPARE_WITH_TIMEOUT(p->index(), 4, 8000);
        QTRY_VERIFY(box.uri.contains(QStringLiteral("id=so29")));
        QTRY_VERIFY_WITH_TIMEOUT(!p->playing(), 8000);
        QCOMPARE(p->index(), 4);

        // and back to this device
        p->jumpTo(0);
        QTRY_COMPARE(box.state, QStringLiteral("PLAYING"));
        box.calls.clear();
        dlna->select(QString());
        QVERIFY(!p->remote());
        QTRY_VERIFY(box.calls.contains(QStringLiteral("Stop")));
        QVERIFY(listenUntil([&] { return p->playing() && p->position() > 150; }));
        p->playSongs(queueBefore, 0);
        p->pause();

        // a real search of the network this machine is on: whatever answers, it ends and keeps the list sane
        dlna->scan();
        QVERIFY(dlna->scanning());
        QTRY_VERIFY_WITH_TIMEOUT(!dlna->scanning(), 10000);
        qInfo("renderers on this network: %d", int(dlna->devices().size()));
    }

    void desktopFace()
    {
        // which face a machine gets
        QVERIFY(!Device::isDesktop(QStringLiteral("handset"), true));
        QVERIFY(!Device::isDesktop(QStringLiteral("tablet"), false));
        QVERIFY(Device::isDesktop(QStringLiteral("laptop"), true));      // a touch screen on a laptop changes nothing
        QVERIFY(Device::isDesktop(QStringLiteral("desktop"), false));
        QVERIFY(Device::isDesktop(QString(), false));                    // nothing known, nothing to touch
        QVERIFY(!Device::isDesktop(QString(), true));
        QVERIFY(!Device::isDesktop(QStringLiteral("embedded"), true));

        // the phone face answers the mouse too: a click on the bottom bar goes where it is aimed
        js(QStringLiteral("win.go(0)"));
        QVERIFY(!js(QStringLiteral("win.wide")).toBool());
        QTest::mouseClick(m_win, Qt::LeftButton, {}, QPoint(m_win->width() * 7 / 8, m_win->height() - 29));
        QTRY_COMPARE(js(QStringLiteral("win.tab")).toInt(), 3);
        QTest::mouseClick(m_win, Qt::LeftButton, {}, QPoint(m_win->width() * 3 / 8, m_win->height() - 29));
        QTRY_COMPARE(js(QStringLiteral("win.tab")).toInt(), 1);
        // … and reaches nothing under the bar: the grid of albums runs on beneath it
        js(QStringLiteral("win.go(1, 0)"));
        QTest::qWait(300);
        for (int x = 40; x < m_win->width(); x += 60) {
            QTest::mouseClick(m_win, Qt::LeftButton, {}, QPoint(x, m_win->height() - 50));
            QTest::qWait(60);
            QCOMPARE(js(QStringLiteral("stack.depth")).toInt(), 1);
            js(QStringLiteral("win.go(1, 0)"));
        }
        QTest::qWait(400);

        const QSize before = m_win->size();
        m_app->settings()->setLayout(2);
        m_win->resize(1180, 760);
        QTRY_VERIFY(js(QStringLiteral("win.wide")).toBool());
        QQuickItem *side = findItem(m_win->contentItem(), QStringLiteral("sideBar"));
        QVERIFY(side);
        QTRY_VERIFY(side->isVisible());
        QCOMPARE(js(QStringLiteral("win.navHeight")).toInt(), 0);
        // the side bar: the fourth place is Settings, the first is Home
        qInfo() << "frosted glass:" << js(QStringLiteral("win.effects")).toBool();
        QTRY_COMPARE(m_win->height(), 760);
        QTest::qWait(300);   // a real compositor resizes in steps
        QTest::mouseClick(m_win, Qt::LeftButton, {}, QPoint(100, 68 + 3 * 44 + 22));
        QTRY_COMPARE(js(QStringLiteral("win.tab")).toInt(), 3);
        shot(QStringLiteral("desktop-settings"));
        QTest::mouseClick(m_win, Qt::LeftButton, {}, QPoint(100, 68 + 22));
        QTRY_COMPARE(js(QStringLiteral("win.tab")).toInt(), 0);
        shot(QStringLiteral("desktop-home"));

        // the right button opens a menu where the pointer is, not a sheet at the bottom
        js(QStringLiteral("win.go(1, 0)"));
        QTest::qWait(300);
        shot(QStringLiteral("desktop-library"));
        const QPoint aim(520, 300);
        QCursor::setPos(m_win->mapToGlobal(aim));
        QTest::mouseClick(m_win, Qt::RightButton, {}, aim);
        QTRY_VERIFY(js(QStringLiteral("actionSheet.shown")).toBool());
        QVERIFY(js(QStringLiteral("actionSheet.popup")).toBool());
        QQuickItem *panel = findItem(m_win->contentItem(), QStringLiteral("actionPanel"));
        QVERIFY(panel);
        QTRY_VERIFY(qAbs(panel->x() - aim.x()) < 2);
        QVERIFY(panel->y() <= aim.y() + 1 && panel->y() + panel->height() <= m_win->height());
        QVERIFY(panel->width() <= 300);
        shot(QStringLiteral("desktop-menu"));
        // a click beside it, on an album, closes it and opens nothing
        const int depth = js(QStringLiteral("stack.depth")).toInt();
        QTest::mouseClick(m_win, Qt::LeftButton, {}, QPoint(900, 250));
        QTRY_VERIFY(!js(QStringLiteral("actionSheet.shown")).toBool());
        QCOMPARE(js(QStringLiteral("stack.depth")).toInt(), depth);

        // the bar at the bottom carries the volume
        Player *p = m_app->player();
        if (p->count() > 0) {
            QQuickItem *vol = findItem(m_win->contentItem(), QStringLiteral("miniVolume"));
            QVERIFY(vol && vol->isVisible());
            const QPointF mid = vol->mapToScene(QPointF(vol->width() / 2, vol->height() / 2));
            QTest::mouseClick(m_win, Qt::LeftButton, {}, mid.toPoint());
            QTRY_VERIFY(qAbs(p->volume() - 0.5) < 0.06);
            QTest::qWait(100);
            QCOMPARE(js(QStringLiteral("stack.depth")).toInt(), depth);   // and the albums under the bar stay shut
            // every button of the bar keeps the click to itself
            for (int x = 230; x < m_win->width(); x += 45) {
                QTest::mouseClick(m_win, Qt::LeftButton, {}, QPoint(x, m_win->height() - 32));
                QTest::qWait(60);
                js(QStringLiteral("playerSheet.close()"));
                QTest::qWait(60);
                QCOMPARE(js(QStringLiteral("stack.depth")).toInt(), depth);
            }
            if (!p->playing())
                p->toggle();
            QTest::qWait(400);
            // the open player covers the page: a click on the artwork opens nothing behind it
            js(QStringLiteral("playerSheet.open(false)"));
            QTest::qWait(600);
            for (const QPoint &at : {QPoint(300, 250), QPoint(590, 250), QPoint(900, 400), QPoint(60, 300)}) {
                QTest::mouseClick(m_win, Qt::LeftButton, {}, at);
                QTest::qWait(60);
                QCOMPARE(js(QStringLiteral("stack.depth")).toInt(), depth);
            }
            QVERIFY(js(QStringLiteral("playerSheet.shown")).toBool());
            // the queue stands at the right while the player is open: nothing to pull up
            QVERIFY(js(QStringLiteral("playerSheet.sideQueue")).toBool());
            QQuickItem *queue = findItem(m_win->contentItem(), QStringLiteral("queuePanel"));
            QVERIFY(queue);
            const QRectF where = queue->mapRectToScene(QRectF(0, 0, queue->width(), queue->height()));
            QVERIFY(qAbs(where.right() - m_win->width()) < 2);
            QVERIFY(where.width() >= 340 && where.height() >= m_win->height() - 2);
            // a click on its second row plays that track
            const int was = p->index();
            const int target = was == 1 ? 0 : 1;
            QTest::mouseClick(m_win, Qt::LeftButton, {}, QPoint(int(where.left() + 120), 60 + target * 54 + 27));
            QTRY_COMPARE(p->index(), target);
            QVERIFY(js(QStringLiteral("playerSheet.shown")).toBool());
            p->setVolume(1.0);
            js(QStringLiteral("playerSheet.open(false)"));
            QTest::qWait(500);
            shot(QStringLiteral("desktop-player"));
            js(QStringLiteral("playerSheet.close()"));
        }

        // a narrow window on a desktop folds back to the bottom bar
        m_win->resize(600, 700);
        QTRY_VERIFY(!js(QStringLiteral("win.wide")).toBool());
        QTRY_COMPARE(js(QStringLiteral("win.navHeight")).toInt(), 58);
        shot(QStringLiteral("desktop-narrow"));

        m_app->settings()->setLayout(0);
        m_win->resize(before);
        QTRY_COMPARE(m_win->size(), before);
        QVERIFY(!js(QStringLiteral("device.desktop")).toBool());
        js(QStringLiteral("win.go(0)"));
    }

    void queueSurvivesARestart()
    {
        Player *p = m_app->player();
        p->jumpTo(3);
        QVERIFY(listenUntil([&] { return p->position() > 400; }));
        p->pause();
        const QString id = p->current().value(QStringLiteral("id")).toString();
        const qint64 pos = p->position();
        stopAll();
        startApp();
        p = m_app->player();
        QCOMPARE(p->count(), 6);
        QCOMPARE(p->index(), 3);
        QCOMPARE(p->current().value(QStringLiteral("id")).toString(), id);
        QVERIFY(qAbs(p->position() - pos) < 300);
        QVERIFY(!p->playing());
        // "play" resumes where it stopped
        p->play();
        QVERIFY(listenUntil([&] { return p->position() > pos + 100; }));
        QVERIFY(p->position() < 1000);
        p->pause();
    }

    void playedTracksComeFromTheCache()
    {
        Player *p = m_app->player();
        // "Song 50" was never played: it is streamed once …
        m_good.calls.clear();
        p->playSongs({QStringLiteral("s1~so50")}, 0);
        QVERIFY(listenUntil([&] { return !p->playing() && p->position() == 0 && m_good.calls.contains(QStringLiteral("stream so50")); }));
        QVERIFY(m_app->cacheMegabytes() > 0);
        // … and the second time no server hears about it
        m_good.calls.clear();
        m_bad.calls.clear();
        p->playSongs({QStringLiteral("s1~so50")}, 0);
        QVERIFY(listenUntil([&] { return p->position() > 300; }));
        QVERIFY(listenUntil([&] { return !p->playing(); }));
        QVERIFY(!m_good.calls.contains(QStringLiteral("stream so50")));
        QVERIFY(!m_bad.calls.contains(QStringLiteral("stream so50")));

        // offline mode: what is on the device plays, anything else is refused without a request
        m_app->settings()->setOfflineMode(true);
        m_good.calls.clear();
        p->playSongs({QStringLiteral("s1~so51")}, 0);
        QVERIFY(!p->playing());
        QVERIFY(!p->error().isEmpty());
        p->playSongs({QStringLiteral("s1~so50")}, 0);
        QVERIFY(listenUntil([&] { return p->position() > 200; }));
        QVERIFY(m_good.calls.filter(QStringLiteral("stream")).isEmpty());
        p->pause();
        m_app->settings()->setOfflineMode(false);

        m_app->clearCache();
        QTRY_VERIFY(m_app->cacheMegabytes() < 0.2);   // only the track in the player may remain
    }

    void downloadsAndOfflineRules()
    {
        Downloads *d = m_app->downloads();
        Player *p = m_app->player();
        p->clear();
        const auto count = [](const QString &where) {
            QSqlDatabase db = Database::get();
            QSqlQuery q = Database::exec(db, QStringLiteral("SELECT COUNT(*) FROM downloads WHERE ") + where);
            return q.next() ? q.value(0).toInt() : -1;
        };
        // one track by hand; its first server answers 404, the second one has it
        m_good.calls.clear();
        d->download({QStringLiteral("s1~so55")});
        QTRY_COMPARE_WITH_TIMEOUT(d->state(QStringLiteral("s1~so55")), int(Downloads::Done), 15000);
        QVERIFY(m_good.calls.contains(QStringLiteral("download so55")));
        QTRY_COMPARE(d->finished(), 1);
        QVERIFY(d->usedBytes() > 1000);

        // a whole album kept offline
        d->setPinned(QStringLiteral("album"), QStringLiteral("s1~al2_0"), true);
        QVERIFY(d->isPinned(QStringLiteral("album"), QStringLiteral("s1~al2_0")));
        QTRY_COMPARE_WITH_TIMEOUT(count(QStringLiteral("state = 2")), 6, 30000);
        QTRY_COMPARE(d->pending(), 0);

        // a downloaded track plays from its file: no request at all
        m_good.calls.clear();
        m_bad.calls.clear();
        p->playSongs(m_app->library()->albumSongIds(QStringLiteral("s1~al2_0")), 0);
        QVERIFY(listenUntil([&] { return p->index() == 1 && p->position() > 200; }));
        p->pause();
        QVERIFY(m_good.calls.filter(QStringLiteral("stream")).isEmpty());
        QVERIFY(m_bad.calls.filter(QStringLiteral("stream")).isEmpty());

        // the rule goes: its tracks go, the one asked for by hand stays
        d->setPinned(QStringLiteral("album"), QStringLiteral("s1~al2_0"), false);
        QCOMPARE(count(QStringLiteral("1 = 1")), 1);
        QCOMPARE(d->state(QStringLiteral("s1~so55")), int(Downloads::Done));

        // favourites, when asked for
        m_app->library()->setStarred(QStringLiteral("s1~so56"), QStringLiteral("song"), true);
        QTest::qWait(300);
        QCOMPARE(d->state(QStringLiteral("s1~so56")), int(Downloads::None));   // off by default
        m_app->settings()->setAutoDownloadFavorites(true);
        QTRY_COMPARE_WITH_TIMEOUT(d->state(QStringLiteral("s1~so56")), int(Downloads::Done), 15000);
        m_app->library()->setStarred(QStringLiteral("s1~so57"), QStringLiteral("song"), true);
        QTRY_COMPARE_WITH_TIMEOUT(d->state(QStringLiteral("s1~so57")), int(Downloads::Done), 15000);
        m_app->library()->setStarred(QStringLiteral("s1~so57"), QStringLiteral("song"), false);
        QTRY_COMPARE(d->state(QStringLiteral("s1~so57")), int(Downloads::None));
        m_app->settings()->setAutoDownloadFavorites(false);
        QTRY_COMPARE(d->state(QStringLiteral("s1~so56")), int(Downloads::None));

        // a track no server can deliver ends up as failed, and stays in the list for a retry
        m_good.files.remove(QStringLiteral("so58"));
        d->download({QStringLiteral("s1~so58")});
        QTRY_COMPARE_WITH_TIMEOUT(d->state(QStringLiteral("s1~so58")), int(Downloads::Failed), 15000);
        QTRY_COMPARE(d->failed(), 1);
        m_good.files.insert(QStringLiteral("so58"), m_tone);
        d->retryFailed();
        QTRY_COMPARE_WITH_TIMEOUT(d->state(QStringLiteral("s1~so58")), int(Downloads::Done), 15000);

        d->deleteAll();
        QCOMPARE(count(QStringLiteral("1 = 1")), 0);
        QCOMPARE(d->usedBytes(), 0);
        QCOMPARE(QDir(m_dir.filePath(QStringLiteral("data/downloads"))).entryList(QDir::Files).size(), 0);
    }

    void listeningIsLoggedAndTheQueueGoesOn()
    {
        Player *p = m_app->player();
        const auto events = [](const QString &where) {
            QSqlDatabase db = Database::get();
            QSqlQuery q = Database::exec(db, QStringLiteral("SELECT COUNT(*) FROM play_events WHERE ") + where);
            return q.next() ? q.value(0).toInt() : -1;
        };
        {
            QSqlDatabase db = Database::get();
            Database::exec(db, QStringLiteral("DELETE FROM play_events"));
        }
        // an album played to its end with autoplay off: every track is logged as completed, then silence
        p->playSongs(m_app->library()->albumSongIds(QStringLiteral("s1~al1_1")), 3);
        QVERIFY(listenUntil([&] { return p->index() == 4; }));
        QCOMPARE(events(QStringLiteral("completed = 1 AND songId = 's1~so28'")), 1);
        QVERIFY(listenUntil([&] { return !p->playing(); }));
        QCOMPARE(p->count(), 5);
        QCOMPARE(events(QStringLiteral("completed = 1")), 2);
        // leaving a track early is a skip; a tap of under three seconds is nothing at all
        p->playSongs(m_app->library()->albumSongIds(QStringLiteral("s1~al1_1")), 0);
        QVERIFY(listenUntil([&] { return p->position() > 300; }));
        p->next();
        QCOMPARE(events(QStringLiteral("skipped = 1")), 0);

        // autoplay: with fewer than three tracks left the queue is continued with similar music
        m_app->settings()->setAutoplay(true);
        p->playSongs(m_app->library()->albumSongIds(QStringLiteral("s1~al1_1")), 3);
        QTRY_VERIFY_WITH_TIMEOUT(p->count() > 5, 15000);
        const QStringList queue = p->queueIds();
        QCOMPARE(QSet<QString>(queue.cbegin(), queue.cend()).size(), queue.size());   // nothing twice
        QVERIFY(listenUntil([&] { return p->index() == 5; }));                        // and it plays on, gaplessly
        QVERIFY(p->playing());
        p->pause();

        // the listener's own playlist stops at its end
        p->playSongs(m_app->library()->playlistSongIds(QStringLiteral("s1~pl1")), 1, false, QStringLiteral("playlist"));
        QTest::qWait(1500);
        QCOMPARE(p->count(), 3);
        // … unless radio is switched on by hand
        p->setRadio(true);
        QTRY_VERIFY_WITH_TIMEOUT(p->count() > 3, 15000);
        p->pause();
        m_app->settings()->setAutoplay(false);
    }

    void mixesFollowTheTaste()
    {
        QSqlDatabase db = Database::get();
        // the listener loves Artist 0 (songs 0..19), has skipped Artist 2 (40..59) and never heard Artist 1
        Database::exec(db, QStringLiteral("DELETE FROM play_events"));
        Database::exec(db, QStringLiteral("UPDATE songs SET playCount = 0, lastPlayed = 0"));
        const qint64 now = QDateTime::currentMSecsSinceEpoch(), day = 86400000LL;
        for (int n = 0; n < 12; ++n)
            Database::exec(db, QStringLiteral("INSERT INTO play_events (songId, artistId, startedAt, listenedMs, durationMs, skipped, completed) "
                                              "VALUES (?, 's1~ar0', ?, 180000, 180000, 0, 1)"),
                           {QStringLiteral("s1~so%1").arg(n), now - (10 + n) * day});
        for (int n = 40; n < 46; ++n)
            Database::exec(db, QStringLiteral("INSERT INTO play_events (songId, artistId, startedAt, listenedMs, durationMs, skipped, completed) "
                                              "VALUES (?, 's1~ar2', ?, 5000, 180000, 1, 0)"),
                           {QStringLiteral("s1~so%1").arg(n), now - 5 * day});
        MixEngine::Options opts;
        opts.online = false;
        opts.seed = 42;
        opts.size = 20;
        const QList<MixEngine::Mix> mixes = MixEngine::build(db, *m_app->sources(), opts);
        QHash<QString, MixEngine::Mix> byKey;
        for (const MixEngine::Mix &m : mixes)
            byKey.insert(m.key, m);
        QVERIFY(byKey.contains(QStringLiteral("my")));
        QVERIFY(byKey.contains(QStringLiteral("discovery")));
        QVERIFY(byKey.contains(QStringLiteral("random")));
        QVERIFY(byKey.contains(QStringLiteral("artist:s1~ar0")));
        const auto artistOf = [](const QString &id) { return id.mid(5).toInt() / 20; };
        const QStringList my = byKey.value(QStringLiteral("my")).songIds;
        QVERIFY(my.size() >= 12 && my.size() <= 20);
        QCOMPARE(QSet<QString>(my.cbegin(), my.cend()).size(), my.size());
        int loved = 0, skipped = 0;
        for (const QString &id : my) {
            loved += artistOf(id) == 0;
            skipped += id.mid(5).toInt() >= 40 && id.mid(5).toInt() < 46;
        }
        QVERIFY2(loved >= my.size() / 2, qPrintable(QString::number(loved)));   // mostly what is liked
        QCOMPARE(skipped, 0);                                                    // never what was skipped
        // discovery only holds what was never played
        for (const QString &id : byKey.value(QStringLiteral("discovery")).songIds)
            QVERIFY2(id.mid(5).toInt() >= 12 && !(id.mid(5).toInt() >= 40 && id.mid(5).toInt() < 46), qPrintable(id));

        // a song mix starts with its seed, repeats nothing and leans to the seed's artist
        const QStringList instant = MixEngine::instantMix(db, *m_app->sources(), opts, {MixEngine::Seed::Song, QStringLiteral("s1~so25")}, 20);
        QCOMPARE(instant.constFirst(), QStringLiteral("s1~so25"));
        QCOMPARE(QSet<QString>(instant.cbegin(), instant.cend()).size(), instant.size());
        int sameArtist = 0;
        for (const QString &id : instant)
            sameArtist += artistOf(id) == 1;
        QVERIFY2(sameArtist >= 6, qPrintable(QString::number(sameArtist)));

        // more of a mix never repeats what is excluded; an artist skipped twice is avoided by radio
        QSet<QString> exclude(my.cbegin(), my.cend());
        for (const QString &id : MixEngine::extend(db, *m_app->sources(), opts, QStringLiteral("my"), exclude, 10))
            QVERIFY(!exclude.contains(id));
        const QStringList radio = MixEngine::continueRadio(db, *m_app->sources(), opts,
            {{QStringLiteral("s1~so3"), false}, {QStringLiteral("s1~so40"), true}, {QStringLiteral("s1~so41"), true}}, {QStringLiteral("s1~so3")}, 15);
        QVERIFY(!radio.isEmpty());
        for (const QString &id : radio)
            QVERIFY2(artistOf(id) != 2 && id != QLatin1String("s1~so3"), qPrintable(id));

        // with the server's "similar songs" the neighbouring artist joins an artist radio
        opts.online = true;
        m_good.calls.clear();
        m_bad.calls.clear();
        const QStringList online = MixEngine::instantMix(db, *m_app->sources(), opts, {MixEngine::Seed::Artist, QStringLiteral("s1~ar0")}, 20);
        QVERIFY(m_bad.calls.contains(QStringLiteral("getSimilarSongs2 ar0")));
        int neighbour = 0;
        for (const QString &id : online)
            neighbour += artistOf(id) == 1;
        QVERIFY2(neighbour >= 3, qPrintable(QString::number(neighbour)));

        // the QML-facing side: the list for the home page, and playing a mix keeps extending it
        Mixes *m = m_app->mixes();
        QSignalSpy changed(m, &Mixes::changed);
        m->refresh(true);
        QTRY_VERIFY_WITH_TIMEOUT(!m->loading() && !m->list().isEmpty(), 20000);
        QCOMPARE(m->list().constFirst().toMap().value(QStringLiteral("key")).toString(), QStringLiteral("my"));
        Player *p = m_app->player();
        m_app->settings()->setMixSize(25);
        m->refresh(true);
        QTRY_VERIFY_WITH_TIMEOUT(!m->loading(), 20000);
        m->play(QStringLiteral("my"));
        QVERIFY(p->playing());
        QCOMPARE(p->context(), QStringLiteral("mix:my"));
        const int before = p->count();
        p->jumpTo(before - 2);
        QTRY_VERIFY_WITH_TIMEOUT(p->count() > before, 15000);
        p->pause();
    }

    void smartPlaylistsInTheLibrary()
    {
        Library *lib = m_app->library();
        const QString id = lib->saveSmartPlaylist(QString(), QStringLiteral("Old jazz"),
            QStringLiteral(R"({"matchAll":true,"rules":[{"field":"GENRE","op":"IS","value":"jazz"},{"field":"YEAR","op":"LT","value":"1992"}],"sort":"TITLE","limit":0})"));
        QVERIFY(id.toLongLong() > 0);
        // FakeServer: even album numbers are Jazz, years are 1990 + album number → albums x.0 (1990)
        const QStringList ids = lib->smartSongIds(id);
        QCOMPARE(ids.size(), 15);
        QCOMPARE(lib->smartMatchCount(lib->smartPlaylist(id).value(QStringLiteral("spec")).toString()), 15);
        LibraryModel songs;
        songs.setKind(QStringLiteral("smartSongs"));
        songs.setArg(id);
        songs.componentComplete();
        QCOMPARE(songs.count(), 15);
        LibraryModel lists;
        lists.setKind(QStringLiteral("playlists"));
        lists.componentComplete();
        QCOMPARE(lists.count(), 3);   // the smart one first, then the two servers' own
        QCOMPARE(lists.get(0).value(QStringLiteral("type")).toString(), QStringLiteral("smart"));
        QCOMPARE(lists.get(0).value(QStringLiteral("id")).toString(), QStringLiteral("smart~") + id);
        QCOMPARE(lists.get(1).value(QStringLiteral("type")).toString(), QStringLiteral("playlist"));
        QCOMPARE(lib->smartTemplates().size(), 6);
        QVERIFY(lib->smartFields().size() >= 15);

        // kept offline: exactly the tracks the rules select are fetched, and dropped with the playlist
        Downloads *d = m_app->downloads();
        d->setPinned(QStringLiteral("smart"), id, true);
        QTRY_COMPARE_WITH_TIMEOUT(d->finished(), 15, 60000);
        lib->deleteSmartPlaylist(id);
        d->reconcile();
        QTRY_COMPARE(d->finished(), 0);
        QVERIFY(lib->smartPlaylist(id).isEmpty());
    }

    void lyricsRatingsSleepAndPlaylists()
    {
        Player *p = m_app->player();
        Library *lib = m_app->library();
        m_app->settings()->setAutoplay(false);

        // ---- lyrics: fetched once someone wants them, the sung line follows the position ----
        Lyrics *ly = m_app->lyrics();
        QCOMPARE(Lyrics::parseLrc(QStringLiteral("[00:01.50]a\n[00:03]b\n[01:02.345][00:00.5]c")).size(), 4);
        QCOMPARE(Lyrics::lineAt({0, 400, 800}, 399), 0);
        QCOMPARE(Lyrics::lineAt({100, 400}, 50), -1);
        m_good.calls.clear();
        m_bad.calls.clear();
        p->playSongs({QStringLiteral("s1~so20"), QStringLiteral("s1~so21"), QStringLiteral("s1~so59")}, 0, false, QStringLiteral("playlist"));
        QVERIFY(!ly->available());
        QVERIFY(m_bad.calls.filter(QStringLiteral("getLyrics")).isEmpty());   // nobody is looking: nothing is asked
        ly->setWanted(true);
        QTRY_VERIFY_WITH_TIMEOUT(ly->available(), 10000);
        QVERIFY(ly->synced());
        QCOMPARE(ly->lines().size(), 3);
        QCOMPARE(ly->lines().at(1).toMap().value(QStringLiteral("v")).toString(), QStringLiteral("Вторая строка"));
        QVERIFY(listenUntil([&] { return p->position() > 500; }));
        QCOMPARE(ly->current(), 1);
        QVERIFY(listenUntil([&] { return p->position() > 850 || p->index() == 1; }));

        // ---- sleep: "when this track ends" stops at the boundary, with the next track loaded ----
        QVERIFY(listenUntil([&] { return p->index() == 1 && p->position() > 100; }));
        p->sleepAfterThisTrack();
        QVERIFY(p->sleepAtEndOfTrack());
        QVERIFY(listenUntil([&] { return !p->playing(); }));
        QCOMPARE(p->index(), 2);
        QVERIFY(p->position() < 200);
        QVERIFY(!p->sleepAtEndOfTrack());
        // a timer in minutes counts down and can be cancelled
        p->sleepIn(30);
        QVERIFY(p->sleepRemaining() > 29 * 60 && p->sleepRemaining() <= 30 * 60);
        p->cancelSleep();
        QCOMPARE(p->sleepRemaining(), 0);
        // the last track has no lyrics: that is an answer too, and it is remembered
        QTRY_VERIFY_WITH_TIMEOUT(!ly->loading(), 10000);
        QVERIFY(!ly->available());
        ly->setWanted(false);

        // ---- ratings go to every server that has the track ----
        m_good.calls.clear();
        m_bad.calls.clear();
        lib->setRating(QStringLiteral("s1~so21"), 4);
        QCOMPARE(lib->rating(QStringLiteral("s1~so21")), 4);
        QCOMPARE(lib->rating(QStringLiteral("s2~so21")), 4);
        QTRY_VERIFY(m_good.calls.contains(QStringLiteral("setRating so21 4")));
        QTRY_VERIFY(m_bad.calls.contains(QStringLiteral("setRating so21 4")));

        // ---- server playlists: create, add, remove, rename, delete ----
        QSignalSpy done(lib, &Library::playlistDone);
        lib->createPlaylist(QStringLiteral("Road trip"), {QStringLiteral("s1~so30"), QStringLiteral("s1~so31")});
        QVERIFY(done.wait(10000));
        QVERIFY2(done.at(0).at(0).toBool(), qPrintable(done.at(0).at(1).toString()));
        const QString pl = done.at(0).at(2).toString();
        QVERIFY(pl.startsWith(QStringLiteral("s1~pl")));
        QCOMPARE(lib->playlist(pl).value(QStringLiteral("title")).toString(), QStringLiteral("Road trip"));
        QCOMPARE(lib->playlistSongIds(pl), (QStringList{QStringLiteral("s1~so30"), QStringLiteral("s1~so31")}));
        done.clear();
        lib->addToPlaylist(pl, {QStringLiteral("s2~so32")});   // a copy from the other server is mapped to this one
        QVERIFY(done.wait(10000));
        QCOMPARE(lib->playlistSongIds(pl).size(), 3);
        QCOMPARE(lib->playlistSongIds(pl).constLast(), QStringLiteral("s1~so32"));
        done.clear();
        lib->removeFromPlaylist(pl, 0);
        QVERIFY(done.wait(10000));
        QCOMPARE(lib->playlistSongIds(pl), (QStringList{QStringLiteral("s1~so31"), QStringLiteral("s1~so32")}));
        done.clear();
        lib->renamePlaylist(pl, QStringLiteral("Long road"));
        QVERIFY(done.wait(10000));
        QCOMPARE(lib->playlist(pl).value(QStringLiteral("title")).toString(), QStringLiteral("Long road"));
        done.clear();
        lib->deletePlaylist(pl);
        QVERIFY(done.wait(10000));
        QVERIFY(lib->playlist(pl).isEmpty());

        // ---- genres and the artist's most played ----
        LibraryModel genres;
        genres.setKind(QStringLiteral("genres"));
        genres.componentComplete();
        QCOMPARE(genres.count(), 2);
        LibraryModel jazz;
        jazz.setKind(QStringLiteral("genreSongs"));
        jazz.setArg(QStringLiteral("Jazz"));
        jazz.componentComplete();
        QCOMPARE(jazz.count(), 30);
        p->pause();
    }

    void musicOnTheDevice()
    {
        Player *p = m_app->player();
        Library *lib = m_app->library();
        const QString music = m_dir.filePath(QStringLiteral("Music"));
        QDir().mkpath(music + QStringLiteral("/Кино/Группа крови"));
        const auto make = [&](const QString &file, const QStringList &tags) {
            QStringList args{QStringLiteral("-v"), QStringLiteral("error"), QStringLiteral("-i"), m_tone};
            for (const QString &t : tags)
                args << QStringLiteral("-metadata") << t;
            args << QStringLiteral("-y") << file;
            return QProcess::execute(QStringLiteral("ffmpeg"), args) == 0;
        };
        QVERIFY(make(music + QStringLiteral("/Кино/Группа крови/01.flac"),
                     {QStringLiteral("title=Группа крови"), QStringLiteral("artist=Кино"), QStringLiteral("album=Группа крови"),
                      QStringLiteral("track=1/11"), QStringLiteral("date=1988-01-05"), QStringLiteral("genre=Рок")}));
        QVERIFY(make(music + QStringLiteral("/Кино/Группа крови/02.flac"),
                     {QStringLiteral("title=Закрой за мной дверь"), QStringLiteral("artist=Кино"), QStringLiteral("album=Группа крови"),
                      QStringLiteral("track=2")}));
        // the same recording as one the servers have: it must become one entry, played from the disk
        QVERIFY(make(music + QStringLiteral("/copy.flac"),
                     {QStringLiteral("title=Song 0"), QStringLiteral("artist=Artist 0"), QStringLiteral("album=Album 0.0"),
                      QStringLiteral("track=1")}));
        QImage cover(40, 40, QImage::Format_RGB32);
        cover.fill(Qt::red);
        QVERIFY(cover.save(music + QStringLiteral("/Кино/Группа крови/cover.jpg")));
        QFile notes(music + QStringLiteral("/notes.txt"));   // not music: must be ignored
        QVERIFY(notes.open(QIODevice::WriteOnly));
        notes.close();

        QSignalSpy synced(m_app->sync(), &SyncManager::libraryChanged);
        m_app->setLocalMusic(true, {music});
        QVERIFY(synced.wait(30000));
        QVERIFY2(m_app->sync()->error().isEmpty(), qPrintable(m_app->sync()->error()));
        QVERIFY(m_app->localMusic());
        const auto count = [](const QString &sql) {
            QSqlDatabase db = Database::get();
            QSqlQuery q = Database::exec(db, sql);
            return q.next() ? q.value(0).toInt() : -1;
        };
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM songs WHERE sourceId = 'local'")), 3);
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM albums WHERE sourceId = 'local' AND name = 'Группа крови' AND songCount = 2 AND year = 1988")), 1);
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM artists WHERE sourceId = 'local' AND name = 'Кино'")), 1);
        QCOMPARE(lib->songCount(), 62);   // 60 on the servers + the two new ones; the copy merged
        QString copyId, kinoId;
        {
            QSqlDatabase db = Database::get();
            QSqlQuery q = Database::exec(db, QStringLiteral("SELECT id, isPrimary FROM songs WHERE sourceId = 'local' AND title = 'Song 0'"));
            QVERIFY(q.next());
            copyId = q.value(0).toString();
            QVERIFY(q.value(1).toBool());   // the file on the device represents the merged entry
            q = Database::exec(db, QStringLiteral("SELECT id FROM songs WHERE sourceId = 'local' AND track = 1 AND album = 'Группа крови'"));
            QVERIFY(q.next());
            kinoId = q.value(0).toString();
        }
        // search finds the Cyrillic title whatever the case
        LibraryModel found;
        found.setKind(QStringLiteral("songs"));
        found.setFilter(QStringLiteral("ГРУППА"));
        found.componentComplete();
        QCOMPARE(found.count(), 2);
        // the cover lying in the folder is the album's cover
        QVERIFY(!m_app->covers()->ensure(kinoId, Covers::Small).isEmpty());

        // played from the disk: no server hears a thing
        m_good.calls.clear();
        m_bad.calls.clear();
        p->playSongs({copyId}, 0, false, QStringLiteral("playlist"));
        QVERIFY(listenUntil([&] { return p->position() > 300; }));
        QCOMPARE(p->loaded(), 1.0);
        QVERIFY(m_good.calls.filter(QStringLiteral("stream")).isEmpty());
        QVERIFY(m_bad.calls.filter(QStringLiteral("stream")).isEmpty());
        p->pause();

        // a star on a local track survives a rescan; a deleted file leaves the library
        lib->setStarred(kinoId, QStringLiteral("song"), true);
        QFile::remove(music + QStringLiteral("/Кино/Группа крови/02.flac"));
        m_app->sync()->sync(QStringLiteral("local"));
        QVERIFY(synced.wait(30000));
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM songs WHERE sourceId = 'local'")), 2);
        QCOMPARE(count(QStringLiteral("SELECT starred FROM songs WHERE id = '%1'").arg(kinoId)), 1);
        QCOMPARE(count(QStringLiteral("SELECT songCount FROM albums WHERE sourceId = 'local' AND name = 'Группа крови'")), 1);

        m_app->setLocalMusic(false);
        QVERIFY(!m_app->localMusic());
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM songs WHERE sourceId = 'local'")), 0);
        QCOMPARE(lib->songCount(), 60);
    }

    void removingASourceDropsItsShare()
    {
        m_app->removeSource(QStringLiteral("s2"));
        QCOMPARE(m_app->sources()->count(), 1);
        QCOMPARE(m_app->library()->songCount(), 60);   // s1 still has everything
        m_app->removeSource(m_app->sources()->all().constFirst().id);
        QCOMPARE(m_app->library()->songCount(), 0);
    }

    void noQmlWarnings()
    {
        stopAll();
        QStringList real;
        for (const QString &w : std::as_const(g_warnings)) {
            // expected noise: the servers answering 404, covers of removed sources
            // "DelegateModel::cancel" is Qt's own: it says so when a list's model shrinks while rows
            // are still being created, and then carries on correctly
            if (w.contains(QLatin1String("cannot open")) || w.contains(QLatin1String("Failed to get image from provider"))
                || w.contains(QLatin1String("failed:")) || w.contains(QLatin1String("DelegateModel::cancel")))
                continue;
            real << w;
        }
        QVERIFY2(real.isEmpty(), qPrintable(real.join(QLatin1Char('\n'))));
    }
};

QTEST_MAIN(UiTest)
#include "ui_test.moc"
