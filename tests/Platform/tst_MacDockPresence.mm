#include "platform/MacDockPresence.h"

#include <QtTest>
#include <QWindow>

#include <memory>
#include <optional>

#import <AppKit/AppKit.h>

namespace {

int activationPolicy()
{
    return static_cast<int>(NSApp.activationPolicy);
}

constexpr int kRegular = static_cast<int>(NSApplicationActivationPolicyRegular);
constexpr int kAccessory = static_cast<int>(NSApplicationActivationPolicyAccessory);

} // namespace

class tst_MacDockPresence : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void claimKeepsAppInDockWhileAlive();
    void overlappingClaimsKeepAppInDock();
    void releaseWaitsForFocusedWindow();
    void releaseIsImmediateWithoutFocusedWindow();
};

void tst_MacDockPresence::init()
{
    [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
}

void tst_MacDockPresence::claimKeepsAppInDockWhileAlive()
{
    {
        SnapTray::DockPresenceClaim claim;
        QCOMPARE(activationPolicy(), kRegular);
    }
    QCOMPARE(activationPolicy(), kAccessory);
}

void tst_MacDockPresence::overlappingClaimsKeepAppInDock()
{
    std::optional<SnapTray::DockPresenceClaim> settings;
    settings.emplace();
    QCOMPARE(activationPolicy(), kRegular);

    {
        SnapTray::DockPresenceClaim updateSession;
        settings.reset(); // Settings closes first
        QCOMPARE(activationPolicy(), kRegular);
    }
    QCOMPARE(activationPolicy(), kAccessory);
}

void tst_MacDockPresence::releaseWaitsForFocusedWindow()
{
    auto claim = std::make_unique<SnapTray::DockPresenceClaim>();
    QWindow pin;
    pin.resize(120, 80);
    pin.show();
    pin.requestActivate();
    QTRY_VERIFY(NSApp.isActive && NSApp.keyWindow.isVisible);

    // Leaving the Dock now would hand the keyboard to another app.
    SnapTray::releaseDockPresenceWhenUnfocused(std::move(claim));
    QCOMPARE(activationPolicy(), kRegular);
    QTest::qWait(200);
    if (!NSApp.isActive) {
        QSKIP("Another app took focus during the test");
    }
    QCOMPARE(activationPolicy(), kRegular);

    pin.close();
    QTRY_COMPARE(activationPolicy(), kAccessory);
}

void tst_MacDockPresence::releaseIsImmediateWithoutFocusedWindow()
{
    auto claim = std::make_unique<SnapTray::DockPresenceClaim>();
    QVERIFY(!NSApp.keyWindow.isVisible);
    SnapTray::releaseDockPresenceWhenUnfocused(std::move(claim));
    QCOMPARE(activationPolicy(), kAccessory);
}

QTEST_MAIN(tst_MacDockPresence)
#include "tst_MacDockPresence.moc"
