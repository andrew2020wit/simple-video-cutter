#pragma once

#include <QByteArray>
#include <QString>

#include <atomic>
#include <optional>

struct AVFormatContext;

namespace svc {

struct VideoFrame;

// The picture of the audio files of an export (F-39): JPEG or PNG data.
struct CoverPicture {
    bool isPng = false;
    int width = 0;
    int height = 0;
    QByteArray data;

    bool isNull() const {
        return data.isEmpty();
    }

    const char *mimeType() const;

    // The FLAC METADATA_BLOCK_PICTURE of a front cover, which Ogg keeps in a comment, encoded in base64.
    QByteArray flacPictureBlock() const;
};

// The longer side of a frame made into a picture is at most this long.
inline constexpr int coverFrameSize = 1920;

// The cover art of the video when it is JPEG or PNG; otherwise the frame the player shows at a time of the player, as
// JPEG. Null without a time and without cover art, or when the frame cannot be decoded; decoding stops when the flag
// is set.
CoverPicture coverPicture(const AVFormatContext *input, const QString &path, std::optional<double> frameTime,
                          const std::atomic_bool &cancel);

// JPEG data of a picture; empty on an error.
QByteArray encodeJpeg(const VideoFrame &picture);

} // namespace svc
