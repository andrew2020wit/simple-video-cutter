#pragma once

#include <QByteArray>
#include <QString>

#include <memory>

namespace svc {

// A decoded picture: 32-bit pixels 0xffRRGGBB in native byte order (QImage::Format_RGB32), rows without padding.
struct VideoFrame {
    int width = 0;
    int height = 0;
    QByteArray pixels;

    bool isNull() const {
        return pixels.isEmpty();
    }
};

// Pictures of keyframes for the frame preview over the timeline (F-32). Only the keyframe itself is decoded, so a
// picture takes little more than a keyframe search. Not thread-safe: one call at a time.
class FrameGrabber {
public:
    explicit FrameGrabber(const QString &path);
    ~FrameGrabber();

    FrameGrabber(const FrameGrabber &) = delete;
    FrameGrabber &operator=(const FrameGrabber &) = delete;

    // The last keyframe at or before a time of the player; the first one for a time before it. The picture is turned
    // as the player shows it and fits a square of the size; null when the file cannot be read or decoded.
    VideoFrame grab(double seconds, int size);

private:
    struct Private;

    std::unique_ptr<Private> d;
};

} // namespace svc
