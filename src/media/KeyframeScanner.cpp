#include "KeyframeScanner.h"

#include "MediaInput.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
}

#include <QElapsedTimer>

#include <memory>

namespace svc {

namespace {

constexpr int batchIntervalInMilliseconds = 200;

} // namespace

void scanKeyframes(const QString &path, const std::atomic_bool &cancel,
                   const std::function<void(const std::vector<double> &)> &found) {
    QString error;
    const InputContext input = openInput(path, &cancel, &error);

    if (!input) {
        return;
    }

    const int videoStream = mainVideoStream(input.get());

    if (videoStream < 0) {
        return;
    }

    // AVDISCARD_NONKEY on the video stream would skip most of the reading, but the MP4 demuxer then gets the
    // presentation time of keyframes wrong by a few frames.
    for (unsigned int i = 0; i < input->nb_streams; ++i) {
        if (int(i) != videoStream) {
            input->streams[i]->discard = AVDISCARD_ALL;
        }
    }

    const AVStream *stream = input->streams[videoStream];
    const double offset = fileStartSeconds(input.get());
    std::unique_ptr<AVPacket, void (*)(AVPacket *)> packetHolder(av_packet_alloc(), [](AVPacket *packet) {
        av_packet_free(&packet);
    });
    AVPacket *packet = packetHolder.get();
    std::vector<double> batch;
    QElapsedTimer sinceLastBatch;
    sinceLastBatch.start();

    while (!cancel && av_read_frame(input.get(), packet) >= 0) {
        if (packet->stream_index == videoStream && (packet->flags & AV_PKT_FLAG_KEY) != 0) {
            if (const std::optional<double> time = packetSeconds(packet, stream)) {
                batch.push_back(*time - offset);
            }
        }

        av_packet_unref(packet);

        if (!batch.empty() && sinceLastBatch.elapsed() >= batchIntervalInMilliseconds) {
            found(batch);
            batch.clear();
            sinceLastBatch.restart();
        }
    }

    if (!batch.empty() && !cancel) {
        found(batch);
    }
}

} // namespace svc
