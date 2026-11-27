// The audio pipeline without a sound card: the test pulls the audio itself and checks what
// would have been heard. Test tones are generated with the ffmpeg command-line tool.
#include "api/subsonic.h"
#include "fakeserver.h"
#include "player/decoder.h"
#include "net/fetch.h"
#include "player/engine.h"
#include "player/eq.h"
#include "player/output.h"
#include <QElapsedTimer>
#include <QFileInfo>
#include <QProcess>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>
#include <cmath>
#include <mutex>

struct Heard {
    qint64 frames = 0;       // frames that carried audio
    qint64 quietBlocks = 0;  // 10 ms blocks inside the audio that were silent
    float peak = 0;
    QList<quint64> started;
    bool finished = false;
};

class EngineTest : public QObject
{
    Q_OBJECT
    QTemporaryDir m_dir;
    QString m_a, m_b, m_long, m_mp3;

    QString tone(const QString &name, int hz, double seconds, int rate, const QStringList &extra = {})
    {
        const QString file = m_dir.filePath(name);
        QStringList args{QStringLiteral("-v"), QStringLiteral("error"), QStringLiteral("-f"), QStringLiteral("lavfi"),
                         QStringLiteral("-i"),
                         QStringLiteral("sine=frequency=%1:sample_rate=%2:duration=%3").arg(hz).arg(rate).arg(seconds),
                         QStringLiteral("-af"), QStringLiteral("volume=8dB")};
        args << extra << QStringLiteral("-y") << file;
        return QProcess::execute(QStringLiteral("ffmpeg"), args) == 0 ? file : QString();
    }

    // Pulls audio like an output would until the engine reports the end (or `stopAfter` frames).
    Heard listen(Engine &e, qint64 stopAfter = -1, Heard h = Heard())
    {
        QSignalSpy started(&e, &Engine::started);
        QSignalSpy finished(&e, &Engine::finished);
        std::vector<float> buf(480 * 2);
        QElapsedTimer t;
        t.start();
        const qint64 begin = h.frames;
        while (finished.isEmpty() && t.elapsed() < 20000 && (stopAfter < 0 || h.frames - begin < stopAfter)) {
            const int want = stopAfter < 0 ? 480 : int(qMin<qint64>(480, stopAfter - (h.frames - begin)));
            const int n = e.render(buf.data(), want);
            if (n == 0) {
                QThread::msleep(1);
                e.dispatch();
                QCoreApplication::processEvents();
                continue;
            }
            double sum = 0;
            for (int i = 0; i < n * 2; ++i) {
                sum += double(buf[size_t(i)]) * buf[size_t(i)];
                h.peak = qMax(h.peak, std::fabs(buf[size_t(i)]));
            }
            if (n == 480 && std::sqrt(sum / (n * 2)) < 0.01)
                ++h.quietBlocks;
            h.frames += n;
        }
        e.dispatch();
        QCoreApplication::processEvents();
        for (const auto &s : started)
            h.started << s.at(0).toULongLong();
        h.finished = !finished.isEmpty();
        return h;
    }

private Q_SLOTS:
    void initTestCase()
    {
        m_a = tone(QStringLiteral("a.flac"), 440, 1.0, 44100);
        m_b = tone(QStringLiteral("b.flac"), 880, 1.0, 48000);
        m_long = tone(QStringLiteral("long.flac"), 660, 3.0, 44100);
        m_mp3 = tone(QStringLiteral("c.mp3"), 550, 1.0, 44100);   // empty when ffmpeg has no MP3 encoder
        if (m_a.isEmpty() || m_b.isEmpty() || m_long.isEmpty())
            QSKIP("the ffmpeg command-line tool is needed to generate test tones");
    }

    void decoderResamplesToTheOutputFormat()
    {
        Decoder d;
        QString error;
        QVERIFY2(d.open(m_a, 0, 0, nullptr, &error), qPrintable(error));
        QCOMPARE(d.durationMs(), 1000);
        std::vector<float> buf(4096 * 2);
        qint64 frames = 0;
        for (int n; (n = d.read(buf.data(), 4096)) > 0;)
            frames += n;
        QVERIFY2(qAbs(frames - 48000) < 64, qPrintable(QString::number(frames)));
        QVERIFY(!Decoder().open(m_dir.filePath(QStringLiteral("missing.flac")), 0, 0, nullptr, &error));
        QVERIFY(!error.isEmpty());
    }

    void decoderSeeksToTheSample()
    {
        Decoder d;
        QVERIFY(d.open(m_long, 0, 0, nullptr, nullptr));
        QVERIFY(d.seek(2500));
        std::vector<float> buf(4096 * 2);
        qint64 frames = 0;
        for (int n; (n = d.read(buf.data(), 4096)) > 0;)
            frames += n;
        QVERIFY2(qAbs(frames - 24000) < 64, qPrintable(QString::number(frames)));
    }

    void cueClipPlaysOnlyItsPart()
    {
        Decoder d;
        QVERIFY(d.open(m_long, 1000, 2000, nullptr, nullptr));
        QCOMPARE(d.durationMs(), 1000);
        std::vector<float> buf(4096 * 2);
        qint64 frames = 0;
        for (int n; (n = d.read(buf.data(), 4096)) > 0;)
            frames += n;
        QCOMPARE(frames, 48000);
        QVERIFY(d.seek(900));   // relative to the clip
        frames = 0;
        for (int n; (n = d.read(buf.data(), 4096)) > 0;)
            frames += n;
        QCOMPARE(frames, 4800);
    }

    void twoTracksJoinWithoutAGap()
    {
        Engine e;
        e.play({1, m_a, 1.0f, 0, 0, 0});
        e.setNext({2, m_b, 1.0f, 0, 0, 0});
        const Heard h = listen(e);
        QVERIFY(h.finished);
        QCOMPARE(h.started, (QList<quint64>{1, 2}));
        QVERIFY2(qAbs(h.frames - 96000) < 128, qPrintable(QString::number(h.frames)));
        QCOMPARE(h.quietBlocks, 0);
        QCOMPARE(e.audibleToken(), 2);
        QVERIFY(qAbs(e.positionMs() - 1000) < 10);
        QCOMPARE(e.durationMs(), 1000);
    }

    void crossfadeBlendsIntoTheNextTrack()
    {
        Engine e;
        e.play({1, m_long, 1.0f, 0, 0, 0});
        Engine::Track next{2, m_b, 1.0f, 0, 0, 0};
        next.fadeMs = 500;
        e.setNext(next);
        Heard h = listen(e, 48000 * 2);        // two seconds in: still the first track alone
        QCOMPARE(e.audibleToken(), 1);
        h = listen(e, 48000 * 3 / 4, h);       // 2.75 s: in the middle of the overlap
        QCOMPARE(e.audibleToken(), 2);         // the incoming track is what "plays"
        QVERIFY2(qAbs(e.positionMs() - 250) < 15, qPrintable(QString::number(e.positionMs())));
        h = listen(e, -1, h);
        QVERIFY(h.finished);
        QCOMPARE(h.started, (QList<quint64>{1, 2}));
        // 3 s + 1 s, half a second of which is shared
        QVERIFY2(qAbs(h.frames - 168000) < 256, qPrintable(QString::number(h.frames)));
        QCOMPARE(h.quietBlocks, 0);
        QVERIFY2(h.peak < 1.2f, qPrintable(QString::number(h.peak)));
        QVERIFY(qAbs(e.positionMs() - 1000) < 10);
    }

    void seekBackOutOfACrossfade()
    {
        Engine e;
        e.play({1, m_long, 1.0f, 0, 0, 0});
        Engine::Track next{2, m_b, 1.0f, 0, 0, 0};
        next.fadeMs = 500;
        e.setNext(next);
        Heard h = listen(e, 48000 * 2);        // the decoder is in the overlap, the listener is not
        e.seek(1000);
        h = listen(e, -1, h);
        QVERIFY(h.finished);
        QCOMPARE(h.started, (QList<quint64>{1, 2}));
        // 2 s heard, then from 1.0 s again: 2 s + 1 s − 0.5 s
        QVERIFY2(qAbs(h.frames - 48000 * 9 / 2) < 512, qPrintable(QString::number(h.frames)));
    }

    void speedKeepsThePositionHonest()
    {
        Engine e;
        e.setSpeed(2.0);
        e.play({1, m_long, 1.0f, 0, 0, 0});
        Heard h = listen(e, 48000);            // one second of listening = two of the track
        QVERIFY2(qAbs(e.positionMs() - 2000) < 30, qPrintable(QString::number(e.positionMs())));
        e.setSpeed(1.0);                       // from here on in real time
        h = listen(e, -1, h);
        QVERIFY(h.finished);
        QVERIFY2(qAbs(h.frames - 96000) < 4800, qPrintable(QString::number(h.frames)));
        QCOMPARE(h.quietBlocks, 0);
        QVERIFY2(qAbs(e.positionMs() - 3000) < 40, qPrintable(QString::number(e.positionMs())));
        QCOMPARE(e.durationMs(), 3000);
    }

    void slowSpeedPlaysTheWholeTrack()
    {
        Engine e;
        e.setSpeed(0.5);
        e.play({1, m_a, 1.0f, 0, 0, 0});
        const Heard h = listen(e);
        QVERIFY(h.finished);
        QVERIFY2(qAbs(h.frames - 96000) < 4800, qPrintable(QString::number(h.frames)));
        QVERIFY2(qAbs(e.positionMs() - 1000) < 40, qPrintable(QString::number(e.positionMs())));
    }

    void silenceInsideATrackIsPassedOver()
    {
        // one second of tone, three of silence, one of tone
        const QString file = m_dir.filePath(QStringLiteral("gap.flac"));
        if (QProcess::execute(QStringLiteral("ffmpeg"), {QStringLiteral("-v"), QStringLiteral("error"), QStringLiteral("-f"),
                QStringLiteral("lavfi"), QStringLiteral("-i"),
                QStringLiteral("aevalsrc='if(lt(t,1)+gt(t,4),0.3*sin(2*PI*440*t),0)':d=5:s=44100"), QStringLiteral("-y"), file}) != 0)
            QSKIP("ffmpeg could not make the test file");
        Engine e;
        e.play({1, file, 1.0f, 0, 0, 0});
        const Heard whole = listen(e);
        QVERIFY2(qAbs(whole.frames - 48000 * 5) < 256, qPrintable(QString::number(whole.frames)));

        e.setSkipSilence(true);
        e.play({2, file, 1.0f, 0, 0, 0});
        Heard h = listen(e, 48000 * 3 / 2);   // 1.5 s of listening: already in the second tone
        QVERIFY2(e.positionMs() > 4000 && e.positionMs() < 4600, qPrintable(QString::number(e.positionMs())));
        h = listen(e, -1, h);
        QVERIFY(h.finished);
        QCOMPARE(h.started, (QList<quint64>{2}));   // one track all along
        // the two tones and a tenth of a second on either side of the pause
        QVERIFY2(qAbs(h.frames - 48000 * 22 / 10) < 2400, qPrintable(QString::number(h.frames)));
        QVERIFY2(qAbs(e.positionMs() - 5000) < 60, qPrintable(QString::number(e.positionMs())));

        // a seek into the pause lands on what follows it
        e.play({3, file, 1.0f, 0, 0, 0});
        listen(e, 4800);
        e.seek(2000);
        const Heard rest = listen(e);
        QVERIFY(rest.finished);
        QVERIFY2(rest.frames < 48000 * 14 / 10, qPrintable(QString::number(rest.frames)));
        e.setSkipSilence(false);
    }

    void equaliserShapesTheSound()
    {
        auto rms = [](const std::vector<float> &v) {
            double sum = 0;
            for (size_t i = v.size() / 2; i < v.size(); ++i)   // the settled half
                sum += double(v[i]) * v[i];
            return std::sqrt(sum / double(v.size() / 2));
        };
        auto sine = [](double hz, float amp) {
            std::vector<float> v(48000 * 2);
            for (int i = 0; i < 48000; ++i)
                v[size_t(i) * 2] = v[size_t(i) * 2 + 1] = amp * float(std::sin(2 * M_PI * hz * i / 48000.0));
            return v;
        };
        EqProfile p;
        p.limiter = false;
        p.bands = {{EqBand::Peak, 100, 6, 1.41}};
        QVERIFY(qAbs(p.responseDb(100) - 6) < 0.05);
        QVERIFY(qAbs(p.responseDb(5000)) < 0.1);

        EqProcessor eq;
        eq.set(EqConfig::compile(p, true, 48000));
        std::vector<float> low = sine(100, 0.1f), high = sine(5000, 0.1f);
        const double lowIn = rms(low), highIn = rms(high);
        eq.process(low.data(), 48000, 48000);
        QVERIFY2(qAbs(rms(low) / lowIn - 1.995) < 0.03, qPrintable(QString::number(rms(low) / lowIn)));
        eq.process(high.data(), 48000, 48000);
        QVERIFY(qAbs(rms(high) / highIn - 1.0) < 0.02);

        // a boost that would clip is held under the ceiling
        p.limiter = true;
        p.bands = {{EqBand::LowShelf, 200, 12, 0.71}};
        eq.set(EqConfig::compile(p, true, 48000));
        std::vector<float> loud = sine(60, 0.9f);
        eq.process(loud.data(), 48000, 48000);
        float peak = 0;
        for (float x : loud)
            peak = qMax(peak, std::fabs(x));
        QVERIFY2(peak <= 0.978f && peak > 0.9f, qPrintable(QString::number(peak)));

        // off, or flat: nothing to run
        QVERIFY(!EqConfig::compile(p, false, 48000));
        QVERIFY(!EqConfig::compile(EqProfile::builtins().first(), true, 48000));
        eq.set(nullptr);
        std::vector<float> same = sine(100, 0.1f);
        eq.process(same.data(), 48000, 48000);
        QCOMPARE(same, sine(100, 0.1f));
    }

    void equaliserProfilesRoundTrip()
    {
        const EqProfile p = EqProfile::parseAutoEq(QStringLiteral("autoeq:1"), QStringLiteral("Cans"), QStringLiteral(
            "Preamp: -6.2 dB\nFilter 1: ON LSC Fc 105 Hz Gain 6.5 dB Q 0.70\n"
            "Filter 2: ON PK Fc 2400 Hz Gain -3.1 dB Q 1.85\nFilter 3: ON HSC Fc 10000 Hz Gain 2 dB Q 0.7\n"
            "Filter 4: OFF PK Fc 50 Hz Gain 1 dB Q 1\n"));
        QCOMPARE(p.id, QStringLiteral("autoeq:1"));
        QCOMPARE(p.preampDb, -6.2);
        QCOMPARE(p.bands.size(), 3);
        QCOMPARE(p.bands.at(0).type, EqBand::LowShelf);
        QCOMPARE(p.bands.at(1).gainDb, -3.1);
        QCOMPARE(p.bands.at(2).type, EqBand::HighShelf);
        QVERIFY(EqProfile::parseAutoEq(QStringLiteral("x"), QStringLiteral("x"), QStringLiteral("nothing")).id.isEmpty());
        const EqProfile back = EqProfile::fromJson(p.toJson());
        QCOMPARE(back.toJson(), p.toJson());
        QCOMPARE(back.origin, QStringLiteral("autoeq"));
        QCOMPARE(EqProfile::builtins().size(), 8);
    }

    void engineAppliesTheEqualiser()
    {
        Engine e;
        EqProfile p;
        p.preampDb = -12;
        e.setEq(EqConfig::compile(p, true, 48000));
        e.play({1, m_a, 1.0f, 0, 0, 0});
        const Heard quiet = listen(e);
        e.setEq(nullptr);
        e.play({2, m_a, 1.0f, 0, 0, 0});
        const Heard loud = listen(e);
        QVERIFY2(qAbs(loud.peak / quiet.peak - 3.98f) < 0.1f, qPrintable(QString::number(loud.peak / quiet.peak)));
    }

    void positionFollowsWhatIsHeard()
    {
        Engine e;
        e.play({1, m_a, 1.0f, 0, 0, 0});
        e.setNext({2, m_b, 1.0f, 0, 0, 0});
        Heard h = listen(e, 24000);            // half a second in
        QCOMPARE(e.audibleToken(), 1);         // although the decoder is long past the first file
        QVERIFY(qAbs(e.positionMs() - 500) < 10);
        h = listen(e, 36000, h);               // 1.25 s
        QCOMPARE(e.audibleToken(), 2);
        QVERIFY2(qAbs(e.positionMs() - 250) < 12, qPrintable(QString::number(e.positionMs())));
        QCOMPARE(h.started, (QList<quint64>{1, 2}));
    }

    void seekInsideATrack()
    {
        Engine e;
        e.play({7, m_long, 1.0f, 0, 0, 0});
        Heard h = listen(e, 24000);
        e.seek(2000);
        h = listen(e, -1, h);
        QVERIFY(h.finished);
        QVERIFY2(qAbs(h.frames - (24000 + 48000)) < 64, qPrintable(QString::number(h.frames)));
        QVERIFY(qAbs(e.positionMs() - 3000) < 10);
        QCOMPARE(h.started, QList<quint64>{7});   // same track: no second "started"
    }

    void seekBackAfterTheDecoderRanAhead()
    {
        Engine e;
        e.play({1, m_a, 1.0f, 0, 0, 0});
        e.setNext({2, m_b, 1.0f, 0, 0, 0});
        Heard h = listen(e, 9600);     // 0.2 s heard; both files are fully decoded by now
        QCOMPARE(h.started, QList<quint64>{1});
        e.seek(100);
        h = listen(e, -1, h);
        QVERIFY(h.finished);
        QCOMPARE(h.started, (QList<quint64>{1, 2}));   // back in track 1 silently, then on to track 2
        // 0.2 s + the rest of track 1 from 0.1 s + track 2
        QVERIFY2(qAbs(h.frames - (9600 + 43200 + 48000)) < 128, qPrintable(QString::number(h.frames)));
        QCOMPARE(h.quietBlocks, 0);
    }

    void startInTheMiddleAndGain()
    {
        Engine e;
        e.play({3, m_long, 0.25f, 0, 0, 2000});
        const Heard h = listen(e);
        QVERIFY(h.finished);
        QVERIFY2(qAbs(h.frames - 48000) < 128, qPrintable(QString::number(h.frames)));
        QVERIFY(qAbs(e.positionMs() - 3000) < 10);
        Engine full;
        full.play({3, m_long, 1.0f, 0, 0, 2000});
        const Heard f = listen(full);
        QVERIFY(f.peak > 0.2f);
        QVERIFY2(qAbs(h.peak - f.peak * 0.25f) < 0.01f, qPrintable(QStringLiteral("%1 vs %2").arg(h.peak).arg(f.peak)));
    }

    void pauseStopsTheAudio()
    {
        Engine e;
        e.play({1, m_long, 1.0f, 0, 0, 0});
        Heard h = listen(e, 4800);
        e.setPaused(true);
        std::vector<float> buf(960);
        QCOMPARE(e.render(buf.data(), 480), 0);
        const qint64 pos = e.positionMs();
        QTest::qWait(60);
        QCOMPARE(e.positionMs(), pos);
        e.setPaused(false);
        h = listen(e, -1, h);
        QVERIFY(h.finished);
        QVERIFY2(qAbs(h.frames - 144000) < 128, qPrintable(QString::number(h.frames)));
    }

    void brokenTracksAreReported()
    {
        Engine e;
        QSignalSpy failed(&e, &Engine::failed);
        e.play({5, m_dir.filePath(QStringLiteral("nope.flac")), 1.0f, 0, 0, 0});
        QVERIFY(failed.wait(5000));
        QCOMPARE(failed.at(0).at(0).toULongLong(), 5);
        // a broken *next* track is reported too, and the current one still ends properly
        failed.clear();
        e.play({1, m_a, 1.0f, 0, 0, 0});
        e.setNext({6, m_dir.filePath(QStringLiteral("nope.flac")), 1.0f, 0, 0, 0});
        const Heard h = listen(e);
        QVERIFY(h.finished);
        QCOMPARE(failed.size(), 1);
        QCOMPARE(failed.at(0).at(0).toULongLong(), 6);
        QVERIFY2(qAbs(h.frames - 48000) < 128, qPrintable(QString::number(h.frames)));
    }

    void newPlayReplacesTheOldOne()
    {
        Engine e;
        e.play({1, m_long, 1.0f, 0, 0, 0});
        listen(e, 4800);
        e.play({2, m_b, 1.0f, 0, 0, 0});
        const Heard h = listen(e);
        QVERIFY(h.finished);
        QCOMPARE(h.started, QList<quint64>{2});
        QVERIFY2(qAbs(h.frames - 48000) < 128, qPrintable(QString::number(h.frames)));
        e.stop();
        QTest::qWait(50);
        std::vector<float> buf(960);
        QCOMPARE(e.render(buf.data(), 480), 0);
    }

    void mp3KeepsItsLength()
    {
        if (m_mp3.isEmpty())
            QSKIP("no MP3 encoder in this ffmpeg");
        Engine e;
        e.play({1, m_mp3, 1.0f, 0, 0, 0});
        e.setNext({2, m_b, 1.0f, 0, 0, 0});
        const Heard h = listen(e);
        // encoder delay and padding are cut: no extra silence at the join
        QVERIFY2(qAbs(h.frames - 96000) < 1500, qPrintable(QString::number(h.frames)));
        QCOMPARE(h.quietBlocks, 0);
    }

    void playsADownloadWhileItArrives()
    {
        FakeServer server;
        server.files.insert(QStringLiteral("so1"), m_long);
        const Credentials c = Credentials::create(server.url(), QStringLiteral("demo"), QStringLiteral("demo"));
        const QUrl url = SubsonicClient::streamUrl(c, QStringLiteral("so1"), 0, QStringLiteral("raw"));
        const QString file = m_dir.filePath(QStringLiteral("cache/abc.flac"));
        {
            Engine e;
            Engine::Track t{1, {}, 1.0f, 0, 0, 0, Fetch::start(url, file)};
            e.play(t);
            Heard h = listen(e, 24000);
            QCOMPARE(e.durationMs(), 3000);
            e.seek(2000);
            h = listen(e, -1, h);
            QVERIFY(h.finished);
            QVERIFY2(qAbs(h.frames - 72000) < 64, qPrintable(QString::number(h.frames)));
            QVERIFY(t.fetch->wait());
        }
        // what was played is now a complete file, identical to the original
        QVERIFY(QFile::exists(file));
        QVERIFY(!QFile::exists(file + QStringLiteral(".part")));
        QCOMPARE(QFileInfo(file).size(), QFileInfo(m_long).size());
        QCOMPARE(server.calls.count(QStringLiteral("stream so1")), 1);   // one download served the whole playback

        // a missing file fails fast and leaves nothing behind
        const QString gone = m_dir.filePath(QStringLiteral("cache/gone.flac"));
        Engine e;
        QSignalSpy failed(&e, &Engine::failed);
        e.play(Engine::Track{2, {}, 1.0f, 0, 0, 0,
                             Fetch::start(SubsonicClient::streamUrl(c, QStringLiteral("nope"), 0, QStringLiteral("raw")), gone)});
        QVERIFY(failed.wait(5000));
        QVERIFY(failed.at(0).at(1).toString().contains(QStringLiteral("404")));
        e.stop();
        QTRY_VERIFY(!QFile::exists(gone + QStringLiteral(".part")));
        QVERIFY(!QFile::exists(gone));
    }

    // The real output, muted: PipeWire must pull the audio at the speed of a sound card.
    void pipeWirePullsInRealTime()
    {
        Engine e(AudioOutput::createPipeWire());
        e.setVolume(0);
        QSignalSpy started(&e, &Engine::started);
        QSignalSpy finished(&e, &Engine::finished);
        QElapsedTimer t;
        t.start();
        e.play({1, m_a, 1.0f, 0, 0, 0});
        if (!started.wait(4000))
            QSKIP("no PipeWire session to play into");
        QVERIFY(finished.wait(4000));
        QVERIFY2(t.elapsed() > 900 && t.elapsed() < 3000, qPrintable(QString::number(t.elapsed())));
        // the session manager tells which device this goes to
        std::mutex lock;
        AudioOutput::Device device;
        e.output()->watchDevice([&](const AudioOutput::Device &d) {
            std::lock_guard lk(lock);
            device = d;
        });
        QTest::qWait(200);
        {
            std::lock_guard lk(lock);
            if (device.key.empty())
                qWarning("the default sink is not known (no session manager?)");
            else
                qInfo("output device: %s [%s]%s", device.label.c_str(), device.key.c_str(),
                      device.external ? " external" : "");
        }
        e.output()->watchDevice(nullptr);
        QVERIFY(qAbs(e.positionMs() - 1000) < 20);
        // paused: nothing is pulled, the position stands still
        e.play({2, m_long, 1.0f, 0, 0, 0});
        QVERIFY(started.wait(4000));
        QTest::qWait(300);
        e.setPaused(true);
        QTest::qWait(100);
        const qint64 pos = e.positionMs();
        QVERIFY(pos > 150 && pos < 1500);
        QTest::qWait(300);
        QCOMPARE(e.positionMs(), pos);
        e.setPaused(false);
        QTest::qWait(300);
        QVERIFY(e.positionMs() > pos + 150);
    }

    void streamsOverHttpWithSeeking()
    {
        FakeServer server;
        server.files.insert(QStringLiteral("so1"), m_long);
        const Credentials c = Credentials::create(server.url(), QStringLiteral("demo"), QStringLiteral("demo"));
        const QString url = SubsonicClient::streamUrl(c, QStringLiteral("so1"), 0, QStringLiteral("raw")).toString(QUrl::FullyEncoded);
        Engine e;
        e.play({1, url, 1.0f, 0, 0, 0});
        Heard h = listen(e, 24000);
        QCOMPARE(e.durationMs(), 3000);
        e.seek(2000);
        h = listen(e, -1, h);
        QVERIFY(h.finished);
        QVERIFY2(qAbs(h.frames - 72000) < 64, qPrintable(QString::number(h.frames)));
        QVERIFY(server.calls.contains(QStringLiteral("stream so1")));
    }
};

QTEST_GUILESS_MAIN(EngineTest)
#include "engine_test.moc"
