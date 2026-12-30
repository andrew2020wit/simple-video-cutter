#include "CropArea.h"

#include <algorithm>
#include <cmath>

namespace svc {

namespace {

// Absorbs the rounding of the fractions.
constexpr double tolerance = 1e-6;

struct Span {
    int start;
    int length;
};

Span pixels(double start, double length, int size, int step) {
    const int steps = std::max(size / step, 1);
    const auto toSteps = [&](double fraction) { return int(std::lround(fraction * size / step)); };
    const int first = std::clamp(toSteps(start), 0, steps - 1);
    const int last = std::clamp(toSteps(start + length), first + 1, steps);

    return {first * step, (last - first) * step};
}

} // namespace

bool isUsableArea(const CropArea &area, int displayWidth, int displayHeight) {
    return area.x >= -tolerance && area.y >= -tolerance && area.x + area.width <= 1 + tolerance &&
           area.y + area.height <= 1 + tolerance && area.width * displayWidth >= minimumCropSize - tolerance &&
           area.height * displayHeight >= minimumCropSize - tolerance;
}

PixelArea storedArea(const CropArea &area, int width, int height, int rotation, int stepX, int stepY) {
    CropArea stored = area;

    switch (rotation) {
    case 90:
        stored = {area.y, 1 - area.x - area.width, area.height, area.width};

        break;
    case 180:
        stored = {1 - area.x - area.width, 1 - area.y - area.height, area.width, area.height};

        break;
    case 270:
        stored = {1 - area.y - area.height, area.x, area.height, area.width};

        break;
    default:
        break;
    }

    const Span columns = pixels(stored.x, stored.width, width, stepX);
    const Span rows = pixels(stored.y, stored.height, height, stepY);

    return {columns.start, rows.start, columns.length, rows.length};
}

} // namespace svc
