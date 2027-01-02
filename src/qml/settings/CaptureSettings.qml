import QtQuick
import QtQuick.Controls.Basic
import SnapTrayQml

/**
 * CaptureSettings (#227): what follows a capture and region selector helpers.
 */
Flickable {
    id: root
    clip: true
    contentHeight: content.height
    boundsBehavior: Flickable.StopAtBounds
    ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

    Column {
        id: content
        width: Math.min(root.width, ComponentTokens.settingsMaxContentWidth + 2 * ComponentTokens.settingsContentPadding)
        x: (root.width - width) / 2
        padding: ComponentTokens.settingsContentPadding
        spacing: ComponentTokens.settingsColumnSpacing

        SettingsPageHeader {
            title: qsTr("Capture")
            description: qsTr("What happens when you take a screenshot, and how the region selector helps you aim.")
        }

        SettingsSection { iconSource: "qrc:/icons/icons/square-dashed.svg"; title: qsTr("After Capture") }

        SettingsCard {
            SettingsSegments {
                stacked: true
                resetKey: "fullScreenCaptureAction"
                objectName: "fullScreenCaptureActionCombo"
                label: qsTr("After full screen capture")
                model: [
                    { text: qsTr("Copy to clipboard"), value: 0 },
                    { text: qsTr("Save to file"), value: 1 },
                    { text: qsTr("Open editor"), value: 2 }
                ]
                currentIndex: settingsBackend.fullScreenCaptureAction
                onActivated: function(index) { settingsBackend.fullScreenCaptureAction = index }
            }

            SettingsToggle {
                trailingSwitch: true
                resetKey: "postCaptureCard"
                label: qsTr("Show screenshot action card")
                checked: settingsBackend.postCaptureCard
                onToggled: function(enabled) { settingsBackend.postCaptureCard = enabled }
            }

            SettingsToggle {
                trailingSwitch: true
                resetKey: "postCaptureCopy"
                label: qsTr("Automatically copy each screenshot")
                checked: settingsBackend.postCaptureCopy
                onToggled: function(enabled) { settingsBackend.postCaptureCopy = enabled }
            }

            SettingsToggle {
                trailingSwitch: true
                resetKey: "postCaptureSave"
                label: qsTr("Automatically save each screenshot")
                checked: settingsBackend.postCaptureSave
                onToggled: function(enabled) { settingsBackend.postCaptureSave = enabled }
            }

            SettingsCombo {
                trailingControl: true
                resetKey: "clipboardImageMode"
                label: qsTr("Copy screenshots as")
                model: [
                    { text: qsTr("Image"), value: 0 },
                    { text: qsTr("Image and PNG file"), value: 1 },
                    { text: qsTr("PNG file"), value: 2 }
                ]
                currentIndex: settingsBackend.clipboardImageMode
                onActivated: function(index) { settingsBackend.clipboardImageMode = index }
            }
        }

        SettingsSection { iconSource: "qrc:/icons/icons/crop.svg"; title: qsTr("Region Selector") }

        SettingsCard {
            SettingsCombo {
                trailingControl: true
                resetKey: "cursorCompanionStyle"
                objectName: "cursorCompanionCombo"
                label: qsTr("Cursor companion")
                model: [
                    { text: qsTr("Off"), value: 0 },
                    { text: qsTr("Magnifier"), value: 1 },
                    { text: qsTr("Beaver"), value: 2 },
                    { text: qsTr("Rulers"), value: 3 },
                    { text: qsTr("Smart Focus"), value: 4 }
                ]
                currentIndex: settingsBackend.cursorCompanionStyle
                onActivated: function(index) { settingsBackend.cursorCompanionStyle = index }
            }

            SettingsToggle {
                trailingSwitch: true
                resetKey: "shortcutHintsEnabled"
                objectName: "shortcutHintsToggle"
                label: qsTr("Show shortcut hints")
                checked: settingsBackend.shortcutHintsEnabled
                onToggled: function(checked) { settingsBackend.shortcutHintsEnabled = checked }
            }
        }

        ToolbarSettings {
            backend: settingsBackend
            viewport: root
            pin: false
        }
    }
}
