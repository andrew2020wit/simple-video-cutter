#pragma once

#include "Markers.h"

#include <QString>

#include <memory>

namespace svc {

// Finds keyframes of the main video stream of a file. Not thread-safe: one call at a time.
class KeyframeFinder {
public:
    // Null with an error text when the file cannot be read or has no video stream (F-03).
    static std::unique_ptr<KeyframeFinder> open(const QString &path, QString *error);

    ~KeyframeFinder();

    // Keyframes around a time of the player. Container indexes do not always list every keyframe, so the neighbours
    // are found by seeking to an indexed point and reading the flags of the packets; nothing is decoded.
    KeyframeNeighbours neighbours(double seconds);

    // Containers such as MPEG-TS have no index: a seek to a time can land just past the keyframe at that time.
    bool hasSeekIndex() const;

    // The audio export needs at least one (F-34).
    int audioTrackCount() const;

private:
    struct Private;

    explicit KeyframeFinder(std::unique_ptr<Private> data);

    std::unique_ptr<Private> d;
};

} // namespace svc
