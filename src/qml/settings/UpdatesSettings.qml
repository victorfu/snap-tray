import QtQuick
import QtQuick.Controls.Basic
import SnapTrayQml

/**
 * UpdatesSettings: Version info, auto-update preferences, manual check.
 */
Flickable {
    id: root
    clip: true
    contentHeight: content.height
    boundsBehavior: Flickable.StopAtBounds
    ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

    Column {
        id: content
        width: root.width
        padding: ComponentTokens.settingsContentPadding
        spacing: ComponentTokens.settingsColumnSpacing

        SettingsPageHeader {
            title: qsTr("Updates")
            description: qsTr("Your version, and how SnapTray checks for new ones.")
        }

        SettingsSection { title: qsTr("Version") }

        SettingsRow {
            label: qsTr("Current Version")

            Column {
                anchors.verticalCenter: parent ? parent.verticalCenter : undefined
                spacing: 4

                Text {
                    text: settingsBackend.currentVersion
                    color: SemanticTokens.textPrimary
                    font.pixelSize: SemanticTokens.fontSizeBody
                    font.family: SemanticTokens.fontFamily
                    font.letterSpacing: SemanticTokens.letterSpacingDefault
                }

                Text {
                    text: settingsBackend.updateChannelLabel
                    visible: settingsBackend.updateChannelLabel.length > 0
                    color: SemanticTokens.textSecondary
                    font.pixelSize: SemanticTokens.fontSizeCaption
                    font.family: SemanticTokens.fontFamily
                    font.letterSpacing: SemanticTokens.letterSpacingDefault
                }
            }
        }

        SettingsSection { title: qsTr("Automatic Updates") }

        SettingsToggle {
            resetKey: "autoCheckUpdates"
            label: qsTr("Auto-check updates")
            checked: settingsBackend.autoCheckUpdates
            enabled: !settingsBackend.updatesExternallyManaged
            onToggled: function(checked) { settingsBackend.autoCheckUpdates = checked }
        }

        SettingsCombo {
            resetKey: "checkFrequencyHours"
            label: qsTr("Check frequency")
            model: {
                const intervals = [
                    { text: qsTr("Every day"), value: 24 },
                    { text: qsTr("Every 3 days"), value: 72 },
                    { text: qsTr("Every week"), value: 168 },
                    { text: qsTr("Every 2 weeks"), value: 336 },
                    { text: qsTr("Every month"), value: 720 }
                ]
                const hours = settingsBackend.checkFrequencyHours
                if (!intervals.some(option => option.value === hours))
                    intervals.push({ text: hours.toLocaleString(Qt.locale(), 'f', 0) + " h", value: hours })
                return intervals
            }
            currentIndex: model.findIndex(option => option.value === settingsBackend.checkFrequencyHours)
            enabled: settingsBackend.autoCheckUpdates && !settingsBackend.updatesExternallyManaged
            onActivated: function(index) {
                settingsBackend.checkFrequencyHours = model[index].value
            }
        }

        Spacer { size: SemanticTokens.spacing16 }

        // Separator
        Rectangle {
            width: parent.width - 2 * ComponentTokens.settingsContentPadding
            height: 1
            color: SemanticTokens.borderDefault
        }

        Spacer {}

        // Last checked text
        Text {
            width: parent.width - 2 * ComponentTokens.settingsContentPadding
            text: settingsBackend.updatesExternallyManaged
                ? settingsBackend.updateStatusMessage
                : settingsBackend.lastCheckedText
            color: SemanticTokens.textSecondary
            font.pixelSize: SemanticTokens.fontSizeCaption
            font.family: SemanticTokens.fontFamily
            font.letterSpacing: SemanticTokens.letterSpacingDefault
            horizontalAlignment: Text.AlignHCenter
        }

        Spacer { size: SemanticTokens.spacing12 }

        // Check Now button (centered)
        Item {
            width: parent.width - 2 * ComponentTokens.settingsContentPadding
            height: 36

            SettingsButton {
                anchors.horizontalCenter: parent.horizontalCenter
                text: settingsBackend.isCheckingForUpdates
                    ? qsTr("Checking...") : qsTr("Check Now")
                primary: true
                enabled: !settingsBackend.isCheckingForUpdates
                    && !settingsBackend.updatesExternallyManaged
                onClicked: settingsBackend.checkForUpdates()
            }
        }
    }
}
