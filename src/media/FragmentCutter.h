#pragma once

#include "CropArea.h"

#include <QString>

#include <atomic>
#include <functional>
#include <optional>

namespace svc {

struct CutRequest {
    QString sourcePath;
    QString targetPath;
    // Keyframe times of the player.
    double start = 0;
    // Empty: up to the end of the video.
    std::optional<double> end;
    // Empty: the whole picture, without re-encoding.
    std::optional<CropArea> area = std::nullopt;
};

enum class CutOutcome {
    Done,
    Cancelled,
    Failed,
};

struct CutResult {
    CutOutcome outcome = CutOutcome::Failed;
    QString error;
};

// Copies the fragment to the target without re-encoding (P-02, F-22 - F-27); with an area of the picture, only the main
// video stream is encoded again (F-41, F-42). Runs in the calling thread and can be
// cancelled from another one. The data goes to a temporary file next to the target, which gets the target's name only
// at the end (F-18). Progress is reported in percent, each value once.
CutResult cutFragment(const CutRequest &request, const std::atomic_bool &cancel,
                      const std::function<void(int percent)> &progress);

} // namespace svc
