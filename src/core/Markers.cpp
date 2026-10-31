#include "Markers.h"

#include <cmath>

namespace svc {

bool sameTime(double first, double second) {
    return std::abs(first - second) <= timeTolerance;
}

std::optional<double> nearestKeyframe(double position, std::optional<double> before, std::optional<double> after) {
    if (!before || !after) {
        return before ? before : after;
    }

    return position - *before <= *after - position ? before : after;
}

Markers initialMarkers(const VideoRange &video) {
    return {video.firstKeyframe, video.end};
}

Markers placeStart(Markers markers, const VideoRange &video, double position, const KeyframeLookup &lookup) {
    const KeyframeNeighbours around = lookup(position);
    const std::optional<double> keyframe = nearestKeyframe(position, around.before, around.after);

    if (!keyframe) {
        return markers;
    }

    markers.start = *keyframe;

    if (markers.start > markers.end) {
        markers.end = video.end;
    }

    if (sameTime(markers.start, markers.end)) {
        markers.start = lookup(markers.end - 2 * timeTolerance).before.value_or(video.firstKeyframe);
    }

    return markers;
}

Markers placeEnd(Markers markers, const VideoRange &video, double position, const KeyframeLookup &lookup) {
    const KeyframeNeighbours around = lookup(position);

    markers.end = nearestKeyframe(position, around.before, around.after.value_or(video.end)).value_or(video.end);

    if (markers.end < markers.start) {
        markers.start = video.firstKeyframe;
    }

    if (sameTime(markers.start, markers.end)) {
        markers.end = lookup(markers.start).after.value_or(video.end);
    }

    return markers;
}

bool isWholeVideo(const Markers &markers, const VideoRange &video) {
    return sameTime(markers.start, video.firstKeyframe) && sameTime(markers.end, video.end);
}

} // namespace svc
