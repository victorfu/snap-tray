#pragma once

#include <QString>

namespace SnapTray::Sync {

inline constexpr int kMaxFileSafeNameLength = 40;
inline constexpr int kMaxNumberedFileNames = 999;

// A sender's name made safe for a file name: letters, digits, spaces, '-' and
// '_' are kept, anything else becomes '_'. Never empty.
QString fileSafeName(const QString& name);

// "<folder>/<base>.<suffix>", or "<base> (n).<suffix>" for the first n that is
// free. Falls back to a random tag rather than reusing an existing name, and
// returns an empty string only if no free name can be found.
QString uniqueFilePath(const QString& folder, const QString& base, const QString& suffix);

} // namespace SnapTray::Sync
