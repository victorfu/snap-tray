#include "AutoLaunchManager.h"

#include "settings/AutoLaunchSettingsManager.h"
#include "settings/AutoLaunchSyncPolicy.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTextStream>

#include <optional>
#include <utility>

namespace {

QString desktopFilePath()
{
    const QString configDir = QStandardPaths::writableLocation(QStandardPaths::ConfigLocation);
    return QDir(configDir).filePath(QStringLiteral("autostart/SnapTray.desktop"));
}

QString currentExecutablePath()
{
    const QString appImagePath = qEnvironmentVariable("APPIMAGE").trimmed();
    return appImagePath.isEmpty()
        ? QCoreApplication::applicationFilePath()
        : appImagePath;
}

QString desktopExecQuotedArgument(const QString& value)
{
    QString escaped = value;
    escaped.replace('%', QStringLiteral("%%"));
    escaped.replace('\\', QStringLiteral("\\\\"));
    escaped.replace('"', QStringLiteral("\\\""));
    escaped.replace('`', QStringLiteral("\\`"));
    escaped.replace('$', QStringLiteral("\\$"));

    // Desktop-entry string escaping is decoded before Exec argument quoting.
    escaped.replace('\\', QStringLiteral("\\\\"));
    escaped.replace('\n', QStringLiteral("\\n"));
    escaped.replace('\r', QStringLiteral("\\r"));
    escaped.replace('\t', QStringLiteral("\\t"));
    return QStringLiteral("\"%1\"").arg(escaped);
}

QString desktopExecCommand()
{
    // GIO checks the executable before expanding %%, so a percent-containing
    // path cannot be argv[0]. Keep the shell program fixed and pass the path as
    // a positional argument: its contents are never evaluated as shell code.
    return QStringLiteral("/bin/sh -c %1 snaptray %2 --minimized")
        .arg(desktopExecQuotedArgument(QStringLiteral("exec \"$@\"")),
             desktopExecQuotedArgument(currentExecutablePath()));
}

SnapTray::AutoLaunchSyncState startupEntryState()
{
    QFile file(desktopFilePath());
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return SnapTray::AutoLaunchSyncState::Disabled;
    }

    using State = SnapTray::AutoLaunchSyncState;
    State state = State::EnabledCurrentLegacy;
    bool inEntry = false;
    QTextStream in(&file);
    while (!in.atEnd()) {
        const QString line = in.readLine().trimmed();
        if (line.startsWith('[')) {
            inEntry = line == QStringLiteral("[Desktop Entry]");
            continue;
        }
        const auto separator = line.indexOf('=');
        if (!inEntry || separator < 0) continue;
        const auto key = line.left(separator).trimmed();
        const auto value = line.mid(separator + 1).trimmed();
        if ((key == QStringLiteral("Hidden") && value == QStringLiteral("true"))
            || (key == QStringLiteral("X-GNOME-Autostart-enabled") && value == QStringLiteral("false"))) {
            // Startup sync leaves this state alone. Only an explicit change in
            // Settings rewrites the entry and clears the override.
            return State::EnabledOther;
        }
        if (key == QStringLiteral("Exec") && value == desktopExecCommand())
            state = State::EnabledCurrentCanonical;
    }
    return state;
}

} // namespace

bool AutoLaunchManager::isEnabled()
{
    const auto state = startupEntryState();
    return state == SnapTray::AutoLaunchSyncState::EnabledCurrentCanonical
        || state == SnapTray::AutoLaunchSyncState::EnabledCurrentLegacy;
}

bool AutoLaunchManager::setEnabled(bool enabled)
{
    const QString path = desktopFilePath();
    if (!enabled) {
        return !QFileInfo::exists(path) || QFile::remove(path);
    }

    if (!QDir().mkpath(QFileInfo(path).absolutePath())) {
        return false;
    }

    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        return false;
    }

    QTextStream out(&file);
    out << "[Desktop Entry]\n";
    out << "Type=Application\n";
    out << "Name=SnapTray\n";
    out << "Exec=" << desktopExecCommand() << "\n";
    out << "Icon=snaptray\n";
    out << "Terminal=false\n";
    out << "Categories=Utility;Graphics;\n";
    out.flush();
    return out.status() == QTextStream::Ok && file.flush() && file.commit();
}

bool AutoLaunchManager::syncWithPreference()
{
    // The desktop entry is authoritative: desktop settings can turn it off and
    // on again, so a cached preference must never remove or recreate it.
    const SnapTray::AutoLaunchSyncPlan plan =
        SnapTray::buildAutoLaunchStartupSyncPlan(std::nullopt, startupEntryState());
    if (plan.shouldApplyChange) {
        (void)setEnabled(plan.targetEnabled);
    }

    const bool enabled = isEnabled();
    AutoLaunchSettingsManager::instance().savePreferredEnabled(enabled);
    return enabled;
}

void AutoLaunchManager::queryStatus(StatusCallback callback)
{
    if (callback) {
        callback({isEnabled() ? AutoLaunchState::Enabled : AutoLaunchState::Disabled, {}});
    }
}

void AutoLaunchManager::setEnabledAsync(bool enabled, StatusCallback callback)
{
    if (!callback) {
        return;
    }

    if (!setEnabled(enabled)) {
        callback({
            isEnabled() ? AutoLaunchState::Enabled : AutoLaunchState::Disabled,
            QStringLiteral("Failed to update the Linux autostart entry.")
        });
        return;
    }

    queryStatus(std::move(callback));
}
