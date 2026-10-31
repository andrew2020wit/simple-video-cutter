#include "AppController.h"

#include <QCommandLineParser>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QStyleHints>

#include <clocale>

int main(int argc, char *argv[]) {
    // The video item renders through libmpv's OpenGL API.
    QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);

    QGuiApplication application(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("simple-video-cutter"));
    QCoreApplication::setApplicationVersion(QStringLiteral(SVC_VERSION));
    QGuiApplication::setDesktopFileName(QStringLiteral("simple-video-cutter"));

    // libmpv requires the C numeric locale.
    std::setlocale(LC_NUMERIC, "C");

    QGuiApplication::styleHints()->setColorScheme(Qt::ColorScheme::Light);
    QQuickStyle::setStyle(QStringLiteral("Fusion"));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Simple Video Cutter"));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(QStringLiteral("file"), QStringLiteral("Video file to open."));
    parser.process(application);

    const QStringList files = parser.positionalArguments();

    QQmlApplicationEngine engine;
    QObject::connect(
        &engine, &QQmlApplicationEngine::objectCreationFailed, &application, []() { QCoreApplication::exit(1); },
        Qt::QueuedConnection);
    engine.loadFromModule("SimpleVideoCutter", "Main");

    if (engine.rootObjects().isEmpty()) {
        return 1;
    }

    auto *app = engine.singletonInstance<AppController *>("SimpleVideoCutter", "App");
    app->start(files.isEmpty() ? QString() : files.front());

    return application.exec();
}
