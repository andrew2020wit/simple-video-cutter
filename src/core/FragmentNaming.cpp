#include "FragmentNaming.h"

#include <QDir>
#include <QFileInfo>

namespace svc {

namespace {

// No QString::arg: a file name can contain "%2".
QString numberedName(const QFileInfo &source, int number) {
    return source.completeBaseName() + u'-' + QString::number(number);
}

} // namespace

QString fragmentPath(const QString &sourcePath) {
    const QFileInfo source(sourcePath);
    const QDir folder = source.dir();
    const QString suffix = source.suffix().isEmpty() ? QString() : u'.' + source.suffix();

    for (int number = 1;; ++number) {
        const QString name = numberedName(source, number) + suffix;

        if (!folder.exists(name)) {
            return folder.filePath(name);
        }
    }
}

QStringList audioPaths(const QString &sourcePath, const QStringList &extensions) {
    const QFileInfo source(sourcePath);
    const QDir folder = source.dir();

    for (int number = 1;; ++number) {
        QStringList paths;
        bool isFree = true;

        for (qsizetype track = 0; track < extensions.size(); ++track) {
            QString name = numberedName(source, number);

            if (extensions.size() > 1) {
                name += u"-track" + QString::number(track + 1);
            }

            name += u'.' + extensions[track];
            isFree = isFree && !folder.exists(name);
            paths.append(folder.filePath(name));
        }

        if (isFree) {
            return paths;
        }
    }
}

} // namespace svc
