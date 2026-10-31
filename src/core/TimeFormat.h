#pragma once

#include <QString>

namespace svc {

// "MM:SS.mmm", or "H:MM:SS.mmm" from one hour on. Milliseconds tell neighbouring keyframes apart.
QString formatTime(double seconds);

} // namespace svc
