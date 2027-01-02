#pragma once

#include <QObject>
#include <QPointer>
#include <QString>

#ifdef Q_OS_MACOS
#include "platform/MacDockPresence.h"

#include <optional>
#endif

class QEvent;
class QQuickView;

namespace SnapTray {
class SettingsBackend;

class QmlSettingsWindow : public QObject {
    Q_OBJECT
public:
    explicit QmlSettingsWindow(QObject* parent = nullptr);
    ~QmlSettingsWindow();

    void checkForUpdates();
    void show();
    // Shows the window on the page with this key (see SettingsWindow.qml pageKeys).
    void showPage(const QString& pageKey);
    void raise();
    void activateWindow();
    bool isVisible() const;

signals:
    void dismissed();
    void postCaptureCardDisabled();
    void libraryPolicyChanged();
    void ocrLanguagesChanged(const QStringList& languages);

private:
    void ensureView();
    void refreshExternalSettings();
    void syncCursorSurface();
    bool eventFilter(QObject* watched, QEvent* event) override;

    QPointer<QQuickView> m_view;
    SettingsBackend* m_backend = nullptr;
    QString m_cursorSurfaceId;
    QString m_cursorOwnerId;
#ifdef Q_OS_MACOS
    std::optional<DockPresenceClaim> m_dockPresence;
#endif
};
} // namespace SnapTray
