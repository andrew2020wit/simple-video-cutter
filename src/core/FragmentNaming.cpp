#include "FragmentNaming.h"

#include <QDir>
#include <QFileInfo>

namespace svc {

QString fragmentPath(const QString &sourcePath) {
    const QFileInfo source(sourcePath);
    const QDir folder = source.dir();
    const QString suffix = source.suffix().isEmpty() ? QString() : u'.' + source.suffix();

    for (int number = 1;; ++number) {
        // No QString::arg: a file name can contain "%2".
        const QString name = source.completeBaseName() + u'-' + QString::number(number) + suffix;

        if (!folder.exists(name)) {
            return folder.filePath(name);
        }
    }
}

} // namespace svc
