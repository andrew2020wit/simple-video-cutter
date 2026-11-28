#pragma once

#include "FragmentCutter.h"

#include <QString>
#include <QStringList>

#include <atomic>
#include <functional>
#include <optional>

namespace svc {

struct AudioExportRequest {
    QString sourcePath;
    // Times of the player. Empty: from the start of the file, up to its end (F-35).
    std::optional<double> start;
    std::optional<double> end;
    // The time of the frame shown in the window, for the picture of the files when the video has no cover art (F-39).
    // Empty: no frame.
    std::optional<double> frameTime;
};

struct AudioExportResult {
    CutOutcome outcome = CutOutcome::Failed;
    QString error;
    // The files written, in the order of the audio tracks.
    QStringList paths;
};

// Saves each audio track of the fragment to its own audio file next to the source, without re-encoding (F-34 - F-38).
// Runs in the calling thread and can be cancelled from another one. The files get their names only when all of them
// have been written. Progress is reported in percent, each value once.
AudioExportResult exportAudio(const AudioExportRequest &request, const std::atomic_bool &cancel,
                              const std::function<void(int percent)> &progress);

} // namespace svc
