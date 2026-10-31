#include "FragmentNaming.h"

#include <QDir>
#include <QFileInfo>

namespace svc {

QString fragmentPath(const QString &sourcePath) {
    const QFileInfo source(sourcePath);
    const QDir folder = source.dir();
    const QString suffix = source.suffix().isEmpty() ? QString() : u'.' + source.suffix();

    for (int number = 1;; ++number) {
        const QString name = QStringLiteral("%1-%2%3").arg(source.completeBaseName()).arg(number).arg(suffix);

        if (!folder.exists(name)) {
            return folder.filePath(name);
        }
    }
}

} // namespace svc
