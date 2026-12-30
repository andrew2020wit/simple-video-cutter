#pragma once

#include <QString>

#include <atomic>
#include <memory>
#include <optional>

struct AVFormatContext;
struct AVPacket;
struct AVStream;

namespace svc {

struct InputDeleter {
    void operator()(AVFormatContext *context) const;
};

using InputContext = std::unique_ptr<AVFormatContext, InputDeleter>;

QString ffmpegError(int code);

// Opens a file and reads its stream information. A set cancel flag interrupts reading.
InputContext openInput(const QString &path, const std::atomic_bool *cancel, QString *error);

// Index of the stream that defines the keyframes, -1 without a video stream. Cover art does not count.
int mainVideoStream(const AVFormatContext *context);

// The clockwise turn of the picture, as the player shows it: 0, 90, 180 or 270 degrees.
int displayRotation(const AVStream *stream);

// Times in this library are the times of the player: mpv counts from the start time of the file, which is not 0 in
// some containers (MPEG-TS). Add this to get the time of the packets.
double fileStartSeconds(const AVFormatContext *context);

// Time of a packet in seconds on the time line of the packets; decoding time when it has no presentation time.
std::optional<double> packetSeconds(const AVPacket *packet, const AVStream *stream);

// The same for a keyframe. In MPEG-PS the first keyframe of a file can have no time after a seek back to the start;
// other keyframes without a time are skipped as those just after a seek (keyframesBeforeTimesSettle).
std::optional<double> keyframeSeconds(const AVFormatContext *context, const AVPacket *packet, const AVStream *stream);

// First step back when a seek gives no keyframe before a time; it doubles until one is found.
inline constexpr double firstSearchWindow = 10;

// Keyframes to skip after a seek to a time on the time line of the packets, before times of packets can be trusted. In
// MPEG-PS most packets have no time of their own: FFmpeg derives it, and just after a seek it gets it wrong even for a
// keyframe, and decoding times go back. Reading from the start of the file has no such problem.
int keyframesBeforeTimesSettle(const AVFormatContext *context, double seekTime);

// Seeks to the last point of the stream index at or before the time, or to the start of the file. That point is not
// always a keyframe: MPEG-TS has no index, and a seek there lands anywhere near the time.
bool seekBackward(AVFormatContext *context, int streamIndex, double seconds);

// Seeks to a place from which reading meets the last keyframe at or before the time.
bool seekToKeyframeBefore(AVFormatContext *context, int streamIndex, double seconds);

} // namespace svc
