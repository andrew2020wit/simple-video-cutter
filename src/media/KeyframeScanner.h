#pragma once

#include <QString>

#include <atomic>
#include <functional>
#include <vector>

namespace svc {

// Finds all keyframes of the main video stream, in times of the player and in increasing order (F-31). It reads
// through the whole file, so it runs in a background thread; the keyframes come in batches as the reading goes on. A
// file that cannot be read gives no keyframes.
void scanKeyframes(const QString &path, const std::atomic_bool &cancel,
                   const std::function<void(const std::vector<double> &keyframes)> &found);

} // namespace svc
