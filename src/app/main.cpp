#include "AppController.h"
#include "FramePreviewProvider.h"

#include <QCommandLineParser>
#include <QGuiApplication>
#include <QIcon>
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

#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
    // The window icon (P-11); on Windows and macOS it comes from the executable and the bundle.
    QIcon icon;

    for (const int size : {16, 24, 32, 48, 64, 128, 256}) {
        icon.addFile(QStringLiteral(":/icons/%1.png").arg(size));
    }

    QGuiApplication::setWindowIcon(icon);
#endif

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
    // Owned by the engine.
    auto *framePreview = new FramePreviewProvider;
    engine.addImageProvider(QStringLiteral("frame"), framePreview);
    QObject::connect(
        &engine, &QQmlApplicationEngine::objectCreationFailed, &application, []() { QCoreApplication::exit(1); },
        Qt::QueuedConnection);
    engine.loadFromModule("SimpleVideoCutter", "Main");

    if (engine.rootObjects().isEmpty()) {
        return 1;
    }

    auto *app = engine.singletonInstance<AppController *>("SimpleVideoCutter", "App");
    QObject::connect(app, &AppController::readyChanged, app, [app, framePreview] {
        framePreview->setVideo(app->ready() ? app->videoPath() : QString());
    });
    app->start(files.isEmpty() ? QString() : files.front());

    return application.exec();
}
