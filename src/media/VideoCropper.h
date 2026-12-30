#pragma once

#include "CropArea.h"

#include <QString>

#include <functional>
#include <memory>

struct AVFormatContext;
struct AVPacket;
struct AVStream;

namespace svc {

// Decodes the packets of a video stream, cuts the area out of each picture and encodes it again (F-41, F-42). The
// methods return an error message for the user, empty on success.
class VideoCropper {
public:
    // Takes an encoded packet, with times in the time base of the input stream.
    using PacketSink = std::function<QString(AVPacket *packet)>;

    VideoCropper();
    ~VideoCropper();

    VideoCropper(const VideoCropper &) = delete;
    VideoCropper &operator=(const VideoCropper &) = delete;

    // Opens the decoder of the stream and an encoder whose codec the muxer accepts. The start of the fragment is on the
    // time line of the packets: it is the time of a first picture that has none.
    QString open(AVFormatContext *input, int streamIndex, const CropArea &area, double start,
                 const AVFormatContext *output);
    // Replaces the codec parameters that have been copied from the input stream by those of the encoder.
    QString describe(const AVStream *from, const AVFormatContext *output, AVStream *to) const;
    // The packets go in decoding order, from a keyframe.
    QString process(const AVPacket *packet, const PacketSink &sink);
    // Encodes the pictures that the decoder and the encoder still hold.
    QString finish(const PacketSink &sink);

private:
    struct Private;

    std::unique_ptr<Private> d;
};

} // namespace svc
