#include "KeyframeFinder.h"

#include "MediaInput.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
}

#include <QObject>

namespace svc {

struct KeyframeFinder::Private {
    InputContext input;
    int videoStream = -1;
    AVPacket *packet = nullptr;

    ~Private() {
        av_packet_free(&packet);
    }
};

KeyframeFinder::KeyframeFinder(std::unique_ptr<Private> data) : d(std::move(data)) {
}

KeyframeFinder::~KeyframeFinder() = default;

std::unique_ptr<KeyframeFinder> KeyframeFinder::open(const QString &path, QString *error) {
    auto data = std::make_unique<Private>();
    data->input = openInput(path, nullptr, error);

    if (!data->input) {
        return {};
    }

    data->videoStream = mainVideoStream(data->input.get());

    if (data->videoStream < 0) {
        *error = QObject::tr("The file has no video stream.");

        return {};
    }

    for (unsigned int i = 0; i < data->input->nb_streams; ++i) {
        if (int(i) != data->videoStream) {
            data->input->streams[i]->discard = AVDISCARD_ALL;
        }
    }

    data->packet = av_packet_alloc();

    return std::unique_ptr<KeyframeFinder>(new KeyframeFinder(std::move(data)));
}

bool KeyframeFinder::hasSeekIndex() const {
    return (d->input->iformat->flags & AVFMT_TS_DISCONT) == 0;
}

int KeyframeFinder::audioTrackCount() const {
    int count = 0;

    for (unsigned int i = 0; i < d->input->nb_streams; ++i) {
        count += d->input->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO ? 1 : 0;
    }

    return count;
}

KeyframeNeighbours KeyframeFinder::neighbours(double seconds) {
    AVFormatContext *input = d->input.get();
    const AVStream *stream = input->streams[d->videoStream];
    const double offset = fileStartSeconds(input);
    const double target = seconds + offset;

    for (double window = 0;; window = window == 0 ? firstSearchWindow : window * 2) {
        const double seekTime = target - window;

        if (!seekBackward(input, d->videoStream, seekTime)) {
            return {};
        }

        int keyframesToSkip = keyframesBeforeTimesSettle(input, seekTime);
        KeyframeNeighbours found;

        while (!found.after && av_read_frame(input, d->packet) >= 0) {
            const bool isVideo = d->packet->stream_index == d->videoStream;
            const bool isKey = (d->packet->flags & AV_PKT_FLAG_KEY) != 0;
            const std::optional<double> time = keyframeSeconds(input, d->packet, stream);
            av_packet_unref(d->packet);

            if (!isVideo || !isKey || !time) {
                continue;
            }

            if (keyframesToSkip > 0) {
                --keyframesToSkip;

                continue;
            }

            if (*time <= target + timeTolerance) {
                found.before = *time - offset;
            } else {
                found.after = *time - offset;
            }
        }

        // Nothing before the time: the index point was after it, or it really is before the first keyframe.
        if (found.before || seekTime < offset) {
            return found;
        }
    }
}

} // namespace svc
