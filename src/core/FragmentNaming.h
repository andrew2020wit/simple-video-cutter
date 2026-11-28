#pragma once

#include <QString>
#include <QStringList>

namespace svc {

// Path of the next fragment of a video: <name>-<number>.<extension> in the same folder, with the smallest number
// that is still free (F-24 - F-26).
QString fragmentPath(const QString &sourcePath);

// Paths of the files of the next audio export of a video, one for each audio track with the extension given for it,
// without a dot: <name>-<number>.<extension> in the same folder, and with several tracks
// <name>-<number>-track<track>.<extension>. The number is the smallest one for which none of the files exists (F-37).
QStringList audioPaths(const QString &sourcePath, const QStringList &extensions);

} // namespace svc
