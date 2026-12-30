#pragma once

#include <QQuickFramebufferObject>
#include <QSize>
#include <QtQml/qqmlregistration.h>

#include <memory>

struct mpv_handle;

// Video item backed by libmpv's OpenGL render API. Qt Quick must use the OpenGL backend
// (QQuickWindow::setGraphicsApi in main).
class MpvObject : public QQuickFramebufferObject {
    Q_OBJECT
    QML_NAMED_ELEMENT(MpvPlayer)

    Q_PROPERTY(bool paused READ paused WRITE setPaused NOTIFY pausedChanged)
    Q_PROPERTY(double position READ position NOTIFY positionChanged)
    Q_PROPERTY(double duration READ duration NOTIFY durationChanged)
    // The size of the picture as it is shown, with square pixels and after rotation; empty while it is unknown.
    Q_PROPERTY(QSize videoSize READ videoSize NOTIFY videoSizeChanged)
    Q_PROPERTY(int volume READ volume WRITE setVolume NOTIFY volumeChanged)
    Q_PROPERTY(bool muted READ muted WRITE setMuted NOTIFY mutedChanged)

public:
    explicit MpvObject(QQuickItem *parent = nullptr);
    ~MpvObject() override;

    Renderer *createRenderer() const override;

    bool paused() const;
    void setPaused(bool paused);
    double position() const;
    double duration() const;
    QSize videoSize() const;
    int volume() const;
    void setVolume(int volume);
    bool muted() const;
    void setMuted(bool muted);

    // Opens a file paused on its first frame (F-05). Exact seeks start from the container this much before their
    // target, for containers where a seek can land past it.
    void loadFile(const QString &path, double seekMargin);
    Q_INVOKABLE void togglePause();
    // Exact seek to an absolute time. False when mpv refuses it: seekCompleted will not come.
    bool seek(double seconds);
    // Fast seek to the keyframe nearest to an absolute time, while the timeline is dragged.
    void seekFast(double seconds);

    // Shared with the renderer: the handle must outlive the render context.
    std::shared_ptr<mpv_handle> handle() const;

signals:
    void pausedChanged();
    void positionChanged();
    void durationChanged();
    void videoSizeChanged();
    void volumeChanged();
    void mutedChanged();
    // The file is open and its duration is known.
    void fileLoaded();
    void loadFailed(const QString &message);
    // Playback or the paused picture is at the position of the last seek.
    void seekCompleted();

private:
    Q_INVOKABLE void processEvents();
    void handlePropertyChange(const char *name, int format, void *data);
    bool command(const QStringList &arguments);
    void setOption(const char *name, const char *value);

    std::shared_ptr<mpv_handle> m_handle;
    bool m_paused = true;
    double m_position = 0;
    double m_duration = 0;
    QSize m_unturnedVideoSize{0, 0};
    int m_videoRotation = 0;
    int m_volume = 100;
    bool m_muted = false;
};
