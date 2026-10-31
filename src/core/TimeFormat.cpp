#include "TimeFormat.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace svc {

QString formatTime(double seconds) {
    const auto total = static_cast<std::int64_t>(std::llround(std::max(0.0, seconds) * 1000));
    const qlonglong hours = total / 3600000;
    const QString minutesAndSeconds = QStringLiteral("%1:%2.%3")
                                          .arg(total / 60000 % 60, 2, 10, QLatin1Char('0'))
                                          .arg(total / 1000 % 60, 2, 10, QLatin1Char('0'))
                                          .arg(total % 1000, 3, 10, QLatin1Char('0'));

    return hours > 0 ? QStringLiteral("%1:%2").arg(hours).arg(minutesAndSeconds) : minutesAndSeconds;
}

} // namespace svc
