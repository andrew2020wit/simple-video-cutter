#include "MpvObject.h"

#include <QMetaObject>
#include <QOpenGLContext>
#include <QOpenGLFramebufferObject>
#include <QQuickOpenGLUtils>

#include <mpv/client.h>
#include <mpv/render_gl.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

namespace {

// Lives in the GUI thread; mpv's update callback (any thread) reaches the item through it. It is deleted only
// after the update callback is unset, so a queued call never targets a deleted object.
class MpvUpdateBridge : public QObject {
    Q_OBJECT

public:
    Q_INVOKABLE void requestUpdate() {
        emit updateRequested();
    }

signals:
    void updateRequested();
};

void onMpvRenderUpdate(void *context) {
    QMetaObject::invokeMethod(static_cast<MpvUpdateBridge *>(context), "requestUpdate", Qt::QueuedConnection);
}

void onMpvWakeup(void *context) {
    QMetaObject::invokeMethod(static_cast<MpvObject *>(context), "processEvents", Qt::QueuedConnection);
}

void *getProcAddress(void *, const char *name) {
    QOpenGLContext *context = QOpenGLContext::currentContext();

    if (!context) {
        return nullptr;
    }

    return reinterpret_cast<void *>(context->getProcAddress(QByteArray(name)));
}

class MpvRenderer : public QQuickFramebufferObject::Renderer {
public:
    explicit MpvRenderer(MpvObject *item) : m_handle(item->handle()), m_bridge(new MpvUpdateBridge) {
        m_bridge->moveToThread(item->thread());
        QObject::connect(m_bridge, &MpvUpdateBridge::updateRequested, item, &QQuickItem::update);
    }

    ~MpvRenderer() override {
        if (m_context) {
            mpv_render_context_set_update_callback(m_context, nullptr, nullptr);
            mpv_render_context_free(m_context);
        }

        m_bridge->deleteLater();
    }

    QOpenGLFramebufferObject *createFramebufferObject(const QSize &size) override {
        if (!m_context) {
            mpv_opengl_init_params glInitParams{getProcAddress, nullptr};
            mpv_render_param parameters[] = {
                {MPV_RENDER_PARAM_API_TYPE, const_cast<char *>(MPV_RENDER_API_TYPE_OPENGL)},
                {MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &glInitParams},
                {MPV_RENDER_PARAM_INVALID, nullptr},
            };

            if (mpv_render_context_create(&m_context, m_handle.get(), parameters) < 0) {
                qWarning("Failed to create the mpv render context");
                m_context = nullptr;
            } else {
                mpv_render_context_set_update_callback(m_context, onMpvRenderUpdate, m_bridge);
            }
        }

        return QQuickFramebufferObject::Renderer::createFramebufferObject(size);
    }

    void render() override {
        if (!m_context) {
            return;
        }

        QOpenGLFramebufferObject *framebuffer = framebufferObject();
        mpv_opengl_fbo mpvFramebuffer{static_cast<int>(framebuffer->handle()), framebuffer->width(),
                                      framebuffer->height(), 0};
        int flipY = 0;
        mpv_render_param parameters[] = {
            {MPV_RENDER_PARAM_OPENGL_FBO, &mpvFramebuffer},
            {MPV_RENDER_PARAM_FLIP_Y, &flipY},
            {MPV_RENDER_PARAM_INVALID, nullptr},
        };
        mpv_render_context_render(m_context, parameters);
        QQuickOpenGLUtils::resetOpenGLState();
    }

private:
    std::shared_ptr<mpv_handle> m_handle;
    mpv_render_context *m_context = nullptr;
    MpvUpdateBridge *m_bridge;
};

} // namespace

MpvObject::MpvObject(QQuickItem *parent) : QQuickFramebufferObject(parent) {
    mpv_handle *handle = mpv_create();

    if (!handle) {
        qFatal("mpv_create failed");
    }

    m_handle = std::shared_ptr<mpv_handle>(handle, mpv_terminate_destroy);

    // Subtitles are not shown (F-09); user mpv configs and scripts are ignored.
    setOption("vo", "libmpv");
    setOption("hwdec", "auto-safe");
    setOption("keep-open", "yes");
    setOption("idle", "yes");
    setOption("sid", "no");
    setOption("sub-auto", "no");
    setOption("input-default-bindings", "no");
    setOption("input-vo-keyboard", "no");
    setOption("osc", "no");
    setOption("config", "no");
    setOption("load-scripts", "no");
    setOption("ytdl", "no");
    setOption("terminal", "no");
    setOption("audio-client-name", "Simple Video Cutter");

    if (mpv_initialize(handle) < 0) {
        qFatal("mpv_initialize failed");
    }

    mpv_observe_property(handle, 0, "pause", MPV_FORMAT_FLAG);
    mpv_observe_property(handle, 0, "time-pos", MPV_FORMAT_DOUBLE);
    mpv_observe_property(handle, 0, "duration", MPV_FORMAT_DOUBLE);
    mpv_observe_property(handle, 0, "video-out-params/dw", MPV_FORMAT_INT64);
    mpv_observe_property(handle, 0, "video-out-params/dh", MPV_FORMAT_INT64);
    mpv_observe_property(handle, 0, "video-out-params/rotate", MPV_FORMAT_INT64);
    mpv_observe_property(handle, 0, "volume", MPV_FORMAT_DOUBLE);
    mpv_observe_property(handle, 0, "mute", MPV_FORMAT_FLAG);
    mpv_set_wakeup_callback(handle, onMpvWakeup, this);
}

MpvObject::~MpvObject() {
    mpv_set_wakeup_callback(m_handle.get(), nullptr, nullptr);
    command({QStringLiteral("stop")});
}

QQuickFramebufferObject::Renderer *MpvObject::createRenderer() const {
    return new MpvRenderer(const_cast<MpvObject *>(this));
}

bool MpvObject::paused() const {
    return m_paused;
}

void MpvObject::setPaused(bool paused) {
    int flag = paused ? 1 : 0;
    mpv_set_property(m_handle.get(), "pause", MPV_FORMAT_FLAG, &flag);
}

double MpvObject::position() const {
    return m_position;
}

double MpvObject::duration() const {
    return m_duration;
}

QSize MpvObject::videoSize() const {
    // The size of mpv is that of the picture before it is turned.
    return m_videoRotation % 180 == 90 ? m_unturnedVideoSize.transposed() : m_unturnedVideoSize;
}

int MpvObject::volume() const {
    return m_volume;
}

void MpvObject::setVolume(int volume) {
    double value = std::clamp(volume, 0, 100);
    mpv_set_property(m_handle.get(), "volume", MPV_FORMAT_DOUBLE, &value);
}

bool MpvObject::muted() const {
    return m_muted;
}

void MpvObject::setMuted(bool muted) {
    int flag = muted ? 1 : 0;
    mpv_set_property(m_handle.get(), "mute", MPV_FORMAT_FLAG, &flag);
}

void MpvObject::loadFile(const QString &path, double seekMargin) {
    mpv_set_property(m_handle.get(), "hr-seek-demuxer-offset", MPV_FORMAT_DOUBLE, &seekMargin);
    setPaused(true);
    command({QStringLiteral("loadfile"), path, QStringLiteral("replace")});
}

void MpvObject::togglePause() {
    setPaused(!m_paused);
}

bool MpvObject::seek(double seconds) {
    return command({QStringLiteral("seek"), QString::number(std::max(0.0, seconds), 'f', 6),
                    QStringLiteral("absolute+exact")});
}

void MpvObject::seekFast(double seconds) {
    command({QStringLiteral("seek"), QString::number(std::max(0.0, seconds), 'f', 6),
             QStringLiteral("absolute+keyframes")});
}

std::shared_ptr<mpv_handle> MpvObject::handle() const {
    return m_handle;
}

void MpvObject::processEvents() {
    while (m_handle) {
        mpv_event *event = mpv_wait_event(m_handle.get(), 0);

        if (event->event_id == MPV_EVENT_NONE) {
            break;
        }

        switch (event->event_id) {
        case MPV_EVENT_PROPERTY_CHANGE: {
            const auto *property = static_cast<mpv_event_property *>(event->data);
            handlePropertyChange(property->name, property->format, property->data);

            break;
        }
        case MPV_EVENT_FILE_LOADED:
            // Read directly: the change of the observed property may come after this event.
            if (mpv_get_property(m_handle.get(), "duration", MPV_FORMAT_DOUBLE, &m_duration) < 0) {
                m_duration = 0;
            }

            emit durationChanged();
            emit fileLoaded();

            break;
        case MPV_EVENT_PLAYBACK_RESTART:
            emit seekCompleted();

            break;
        case MPV_EVENT_END_FILE: {
            const auto *endFile = static_cast<mpv_event_end_file *>(event->data);

            if (endFile->reason == MPV_END_FILE_REASON_ERROR) {
                emit loadFailed(QString::fromUtf8(mpv_error_string(endFile->error)));
            }

            break;
        }
        default:
            break;
        }
    }
}

void MpvObject::handlePropertyChange(const char *name, int format, void *data) {
    const bool hasValue = format != MPV_FORMAT_NONE && data;

    if (std::strcmp(name, "pause") == 0) {
        m_paused = hasValue ? *static_cast<int *>(data) != 0 : true;
        emit pausedChanged();
    } else if (std::strcmp(name, "time-pos") == 0) {
        m_position = hasValue ? *static_cast<double *>(data) : 0;
        emit positionChanged();
    } else if (std::strcmp(name, "duration") == 0) {
        m_duration = hasValue ? *static_cast<double *>(data) : 0;
        emit durationChanged();
    } else if (std::strcmp(name, "video-out-params/dw") == 0) {
        m_unturnedVideoSize.setWidth(hasValue ? int(*static_cast<std::int64_t *>(data)) : 0);
        emit videoSizeChanged();
    } else if (std::strcmp(name, "video-out-params/dh") == 0) {
        m_unturnedVideoSize.setHeight(hasValue ? int(*static_cast<std::int64_t *>(data)) : 0);
        emit videoSizeChanged();
    } else if (std::strcmp(name, "video-out-params/rotate") == 0) {
        m_videoRotation = hasValue ? int(*static_cast<std::int64_t *>(data)) : 0;
        emit videoSizeChanged();
    } else if (std::strcmp(name, "volume") == 0) {
        m_volume = hasValue ? int(*static_cast<double *>(data) + 0.5) : 100;
        emit volumeChanged();
    } else if (std::strcmp(name, "mute") == 0) {
        m_muted = hasValue && *static_cast<int *>(data) != 0;
        emit mutedChanged();
    }
}

bool MpvObject::command(const QStringList &arguments) {
    QList<QByteArray> utf8Arguments;
    std::vector<const char *> pointers;

    for (const QString &argument : arguments) {
        utf8Arguments.append(argument.toUtf8());
    }

    for (const QByteArray &argument : utf8Arguments) {
        pointers.push_back(argument.constData());
    }

    pointers.push_back(nullptr);

    return mpv_command(m_handle.get(), pointers.data()) >= 0;
}

void MpvObject::setOption(const char *name, const char *value) {
    mpv_set_option_string(m_handle.get(), name, value);
}

#include "MpvObject.moc"
