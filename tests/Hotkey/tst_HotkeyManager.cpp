/**
 * @file tst_HotkeyManager.cpp
 * @brief Unit tests for HotkeyManager singleton class.
 *
 * Tests HotkeyManager functionality including:
 * - Singleton pattern and initialization
 * - Configuration retrieval by action
 * - Hotkey update and persistence
 * - Conflict detection between hotkeys
 * - Reset to defaults functionality
 * - Backward compatibility with existing settings
 */

#include <QtTest>
#include <QSettings>
#include <QSignalSpy>
#include <QHotkey>
#include "hotkey/HotkeyManager.h"
#include "hotkey/HotkeyTypes.h"
#include "settings/Settings.h"
#include "PlatformFeatures.h"

#ifdef Q_OS_LINUX
#include <QAbstractEventDispatcher>
#include <QGuiApplication>
#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <xcb/xcb.h>
#undef None // Xlib macro, also an enumerator below.
#endif

class tst_HotkeyManager : public QObject
{
    Q_OBJECT

private slots:
    void testSessionShortcutLifetime();
#ifdef Q_OS_LINUX
    void testX11HotkeyAfterAnotherKeyInSameMillisecond();
#endif
    void init();
    void cleanup();

    void testInitialize_EmitsInitializationCompleted();
    void testInitialize_PersistedConflictKeepsPreferredOwnerActive();

    // Config retrieval tests
    void testGetConfig_AllActionsExist();
    void testGetConfig_HasCorrectDefaults();
    void testGetConfig_CategoryAssignment();

    // Config list tests
    void testGetAllConfigs_ReturnsAllHotkeys();
    void testGetConfigsByCategory_FilterCorrectly();

    // Update tests
    void testUpdateHotkey_EmitsSignals();
    void testUpdateHotkey_ClearsHotkey();
    void testQuickOCRShortcut();
    void testUpdateHotkey_DisabledRollbackStatus();
    void testUpdateHotkey_ConflictPersistsDesiredSequence();
    void testUpdateHotkey_ReleasesPersistedConflictForOtherAction();
    void testUpdateHotkey_ReleasesPersistedConflictForOtherAction_data();

    // Conflict detection tests
    void testHasConflict_NoConflict();
    void testHasConflict_DetectsConflict();
    void testHasConflict_ExcludesSelf();
    void testHasConflict_TreatsWindowsNativePrintAndPrintAsSameShortcut();

    // System-reserved shortcuts (#425)
    void testUpdateHotkey_SystemReservedShortcut();
    void testUpdateHotkey_SystemReservedShortcut_data();
    void testInitialize_PersistedSystemReservedShortcutFails();
    void resumeRechecksRegistration()
    {
        using namespace SnapTray;
        manager().shutdown();
        clearAllTestSettings();
        manager().m_registerHotkeyOverride = [](HotkeyAction, const QString&) { return true; };
        manager().initialize();
        constexpr auto action = HotkeyAction::PinFromImage;
        QVERIFY(manager().updateHotkey(action, QStringLiteral("Ctrl+Alt+1")));
        for (bool available : {false, true}) {
            manager().suspendRegistration();
            manager().m_registerHotkeyOverride = [available](HotkeyAction, const QString&) { return available; };
            QSignalSpy changed(&manager(), &HotkeyManager::registrationStatusChanged);
            manager().resumeRegistration();
            QCOMPARE(manager().getConfig(action).status, available ? HotkeyStatus::Registered : HotkeyStatus::Failed);
            QVERIFY(!changed.isEmpty());
        }
    }
    void testLegacyPageShortcut()
    {
        using namespace SnapTray;
        manager().shutdown();
        auto settings = getSettings();
        settings.setValue(kSettingsKeyRecordFullScreenHotkey, QStringLiteral("Ctrl+PageDown"));
        manager().m_registerHotkeyOverride = [](HotkeyAction, const QString&) { return true; };
        manager().initialize();
        const auto config = manager().getConfig(HotkeyAction::RecordFullScreen);
        QCOMPARE(QKeySequence(config.keySequence), QKeySequence(Qt::CTRL | Qt::Key_PageDown));
        QCOMPARE(settings.value(kSettingsKeyRecordFullScreenHotkey).toString(), config.keySequence);
    }

    // Reset tests
    void testResetToDefault_RestoresOriginal();
    void testResetAllToDefaults_RestoresAll();
    void testResetAllToDefaults_ReregistersRecoveredDefaultHotkey();

    // Format key sequence tests
    void testFormatKeySequence_StandardSequence();
    void testFormatKeySequence_EmptySequence();
    void testFormatKeySequence_NativeCode();
    void testPrintSequence_UsesWindowsSnapshotVirtualKey();

private:
    void clearAllTestSettings();
    QString registrationOrderKey(const char* key) const;

    SnapTray::HotkeyManager& manager() { return SnapTray::HotkeyManager::instance(); }
};

void tst_HotkeyManager::testSessionShortcutLifetime()
{
    manager().shutdown(); // The probe never initializes product hotkeys.
    QObject owner;
    QVERIFY(!SnapTray::HotkeyManager::registerSessionShortcut(QString(), &owner, [] {}));
    QVERIFY(!SnapTray::HotkeyManager::registerSessionShortcut(QStringLiteral("Ctrl+K, Ctrl+C"), &owner, [] {}));
    QVERIFY(!SnapTray::HotkeyManager::registerSessionShortcut(QStringLiteral("Ctrl+Alt+Shift+F11"), nullptr, [] {}));
    const auto keysBefore = SnapTray::getSettings().allKeys();
    const bool initialized = manager().isInitialized();
    int activations = 0;
    const QString sequence = QStringLiteral("Ctrl+Alt+Shift+F11");
    auto* shortcut = SnapTray::HotkeyManager::registerSessionShortcut(sequence, &owner, [&] { ++activations; });
    if (!shortcut) QSKIP("OS could not register the test session shortcut");
    QCOMPARE(shortcut->parent(), &owner);
    QVERIFY(QMetaObject::invokeMethod(shortcut, "activated", Qt::DirectConnection));
    QCOMPARE(activations, 1);
    QCOMPARE(manager().isInitialized(), initialized);
    QCOMPARE(SnapTray::getSettings().allKeys(), keysBefore);
    delete shortcut;
    // Re-registration proves destruction released the native shortcut.
    QVERIFY(SnapTray::HotkeyManager::registerSessionShortcut(sequence, &owner, [] {}));
}

#ifdef Q_OS_LINUX
// #531: only a release of the same key marks the next press as auto-repeat.
void tst_HotkeyManager::testX11HotkeyAfterAnotherKeyInSameMillisecond()
{
    auto* x11 = qGuiApp->nativeInterface<QNativeInterface::QX11Application>();
    if (!x11 || !x11->display()) QSKIP("Needs an X11 display");

    QObject owner;
    int activations = 0;
    if (!SnapTray::HotkeyManager::registerSessionShortcut(
            QStringLiteral("Ctrl+Shift+F9"), &owner, [&activations] { ++activations; })) {
        QSKIP("Another client owns the test shortcut");
    }

    const xcb_keycode_t hotkey = XKeysymToKeycode(x11->display(), XK_F9);
    const xcb_keycode_t escape = XKeysymToKeycode(x11->display(), XK_Escape);
    const auto send = [](uint8_t type, xcb_keycode_t key, uint16_t state, xcb_timestamp_t time) {
        xcb_key_press_event_t event{};
        event.response_type = type;
        event.detail = key;
        event.state = state;
        event.time = time;
        qintptr result = 0;
        QAbstractEventDispatcher::instance()->filterNativeEvent(
            QByteArrayLiteral("xcb_generic_event_t"), &event, &result);
    };
    constexpr uint16_t kModifiers = XCB_MOD_MASK_CONTROL | XCB_MOD_MASK_SHIFT;
    constexpr xcb_timestamp_t kTime = 1000;

    send(XCB_KEY_RELEASE, escape, 0, kTime);
    send(XCB_KEY_PRESS, hotkey, kModifiers, kTime);
    QTRY_COMPARE(activations, 1);

    // Auto-repeat of the hotkey itself is still one press.
    send(XCB_KEY_RELEASE, hotkey, kModifiers, kTime + 1);
    send(XCB_KEY_PRESS, hotkey, kModifiers, kTime + 1);
    QCoreApplication::processEvents();
    QCOMPARE(activations, 1);
}
#endif

void tst_HotkeyManager::init()
{
    clearAllTestSettings();
    manager().initialize();
}

void tst_HotkeyManager::cleanup()
{
    // Release native shortcuts. The next init reloads defaults without
    // persisting and re-registering every action during teardown.
    manager().m_registerHotkeyOverride = {};
    manager().shutdown();
}

void tst_HotkeyManager::clearAllTestSettings()
{
    // Batch the removals so QSettings flushes the test INI only once.
    auto settings = SnapTray::getSettings();
    for (const auto& hotkey : SnapTray::kDefaultHotkeys) {
        const auto key = QString::fromUtf8(hotkey.settingsKey);
        settings.remove(key);
        settings.remove(key + QString::fromLatin1(SnapTray::kSettingsKeyHotkeyEnabledSuffix));
        settings.remove(registrationOrderKey(hotkey.settingsKey));
    }
    settings.remove(QString::fromLatin1(SnapTray::kSettingsKeyHotkeyRegistrationCounter));
}

QString tst_HotkeyManager::registrationOrderKey(const char* key) const
{
    return QString::fromUtf8(key)
        + QString::fromLatin1(SnapTray::kSettingsKeyHotkeyRegistrationOrderSuffix);
}

// ============================================================================
// Singleton Tests
// ============================================================================

void tst_HotkeyManager::testInitialize_EmitsInitializationCompleted()
{
    manager().shutdown();

    QSignalSpy initializeSpy(&manager(), &SnapTray::HotkeyManager::initializationCompleted);
    QVERIFY(initializeSpy.isValid());

    manager().initialize();
    QCOMPARE(initializeSpy.count(), 1);

    const QList<QVariant> args = initializeSpy.takeFirst();
    QCOMPARE(args.size(), 1);
    QVERIFY(args.at(0).canConvert<QStringList>());

    // initialize() is idempotent and should not emit again when already initialized.
    manager().initialize();
    QCOMPARE(initializeSpy.count(), 0);
}

void tst_HotkeyManager::testInitialize_PersistedConflictKeepsPreferredOwnerActive()
{
    using namespace SnapTray;

    manager().shutdown();
    clearAllTestSettings();

    auto settings = getSettings();
    settings.setValue(kSettingsKeyHotkey, "Ctrl+Alt+1");
    settings.setValue(kSettingsKeyPinFromImageHotkey, "Ctrl+Alt+1");
    settings.setValue(registrationOrderKey(kSettingsKeyHotkey), 7);
    settings.setValue(QString::fromLatin1(kSettingsKeyHotkeyRegistrationCounter), 8);

    manager().initialize();

    QVERIFY(manager().m_hotkeys.contains(HotkeyAction::RegionCapture));
    QVERIFY(!manager().m_hotkeys.contains(HotkeyAction::PinFromImage));
    QCOMPARE(manager().getConfig(HotkeyAction::PinFromImage).status, HotkeyStatus::Failed);
}

// ============================================================================
// Config Retrieval Tests
// ============================================================================

void tst_HotkeyManager::testGetConfig_AllActionsExist()
{
    using namespace SnapTray;

    // Verify all expected actions have configs
    QVERIFY(!manager().getConfig(HotkeyAction::RegionCapture).displayName.isEmpty());
    QVERIFY(!manager().getConfig(HotkeyAction::ScreenCanvas).displayName.isEmpty());
    QVERIFY(!manager().getConfig(HotkeyAction::PasteFromClipboard).displayName.isEmpty());
    QVERIFY(!manager().getConfig(HotkeyAction::QuickPin).displayName.isEmpty());
    QVERIFY(!manager().getConfig(HotkeyAction::PinFromImage).displayName.isEmpty());
    QVERIFY(!manager().getConfig(HotkeyAction::HistoryWindow).displayName.isEmpty());
    QVERIFY(!manager().getConfig(HotkeyAction::TogglePinsVisibility).displayName.isEmpty());
    QVERIFY(!manager().getConfig(HotkeyAction::RecordFullScreen).displayName.isEmpty());
    QVERIFY(!manager().getConfig(HotkeyAction::PauseResumeRecording).displayName.isEmpty());
    QVERIFY(!manager().getConfig(HotkeyAction::ShowRecordingControls).displayName.isEmpty());
    QVERIFY(manager().getConfig(HotkeyAction::PauseResumeRecording).isOptional());
    QVERIFY(manager().getConfig(HotkeyAction::ShowRecordingControls).isOptional());
    QVERIFY(manager().getConfig(HotkeyAction::SendToDevice).isOptional());
    QVERIFY(manager().getConfig(HotkeyAction::PasteFromDevice).isOptional());
}

void tst_HotkeyManager::testGetConfig_HasCorrectDefaults()
{
    using namespace SnapTray;

    auto regionCaptureConfig = manager().getConfig(HotkeyAction::RegionCapture);
    QCOMPARE(regionCaptureConfig.defaultKeySequence, QString(kDefaultHotkey));

    auto screenCanvasConfig = manager().getConfig(HotkeyAction::ScreenCanvas);
    QCOMPARE(screenCanvasConfig.defaultKeySequence, QString(kDefaultScreenCanvasHotkey));
}

void tst_HotkeyManager::testGetConfig_CategoryAssignment()
{
    using namespace SnapTray;

    QCOMPARE(manager().getConfig(HotkeyAction::RegionCapture).category, HotkeyCategory::Capture);
    QCOMPARE(manager().getConfig(HotkeyAction::ScreenCanvas).category, HotkeyCategory::Canvas);
    QCOMPARE(manager().getConfig(HotkeyAction::PasteFromClipboard).category, HotkeyCategory::Clipboard);
    QCOMPARE(manager().getConfig(HotkeyAction::SendToDevice).category, HotkeyCategory::Clipboard);
    QCOMPARE(manager().getConfig(HotkeyAction::PasteFromDevice).category, HotkeyCategory::Clipboard);
    QCOMPARE(manager().getConfig(HotkeyAction::QuickPin).category, HotkeyCategory::Pin);
    QCOMPARE(manager().getConfig(HotkeyAction::PinFromImage).category, HotkeyCategory::Pin);
    QCOMPARE(manager().getConfig(HotkeyAction::HistoryWindow).category, HotkeyCategory::Pin);
    QCOMPARE(manager().getConfig(HotkeyAction::TogglePinsVisibility).category, HotkeyCategory::Pin);
    QCOMPARE(manager().getConfig(HotkeyAction::RecordFullScreen).category, HotkeyCategory::Recording);
    QCOMPARE(manager().getConfig(HotkeyAction::PauseResumeRecording).category, HotkeyCategory::Recording);
    QCOMPARE(manager().getConfig(HotkeyAction::ShowRecordingControls).category, HotkeyCategory::Recording);
}

// ============================================================================
// Config List Tests
// ============================================================================

void tst_HotkeyManager::testGetAllConfigs_ReturnsAllHotkeys()
{
    auto configs = manager().getAllConfigs();
    auto expected = static_cast<int>(SnapTray::kDefaultHotkeyCount);
#if defined(SNAPTRAY_WINDOWS_SCROLL_CANDIDATE) && !defined(QT_DEBUG) && !defined(SNAPTRAY_WINDOWS_LONGSHOT_BETA)
    // Compiling the controller alone must not register a saved Debug shortcut.
    --expected;
    QCOMPARE(manager().getConfig(SnapTray::HotkeyAction::ScrollCapture).action, SnapTray::HotkeyAction::None);
#endif
    QCOMPARE(configs.size(), expected);
}

void tst_HotkeyManager::testGetConfigsByCategory_FilterCorrectly()
{
    using namespace SnapTray;

    auto captureConfigs = manager().getConfigsByCategory(HotkeyCategory::Capture);
#if ((defined(Q_OS_MACOS) || defined(Q_OS_WIN)) && defined(QT_DEBUG)) || defined(SNAPTRAY_WINDOWS_LONGSHOT_BETA)
    QCOMPARE(captureConfigs.size(), 5);
    QCOMPARE(captureConfigs.at(3).action, HotkeyAction::ScrollCapture);
    QVERIFY(captureConfigs.at(3).isOptional());
#elif defined(Q_OS_MACOS) || defined(Q_OS_WIN)
    QCOMPARE(captureConfigs.size(), 4);
#else
    QCOMPARE(captureConfigs.size(), 3);
#endif
    QCOMPARE(captureConfigs.first().action, HotkeyAction::RegionCapture);
    QCOMPARE(captureConfigs.at(1).action, HotkeyAction::CaptureFullScreen);
    QVERIFY(captureConfigs.at(1).defaultKeySequence.isEmpty());
    QCOMPARE(captureConfigs.at(2).action, HotkeyAction::DelayedRegionCapture);
    QVERIFY(captureConfigs.at(2).defaultKeySequence.isEmpty());

    auto pinConfigs = manager().getConfigsByCategory(HotkeyCategory::Pin);
    QCOMPARE(pinConfigs.size(), 4);  // QuickPin, PinFromImage, HistoryWindow, TogglePinsVisibility

    auto clipboardConfigs = manager().getConfigsByCategory(HotkeyCategory::Clipboard);
    QCOMPARE(clipboardConfigs.size(), 3);
    QCOMPARE(clipboardConfigs.at(0).action, HotkeyAction::PasteFromClipboard);
    QCOMPARE(clipboardConfigs.at(1).action, HotkeyAction::SendToDevice);
    QCOMPARE(clipboardConfigs.at(2).action, HotkeyAction::PasteFromDevice);
}

// ============================================================================
// Update Tests
// ============================================================================

void tst_HotkeyManager::testUpdateHotkey_EmitsSignals()
{
    using namespace SnapTray;

    QSignalSpy changedSpy(&manager(), &HotkeyManager::hotkeyChanged);
    QSignalSpy statusSpy(&manager(), &HotkeyManager::registrationStatusChanged);

    QVERIFY(changedSpy.isValid());
    QVERIFY(statusSpy.isValid());

    // Update to a test sequence
    manager().updateHotkey(HotkeyAction::RegionCapture, "Ctrl+Shift+T");

    QVERIFY(changedSpy.count() >= 1);
    QVERIFY(statusSpy.count() >= 1);

    // Restore original
    manager().resetToDefault(HotkeyAction::RegionCapture);
}

void tst_HotkeyManager::testQuickOCRShortcut()
{
    using namespace SnapTray;
    constexpr auto action = HotkeyAction::QuickOCR;
    const auto config = manager().getConfig(action);
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    QCOMPARE(config.category, HotkeyCategory::Capture);
    QVERIFY(config.isOptional());
    QVERIFY(config.keySequence.isEmpty());
    const QString shortcut = QStringLiteral("Ctrl+Alt+Shift+F8");
    // Do not depend on the OS accepting this combination on the test machine.
    manager().m_registerHotkeyOverride = [](HotkeyAction, const QString&) { return true; };
    QVERIFY(manager().updateHotkey(action, shortcut));
    QCOMPARE(manager().hasConflict(shortcut, std::nullopt).value(), action);
    QVERIFY(manager().updateHotkey(action, QString()));
    QCOMPARE(manager().getConfig(action).status, HotkeyStatus::Unset);
    QVERIFY(!manager().hasConflict(shortcut, std::nullopt).has_value());
#else
    QCOMPARE(config.action, HotkeyAction::None);
#endif
}

void tst_HotkeyManager::testUpdateHotkey_ClearsHotkey()
{
    using namespace SnapTray;

    // Clear the hotkey
    bool result = manager().updateHotkey(HotkeyAction::PinFromImage, "");

    QVERIFY(result);
    auto config = manager().getConfig(HotkeyAction::PinFromImage);
    QVERIFY(config.keySequence.isEmpty());
    QCOMPARE(config.status, HotkeyStatus::Unset);

    // Restore
    manager().resetToDefault(HotkeyAction::PinFromImage);
}

void tst_HotkeyManager::testUpdateHotkey_DisabledRollbackStatus()
{
    using namespace SnapTray;

    constexpr HotkeyAction action = HotkeyAction::RegionCapture;

    QVERIFY(manager().setHotkeyEnabled(action, false));

    const HotkeyConfig disabledConfig = manager().getConfig(action);
    QCOMPARE(disabledConfig.status, HotkeyStatus::Disabled);
    QVERIFY(!disabledConfig.keySequence.isEmpty());

    QSignalSpy changedSpy(&manager(), &HotkeyManager::hotkeyChanged);
    QSignalSpy statusSpy(&manager(), &HotkeyManager::registrationStatusChanged);
    QVERIFY(changedSpy.isValid());
    QVERIFY(statusSpy.isValid());

    const bool result = manager().updateHotkey(action, "Ctrl+Shift+T");

    QVERIFY(result);

    const HotkeyConfig config = manager().getConfig(action);
    QCOMPARE(config.keySequence, QString("Ctrl+Shift+T"));
    QCOMPARE(config.status, HotkeyStatus::Disabled);
    QCOMPARE(config.enabled, false);

    QVERIFY(changedSpy.count() >= 1);
    QVERIFY(statusSpy.count() >= 1);

    const QList<QVariant> changedArgs = changedSpy.last();
    QCOMPARE(changedArgs.at(0).value<HotkeyAction>(), action);
    const HotkeyConfig emittedConfig = changedArgs.at(1).value<HotkeyConfig>();
    QCOMPARE(emittedConfig.keySequence, QString("Ctrl+Shift+T"));
    QCOMPARE(emittedConfig.status, HotkeyStatus::Disabled);

    const QList<QVariant> statusArgs = statusSpy.last();
    QCOMPARE(statusArgs.at(0).value<HotkeyAction>(), action);
    QCOMPARE(statusArgs.at(1).value<HotkeyStatus>(), HotkeyStatus::Disabled);
}

void tst_HotkeyManager::testUpdateHotkey_ConflictPersistsDesiredSequence()
{
    using namespace SnapTray;

    const QString blockedSequence = manager().getConfig(HotkeyAction::ScreenCanvas).keySequence;
    QVERIFY(!blockedSequence.isEmpty());

    const bool result = manager().updateHotkey(HotkeyAction::PinFromImage, blockedSequence);

    QVERIFY(!result);

    const HotkeyConfig config = manager().getConfig(HotkeyAction::PinFromImage);
    QCOMPARE(config.keySequence, blockedSequence);
    QCOMPARE(config.status, HotkeyStatus::Failed);
    QVERIFY(config.enabled);
}

void tst_HotkeyManager::testUpdateHotkey_ReleasesPersistedConflictForOtherAction_data()
{
    QTest::addColumn<QString>("replacement");
    QTest::addColumn<bool>("editNewer");
    QTest::newRow("change-owner") << QStringLiteral("Ctrl+Alt+2") << false;
    QTest::newRow("clear-owner") << QString() << false;
    QTest::newRow("edit-newer-binding") << QString() << true;
}

void tst_HotkeyManager::testUpdateHotkey_ReleasesPersistedConflictForOtherAction()
{
    using namespace SnapTray;
    QFETCH(QString, replacement);
    QFETCH(bool, editNewer);

    manager().shutdown();
    clearAllTestSettings();
    manager().m_registerHotkeyOverride = [](HotkeyAction, const QString&) {
        return true;
    };
    manager().initialize();

    constexpr HotkeyAction owner = HotkeyAction::PinFromImage;
    constexpr HotkeyAction blocked = HotkeyAction::HistoryWindow;
    const QString sharedSequence = QStringLiteral("Ctrl+Alt+1");

    QVERIFY(manager().updateHotkey(owner, sharedSequence));
    if (editNewer) {
        QVERIFY(manager().updateHotkey(blocked, QStringLiteral("Ctrl+Alt+3")));
    }
    QVERIFY(!manager().updateHotkey(blocked, sharedSequence));
    QCOMPARE(manager().getConfig(blocked).status, HotkeyStatus::Failed);
    QCOMPARE(manager().getConfig(owner).status, HotkeyStatus::Registered);

    QVERIFY(manager().updateHotkey(owner, replacement));

    const HotkeyConfig recovered = manager().getConfig(blocked);
    QCOMPARE(recovered.keySequence, sharedSequence);
    QCOMPARE(recovered.status, HotkeyStatus::Registered);
    QVERIFY(manager().m_registrationOrders.value(blocked, 0) > 0);
}

// ============================================================================
// Conflict Detection Tests
// ============================================================================

void tst_HotkeyManager::testHasConflict_NoConflict()
{
    using namespace SnapTray;

    // A unique key sequence should not conflict
    auto conflict = manager().hasConflict("Ctrl+Alt+Shift+Z", std::nullopt);
    QVERIFY(!conflict.has_value());
}

void tst_HotkeyManager::testHasConflict_DetectsConflict()
{
    using namespace SnapTray;

    // Get the current Region Capture hotkey
    auto config = manager().getConfig(HotkeyAction::RegionCapture);

    // Check if that key sequence conflicts (should conflict with Region Capture)
    auto conflict = manager().hasConflict(config.keySequence, std::nullopt);

    // Should detect conflict with RegionCapture
    QVERIFY(conflict.has_value());
    QCOMPARE(*conflict, HotkeyAction::RegionCapture);
}

void tst_HotkeyManager::testHasConflict_ExcludesSelf()
{
    using namespace SnapTray;

    auto config = manager().getConfig(HotkeyAction::RegionCapture);

    // When excluding self, should not conflict
    auto conflict = manager().hasConflict(config.keySequence, HotkeyAction::RegionCapture);
    QVERIFY(!conflict.has_value());
}

void tst_HotkeyManager::testHasConflict_TreatsWindowsNativePrintAndPrintAsSameShortcut()
{
#ifndef Q_OS_WIN
    QSKIP("Windows Print Screen canonicalization is only available on Windows.");
#else
    using namespace SnapTray;

    manager().shutdown();
    clearAllTestSettings();
    manager().m_registerHotkeyOverride = [](HotkeyAction, const QString&) {
        return true;
    };
    manager().initialize();

    QVERIFY(manager().updateHotkey(HotkeyAction::PinFromImage, QStringLiteral("Native:0x2C")));

    const auto conflict = manager().hasConflict(QStringLiteral("Print"),
                                                HotkeyAction::RegionCapture);
    QVERIFY(conflict.has_value());
    QCOMPARE(*conflict, HotkeyAction::PinFromImage);
#endif
}

// ============================================================================
// Reset Tests
// ============================================================================

void tst_HotkeyManager::testResetToDefault_RestoresOriginal()
{
    using namespace SnapTray;

    // Change the hotkey
    const bool changed = manager().updateHotkey(HotkeyAction::RegionCapture, "Ctrl+Shift+X");

    auto modified = manager().getConfig(HotkeyAction::RegionCapture);
    QCOMPARE(modified.keySequence, QString("Ctrl+Shift+X"));
    QCOMPARE(modified.status, changed ? HotkeyStatus::Registered : HotkeyStatus::Failed);

    // Reset to default
    const bool reset = manager().resetToDefault(HotkeyAction::RegionCapture);

    auto restored = manager().getConfig(HotkeyAction::RegionCapture);
    QCOMPARE(restored.keySequence, restored.defaultKeySequence);
    QCOMPARE(restored.enabled, true);
    QCOMPARE(restored.status, reset ? HotkeyStatus::Registered : HotkeyStatus::Failed);
}

void tst_HotkeyManager::testResetAllToDefaults_RestoresAll()
{
    using namespace SnapTray;

    // Modify multiple hotkeys
    manager().updateHotkey(HotkeyAction::RegionCapture, "Ctrl+1");
    manager().updateHotkey(HotkeyAction::ScreenCanvas, "Ctrl+2");

    // Reset all
    const QStringList failedHotkeys = manager().resetAllToDefaults();

    // Verify all are restored
    auto configs = manager().getAllConfigs();
    for (const auto& config : configs) {
        QCOMPARE(config.keySequence, config.defaultKeySequence);
        if (failedHotkeys.contains(config.displayName)) {
            QCOMPARE(config.status, HotkeyStatus::Failed);
        }
    }
}

void tst_HotkeyManager::testResetAllToDefaults_ReregistersRecoveredDefaultHotkey()
{
    using namespace SnapTray;

    manager().shutdown();
    clearAllTestSettings();

    auto settings = getSettings();
    settings.setValue(kSettingsKeyHotkey, QString(kDefaultHotkey));
    settings.setValue(kSettingsKeyPinFromImageHotkey, QString(kDefaultHotkey));

    manager().initialize();
    QVERIFY(manager().m_hotkeys.contains(HotkeyAction::RegionCapture));

    manager().resetAllToDefaults();

    QVERIFY(manager().m_hotkeys.contains(HotkeyAction::RegionCapture));
    QVERIFY(!manager().m_hotkeys.contains(HotkeyAction::PinFromImage));
    QVERIFY(manager().getConfig(HotkeyAction::PinFromImage).keySequence.isEmpty());
}

// ============================================================================
// Format Key Sequence Tests
// ============================================================================

void tst_HotkeyManager::testFormatKeySequence_StandardSequence()
{
    QString formatted = manager().formatKeySequence("Ctrl+Shift+A");
    QVERIFY(!formatted.isEmpty());
}

void tst_HotkeyManager::testFormatKeySequence_EmptySequence()
{
    QString formatted = manager().formatKeySequence("");
    QVERIFY(formatted.isEmpty());
}

void tst_HotkeyManager::testFormatKeySequence_NativeCode()
{
    QString formatted = manager().formatKeySequence("Native:0x2C");
    QCOMPARE(formatted, QString("Print"));
}

void tst_HotkeyManager::testPrintSequence_UsesWindowsSnapshotVirtualKey()
{
#ifndef Q_OS_WIN
    QSKIP("Windows virtual-key mapping is only available on Windows.");
#else
    using namespace SnapTray;

    manager().updateHotkey(HotkeyAction::RegionCapture, QStringLiteral("Print"));

    QHotkey* hotkey = manager().m_hotkeys.value(HotkeyAction::RegionCapture);
    QVERIFY(hotkey != nullptr);
    QCOMPARE(hotkey->currentNativeShortcut().key, quint32(0x2C));
#endif
}

// ============================================================================
// System-Reserved Shortcut Tests (#425)
// ============================================================================

namespace {
bool switchesVirtualTerminalHere()
{
#ifdef Q_OS_LINUX
    return true;
#else
    return false;
#endif
}
}  // namespace

void tst_HotkeyManager::testUpdateHotkey_SystemReservedShortcut_data()
{
    QTest::addColumn<QString>("sequence");
    QTest::addColumn<bool>("switchesTerminal");

    QTest::newRow("ctrl-alt-f1") << QStringLiteral("Ctrl+Alt+F1") << true;
    QTest::newRow("ctrl-alt-f9") << QStringLiteral("Ctrl+Alt+F9") << true;
    QTest::newRow("ctrl-alt-super-f9") << QStringLiteral("Ctrl+Alt+Meta+F9") << true;
    QTest::newRow("ctrl-alt-f12") << QStringLiteral("Ctrl+Alt+F12") << true;
    QTest::newRow("ctrl-alt-shift-f9") << QStringLiteral("Ctrl+Alt+Shift+F9") << false;
    QTest::newRow("ctrl-f9") << QStringLiteral("Ctrl+F9") << false;
    QTest::newRow("alt-f9") << QStringLiteral("Alt+F9") << false;
    QTest::newRow("ctrl-alt-f13") << QStringLiteral("Ctrl+Alt+F13") << false;
    QTest::newRow("ctrl-alt-9") << QStringLiteral("Ctrl+Alt+9") << false;
}

void tst_HotkeyManager::testUpdateHotkey_SystemReservedShortcut()
{
    using namespace SnapTray;
    QFETCH(QString, sequence);
    QFETCH(bool, switchesTerminal);

    const bool reserved = switchesTerminal && switchesVirtualTerminalHere();
    QCOMPARE(PlatformFeatures::isShortcutReservedBySystem(QKeySequence(sequence)), reserved);

    QStringList attempted;
    manager().m_registerHotkeyOverride = [&attempted](HotkeyAction, const QString& keySequence) {
        attempted.append(keySequence);
        return true;
    };

    constexpr HotkeyAction action = HotkeyAction::PinFromImage;
    QCOMPARE(manager().updateHotkey(action, sequence), !reserved);

    const HotkeyConfig config = manager().getConfig(action);
    QCOMPARE(config.keySequence, sequence);
    QCOMPARE(config.status, reserved ? HotkeyStatus::Failed : HotkeyStatus::Registered);
    // A reserved shortcut is never handed to the OS.
    QCOMPARE(attempted.contains(sequence), !reserved);
    QCOMPARE(manager().getConflictDescription(sequence, action).isEmpty(), !reserved);
}

void tst_HotkeyManager::testInitialize_PersistedSystemReservedShortcutFails()
{
    using namespace SnapTray;

    if (!switchesVirtualTerminalHere()) {
        QSKIP("Ctrl+Alt+F1 to F12 are only reserved on Linux.");
    }

    manager().shutdown();
    clearAllTestSettings();
    manager().m_registerHotkeyOverride = [](HotkeyAction, const QString&) {
        return true;
    };

    auto settings = getSettings();
    settings.setValue(kSettingsKeyRecordFullScreenHotkey, "Ctrl+Alt+F9");

    manager().initialize();

    const HotkeyConfig config = manager().getConfig(HotkeyAction::RecordFullScreen);
    QCOMPARE(config.keySequence, QStringLiteral("Ctrl+Alt+F9"));
    QCOMPARE(config.status, HotkeyStatus::Failed);
    QVERIFY(!manager().m_hotkeys.contains(HotkeyAction::RecordFullScreen));
}

QTEST_MAIN(tst_HotkeyManager)
#include "tst_HotkeyManager.moc"
