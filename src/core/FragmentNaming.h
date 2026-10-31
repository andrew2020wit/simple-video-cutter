#pragma once

#include <QString>

namespace svc {

// Path of the next fragment of a video: <name>-<number>.<extension> in the same folder, with the smallest number
// that is still free (F-24 - F-26).
QString fragmentPath(const QString &sourcePath);

} // namespace svc
