#include "FramePreviewProvider.h"

#include <QMutexLocker>

#include <cmath>

namespace {

// About a hundred pictures.
constexpr int cacheKiB = 32 * 1024;

} // namespace

FramePreviewProvider::FramePreviewProvider()
    : QQuickImageProvider(QQuickImageProvider::Image, QQuickImageProvider::ForceAsynchronousImageLoading),
      m_cache(cacheKiB) {
}

void FramePreviewProvider::setVideo(const QString &path) {
    QMutexLocker locker(&m_mutex);

    if (path == m_path) {
        return;
    }

    m_path = path;
    m_grabber.reset();
    m_cache.clear();
}

QImage FramePreviewProvider::requestImage(const QString &id, QSize *size, const QSize &requestedSize) {
    Q_UNUSED(requestedSize)

    QMutexLocker locker(&m_mutex);
    bool ok = false;
    const double seconds = id.toDouble(&ok);
    QImage image;

    if (ok && !m_path.isEmpty()) {
        const qint64 key = std::llround(seconds * 1000);

        if (const QImage *cached = m_cache.object(key)) {
            image = *cached;
        } else {
            if (!m_grabber) {
                m_grabber = std::make_unique<svc::FrameGrabber>(m_path);
            }

            const svc::VideoFrame frame = m_grabber->grab(seconds, pictureSize);

            if (!frame.isNull()) {
                image = QImage(reinterpret_cast<const uchar *>(frame.pixels.constData()), frame.width, frame.height,
                               frame.width * 4, QImage::Format_RGB32)
                            .copy();
                m_cache.insert(key, new QImage(image), int(image.sizeInBytes() / 1024) + 1);
            }
        }
    }

    if (size) {
        *size = image.size();
    }

    return image;
}
