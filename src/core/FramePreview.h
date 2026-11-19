#pragma once

#include <QList>

namespace svc {

// The time of the picture over the timeline (F-32) for a time of the player under the mouse. The keyframes are those
// found so far (F-31), in order from the start of the video. Where one of them is known to be the last at or before the
// time, it is the result; before the first keyframe, the first one. After the last of them the next keyframe may not be
// found yet: the time is rounded down to a step of 1/400 of the video, at least 1 s, which bounds the decoding work,
// but not below that last keyframe.
double framePreviewTime(const QList<double> &keyframes, double duration, double seconds);

} // namespace svc
