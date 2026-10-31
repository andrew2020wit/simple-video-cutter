#pragma once

#include <functional>
#include <optional>

namespace svc {

// Times closer than this are one moment. It absorbs the rounding of times passed between mpv and FFmpeg and is well
// below the distance between two frames.
inline constexpr double timeTolerance = 0.0005;

// The keyframes around a time, in seconds: the last one at or before it and the first one after it.
struct KeyframeNeighbours {
    std::optional<double> before;
    std::optional<double> after;
};

using KeyframeLookup = std::function<KeyframeNeighbours(double seconds)>;

struct VideoRange {
    double firstKeyframe = 0;
    double end = 0;
};

// The fragment: both ends lie on keyframes, the end may also be the end of the video.
struct Markers {
    double start = 0;
    double end = 0;
};

bool sameTime(double first, double second);

// Keyframe nearest to the position; the earlier one at an equal distance (F-12).
std::optional<double> nearestKeyframe(double position, std::optional<double> before, std::optional<double> after);

// Initial state of the markers (F-13).
Markers initialMarkers(const VideoRange &video);

// Marker moves (F-10, F-11) with the rules for crossing markers (F-15) and markers on one keyframe (F-30).
Markers placeStart(Markers markers, const VideoRange &video, double position, const KeyframeLookup &lookup);
Markers placeEnd(Markers markers, const VideoRange &video, double position, const KeyframeLookup &lookup);

bool isWholeVideo(const Markers &markers, const VideoRange &video);

} // namespace svc
