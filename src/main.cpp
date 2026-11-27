#include "app.h"
#include "player/mpris.h"
#include "player/output.h"
#include <QCommandLineParser>
#include <QGuiApplication>
#include <QIcon>
#include <QLocale>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTranslator>

int main(int argc, char **argv)
{
    QGuiApplication qt(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("slurpdrome"));
    QCoreApplication::setApplicationVersion(QStringLiteral(SLURPDROME_VERSION));
    QGuiApplication::setApplicationDisplayName(QStringLiteral("Slurpdrome"));
    QGuiApplication::setDesktopFileName(QStringLiteral("io.github.serlk.slurpdrome"));
    QGuiApplication::setWindowIcon(QIcon(QStringLiteral(":/assets/slurpdrome.svg")));

    QCommandLineParser args;
    args.setApplicationDescription(QStringLiteral("A music player for Navidrome servers"));
    args.addHelpOption();
    args.addVersionOption();
    const QCommandLineOption home(QStringLiteral("home"),
                                  QStringLiteral("Keep data, settings and cache under <dir> (a separate profile)."),
                                  QStringLiteral("dir"));
    args.addOption(home);
    args.process(qt);

    // one player per session: a second launch only brings the first one to the front
    if (!args.isSet(home) && Mpris::raiseRunningInstance())
        return 0;

    // English needs a catalogue too: it holds the plural forms ("1 track" / "2 tracks")
    QTranslator translator;
    if (translator.load(QLocale(), QStringLiteral("slurpdrome"), QStringLiteral("_"), QStringLiteral(":/i18n"))
        || translator.load(QStringLiteral(":/i18n/slurpdrome_en.qm")))
        QCoreApplication::installTranslator(&translator);

    App app(args.isSet(home) ? App::Paths::under(args.value(home)) : App::Paths::standard(),
            AudioOutput::createPipeWire());
    if (!app.ok()) {
        qCritical("Slurpdrome cannot open its library: %s", qPrintable(app.startupError()));
        return 1;
    }
    if (!args.isSet(home))
        app.mpris()->start();

    QQuickStyle::setStyle(QStringLiteral("Basic"));
    QQmlApplicationEngine engine;
    app.expose(&engine);
    engine.load(QUrl(QStringLiteral("qrc:/qml/Main.qml")));
    if (engine.rootObjects().isEmpty())
        return 1;
    QObject::connect(&app, &App::raiseRequested, &engine, [&engine] {
        if (auto *w = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst())) {
            w->show();
            w->raise();
            w->requestActivate();
        }
    });
    return qt.exec();
}
