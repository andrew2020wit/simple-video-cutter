#pragma once

namespace svc {

// A rectangle of the picture as the player shows it, in fractions of its width and height: independent of the size of
// the window, of the shape of the pixels and of the size of the picture in the file (F-40).
struct CropArea {
    double x = 0;
    double y = 0;
    double width = 0;
    double height = 0;
};

struct PixelArea {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
};

// The shorter side of an area is at least this long: encoders do not take much smaller pictures.
inline constexpr int minimumCropSize = 32;

// Whether the area lies in the picture and is not too small, for a picture shown with this size.
bool isUsableArea(const CropArea &area, int displayWidth, int displayHeight);

// The area in the picture as it is stored, before it is turned clockwise by the angle (0, 90, 180 or 270 degrees) for
// display. The edges go to the nearest multiple of the steps, as the colour of a video usually covers 2 x 2 pixels.
PixelArea storedArea(const CropArea &area, int width, int height, int rotation, int stepX, int stepY);

} // namespace svc
