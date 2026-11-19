#pragma once

#include "FrameGrabber.h"

#include <QCache>
#include <QImage>
#include <QMutex>
#include <QQuickImageProvider>

#include <memory>

// Pictures over the timeline (F-32): "image://frame/<seconds>" is the keyframe at or before that time of the player in
// the open video. Pictures are made on Qt's image loading thread; recent ones are cached.
class FramePreviewProvider : public QQuickImageProvider {
public:
    // The longer side of a picture: twice the size on the screen, for a high pixel density.
    static constexpr int pictureSize = 384;

    FramePreviewProvider();

    // The open video; empty when none is open.
    void setVideo(const QString &path);

    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;

private:
    QMutex m_mutex;
    QString m_path;
    std::unique_ptr<svc::FrameGrabber> m_grabber;
    // By the time in milliseconds; the cost is the size of a picture in KiB.
    QCache<qint64, QImage> m_cache;
};
