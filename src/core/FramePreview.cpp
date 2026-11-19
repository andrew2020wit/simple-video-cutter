#include "FramePreview.h"

#include "Markers.h"

#include <algorithm>
#include <cmath>

namespace svc {

namespace {

constexpr double stepsPerVideo = 400;
constexpr double minimumStep = 1;

} // namespace

double framePreviewTime(const QList<double> &keyframes, double duration, double seconds) {
    const auto after = std::upper_bound(keyframes.begin(), keyframes.end(), seconds + timeTolerance);

    if (after != keyframes.end()) {
        return after == keyframes.begin() ? keyframes.front() : *(after - 1);
    }

    const double step = std::max(minimumStep, duration / stepsPerVideo);
    const double rounded = std::floor(seconds / step) * step;

    return keyframes.isEmpty() ? rounded : std::max(rounded, keyframes.back());
}

} // namespace svc
