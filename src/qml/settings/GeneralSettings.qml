import QtQuick
import QtQuick.Controls.Basic
import SnapTrayQml

/**
 * GeneralSettings: Start on login, language, appearance, permissions, CLI.
 */
Flickable {
    id: root
    clip: true
    contentHeight: content.height
    boundsBehavior: Flickable.StopAtBounds
    ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

    function findLanguageIndex() {
        var langs = settingsBackend.availableLanguages
        var current = settingsBackend.language
        for (var i = 0; i < langs.length; i++) {
            if (langs[i].code === current) return i
        }
        return 0
    }

    Column {
        id: content
        width: Math.min(root.width, ComponentTokens.settingsMaxContentWidth + 2 * ComponentTokens.settingsContentPadding)
        x: (root.width - width) / 2
        padding: ComponentTokens.settingsContentPadding
        spacing: ComponentTokens.settingsColumnSpacing

        SettingsPageHeader {
            title: qsTr("General")
            description: qsTr("Startup, language, theme and the permissions SnapTray needs.")
        }

        SettingsCard {
            SettingsSegments {
                objectName: "appThemeCombo"
                label: qsTr("App theme")
                model: [
                    { text: qsTr("Dark"), value: 0 },
                    { text: qsTr("Light"), value: 1 }
                ]
                currentIndex: settingsBackend.appTheme
                onActivated: function(index) { settingsBackend.appTheme = index }
            }

            SettingsCombo {
                trailingControl: true
                objectName: "languageCombo"
                label: qsTr("Display language")
                model: settingsBackend.availableLanguages
                currentIndex: root.findLanguageIndex()
                minimumPopupWidth: 200
                onActivated: function(index) {
                    var langs = settingsBackend.availableLanguages
                    if (index >= 0 && index < langs.length)
                        settingsBackend.language = langs[index].code
                }
            }

            SettingsToggle {
                trailingSwitch: true
                objectName: "startOnLoginToggle"
                label: qsTr("Start on login")
                checked: settingsBackend.startOnLogin
                enabled: !settingsBackend.startOnLoginBusy
                    && settingsBackend.startOnLoginCanChange
                description: settingsBackend.startOnLoginStatusText
                onToggled: function(checked) { settingsBackend.startOnLogin = checked }
            }
        }

        SettingsSection { title: qsTr("Annotations") }
        SettingsCard {
            SettingsToggle {
                trailingSwitch: true
                objectName: "alignmentAssistToggle"
                label: qsTr("Annotation alignment assistance")
                description: qsTr("Align and equally space objects while dragging. Hold Alt/Option to pause, or turn this off if your window manager uses Alt.")
                checked: settingsBackend.alignmentAssist
                onToggled: function(checked) { settingsBackend.alignmentAssist = checked }
            }
        }

        // macOS permissions
        SettingsSection {
            title: qsTr("Permissions")
            visible: settingsBackend.isMacOS
        }

        SettingsCard {
            visible: settingsBackend.isMacOS
            SettingsPermissionRow {
                objectName: "screenRecordingPermissionRow"
                label: qsTr("Screen Recording")
                description: qsTr("Required for capturing screenshots and recording your screen.")
                visible: settingsBackend.isMacOS
                granted: settingsBackend.isMacOS && settingsBackend.hasScreenRecordingPermission
                statusOverride: !settingsBackend.isMacOS ? ""
                                : settingsBackend.checkingScreenPermission ? qsTr("Checking…")
                                : settingsBackend.screenPermissionTimedOut ? qsTr("Timed out") : ""
                onOpenSettingsClicked: settingsBackend.openScreenRecordingSettings()
            }

            SettingsPermissionRow {
                objectName: "accessibilityPermissionRow"
                label: qsTr("Accessibility")
                description: qsTr("Required for global hotkeys and window detection.")
                visible: settingsBackend.isMacOS
                granted: settingsBackend.isMacOS && settingsBackend.hasAccessibilityPermission
                onOpenSettingsClicked: settingsBackend.openAccessibilitySettings()
            }
        }

        SettingsSection { title: qsTr("Command Line") }

        SettingsRow {
            id: cliRow
            objectName: "cliInstallationRow"
            label: qsTr("CLI Status")

            property bool busy: false
            property string errorMessage: ""

            Connections {
                target: settingsBackend
                function onCliOperationFinished(success: bool, errorMessage: string) {
                    cliRow.busy = false
                    cliRow.errorMessage = errorMessage
                }
            }

            Row {
                anchors.verticalCenter: parent ? parent.verticalCenter : undefined
                spacing: SemanticTokens.spacing8

                BusySpinner {
                    running: cliRow.busy
                    anchors.verticalCenter: parent.verticalCenter
                }

                Text {
                    text: cliRow.busy
                        ? qsTr("Please wait...")
                        : settingsBackend.cliInstalled
                            ? qsTr("'snaptray' command is available")
                            : qsTr("'snaptray' command is not installed")
                    color: SemanticTokens.textSecondary
                    font.pixelSize: SemanticTokens.fontSizeBody
                    font.family: SemanticTokens.fontFamily
                    font.letterSpacing: SemanticTokens.letterSpacingDefault
                    anchors.verticalCenter: parent.verticalCenter
                }

                SettingsButton {
                    text: settingsBackend.cliInstalled
                        ? qsTr("Uninstall CLI") : qsTr("Install CLI")
                    enabled: !cliRow.busy
                    onClicked: {
                        cliRow.errorMessage = ""
                        cliRow.busy = true
                        if (settingsBackend.cliInstalled)
                            settingsBackend.uninstallCLI()
                        else
                            settingsBackend.installCLI()
                    }
                }
            }
        }

        Text {
            objectName: "cliInstallationError"
            width: parent.width - parent.leftPadding - parent.rightPadding
            visible: text.length > 0
            text: cliRow.errorMessage
            color: SemanticTokens.textError
            font.pixelSize: SemanticTokens.fontSizeBody
            font.family: SemanticTokens.fontFamily
            wrapMode: Text.WordWrap
        }
    }
}
