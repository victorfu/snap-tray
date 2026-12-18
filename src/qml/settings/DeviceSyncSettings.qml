pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import SnapTrayQml

/**
 * DeviceSyncSettings: send screenshots to your own devices and to people
 * nearby on the same network. Off by default; no network ports are opened
 * until it is turned on.
 */
Flickable {
    id: root
    clip: true
    contentHeight: content.height
    boundsBehavior: Flickable.StopAtBounds
    ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

    readonly property var sync: settingsBackend.deviceSync
    readonly property bool on: sync && sync.running
    property bool enteringCode: false
    // The device whose Leave / Remove button was pressed and awaits a second,
    // confirming press: neither can be undone.
    property string confirmingRemovalId: ""

    component FieldBox: Rectangle {
        id: box
        property alias text: input.text
        property alias input: input
        property string accessibleName: ""
        property string placeholder: ""
        signal accepted()
        height: 30
        radius: ComponentTokens.inputRadius
        color: ComponentTokens.inputBackground
        border.width: 1
        border.color: input.activeFocus ? ComponentTokens.inputBorderFocus : ComponentTokens.inputBorder

        TextInput {
            id: input
            Accessible.role: Accessible.EditableText
            Accessible.name: box.accessibleName
            anchors.fill: parent
            anchors.leftMargin: 8
            anchors.rightMargin: 8
            verticalAlignment: TextInput.AlignVCenter
            color: SemanticTokens.textPrimary
            selectionColor: ComponentTokens.inputSelectionBackground
            selectedTextColor: ComponentTokens.inputSelectionText
            font.pixelSize: SemanticTokens.fontSizeBody
            font.family: SemanticTokens.fontFamily
            clip: true
            selectByMouse: true
            onAccepted: box.accepted()
        }
        Text {
            anchors.fill: input
            verticalAlignment: Text.AlignVCenter
            text: box.placeholder
            visible: input.text.length === 0 && !input.activeFocus
            color: SemanticTokens.textTertiary
            font.pixelSize: SemanticTokens.fontSizeBody
            font.family: SemanticTokens.fontFamily
            elide: Text.ElideRight
        }
    }

    component Note: Text {
        width: parent ? parent.width - 2 * ComponentTokens.settingsContentPadding : 0
        color: SemanticTokens.textTertiary
        font.pixelSize: SemanticTokens.fontSizeCaption
        font.family: SemanticTokens.fontFamily
        font.letterSpacing: SemanticTokens.letterSpacingDefault
        wrapMode: Text.WordWrap
        visible: text.length > 0
    }

    function formatSeconds(seconds) {
        var m = Math.floor(seconds / 60)
        var s = seconds % 60
        return m + ":" + (s < 10 ? "0" : "") + s
    }

    Column {
        id: content
        width: root.width
        padding: ComponentTokens.settingsContentPadding
        spacing: ComponentTokens.settingsColumnSpacing

        SettingsPageHeader {
            title: qsTr("Device Sync")
            description: qsTr("Send screenshots to your other computers, or to someone nearby, over your local network.")
        }

        SettingsToggle {
            objectName: "deviceSyncEnabledToggle"
            label: qsTr("Turn on Device Sync")
            description: qsTr("SnapTray listens on your local network only while this is on. Pictures are sent encrypted and never leave your network.")
            checked: root.sync ? root.sync.enabled : false
            onToggled: function(checked) { if (root.sync) root.sync.enabled = checked }
        }

        // Turned on but not running: say why instead of showing an empty page.
        Note {
            objectName: "deviceSyncStartError"
            color: SemanticTokens.statusError
            text: root.sync ? root.sync.startErrorMessage : ""
        }

        SettingsButton {
            objectName: "deviceSyncRetryButton"
            visible: root.sync !== null && root.sync.startErrorMessage.length > 0
            text: qsTr("Try Again")
            onClicked: root.sync.retryStart()
        }

        Note {
            objectName: "deviceSyncDiscoveryWarning"
            visible: root.on && !root.sync.discoveryAvailable
            text: qsTranslate("SnapTray::DeviceSyncController", "SnapTray could not use your local network. Check your firewall, and on macOS allow SnapTray under System Settings > Privacy & Security > Local Network.")
        }

        SettingsRow {
            label: qsTr("This device's name")
            visible: root.on
            FieldBox {
                id: nameField
                objectName: "deviceSyncNameField"
                width: parent ? parent.width : 200
                anchors.verticalCenter: parent ? parent.verticalCenter : undefined
                accessibleName: qsTr("This device's name")
                text: root.sync ? root.sync.deviceName : ""
                input.maximumLength: 64
                input.onEditingFinished: if (root.sync && input.text.trim().length > 0) root.sync.deviceName = input.text
            }
        }

        Note {
            visible: root.on
            text: qsTr("Others see this device as “%1 · %2”. Check the four characters match before you accept a picture.")
                .arg(root.sync ? root.sync.deviceName : "").arg(root.sync ? root.sync.fingerprint : "")
        }

        // ── My Devices ─────────────────────────────────────────
        SettingsSection {
            visible: root.on
            title: qsTr("My Devices")
            description: qsTr("Your own computers. Pictures sent between them arrive without asking.")
        }

        Repeater {
            model: root.on ? root.sync.devices : []
            SettingsRow {
                id: deviceRow
                required property var modelData
                label: modelData.name + "  ·  " + modelData.fingerprint
                Row {
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 8
                    readonly property bool confirming: root.confirmingRemovalId === deviceRow.modelData.id
                    Text {
                        objectName: "deviceSyncRemoveQuestion_" + deviceRow.modelData.id
                        anchors.verticalCenter: parent.verticalCenter
                        text: parent.confirming
                            ? (deviceRow.modelData.isSelf ? qsTr("Leave? This device will need to pair again.")
                                                          : qsTr("Remove? It will need to pair again."))
                            : (deviceRow.modelData.isSelf ? qsTr("This device")
                               : (deviceRow.modelData.online ? qsTr("Online") : qsTr("Offline")))
                        color: parent.confirming ? SemanticTokens.statusError
                            : (deviceRow.modelData.online || deviceRow.modelData.isSelf
                               ? SemanticTokens.textSecondary : SemanticTokens.textTertiary)
                        font.pixelSize: SemanticTokens.fontSizeCaption
                        font.family: SemanticTokens.fontFamily
                    }
                    SettingsButton {
                        objectName: "deviceSyncCancelRemove_" + deviceRow.modelData.id
                        visible: parent.confirming
                        text: qsTr("Cancel")
                        onClicked: root.confirmingRemovalId = ""
                    }
                    SettingsButton {
                        objectName: "deviceSyncRemove_" + deviceRow.modelData.id
                        visible: root.sync.hasOtherDevices
                        text: deviceRow.modelData.isSelf ? qsTr("Leave") : qsTr("Remove")
                        onClicked: {
                            if (!parent.confirming) {
                                root.confirmingRemovalId = deviceRow.modelData.id
                                return
                            }
                            root.confirmingRemovalId = ""
                            root.sync.removeDevice(deviceRow.modelData.id)
                        }
                    }
                }
            }
        }

        Note {
            visible: root.on && !root.sync.hasOtherDevices && root.sync.joiningCode.length === 0
            text: qsTr("No other devices yet. On one computer choose Join My Devices to show a code, then on another choose Add Device and type it.")
        }

        // Showing a code (this device joins)
        Rectangle {
            visible: root.on && root.sync.joiningCode.length > 0
            width: parent.width - 2 * ComponentTokens.settingsContentPadding
            height: joinColumn.implicitHeight + 24
            radius: ComponentTokens.inputRadius
            color: ComponentTokens.inputBackground
            border.width: 1
            border.color: ComponentTokens.inputBorder
            Column {
                id: joinColumn
                anchors.centerIn: parent
                spacing: 6
                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: qsTr("On your other device, choose Add Device and type:")
                    color: SemanticTokens.textSecondary
                    font.pixelSize: SemanticTokens.fontSizeBody
                    font.family: SemanticTokens.fontFamily
                }
                Text {
                    objectName: "deviceSyncJoiningCode"
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: root.on ? root.sync.joiningCode : ""
                    color: SemanticTokens.textPrimary
                    font.pixelSize: 32
                    font.weight: Font.DemiBold
                    font.family: SemanticTokens.fontFamily
                    font.letterSpacing: 4
                    Accessible.role: Accessible.StaticText
                    Accessible.name: text
                }
                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: qsTr("Expires in %1").arg(root.formatSeconds(root.on ? root.sync.joiningSecondsRemaining : 0))
                    color: SemanticTokens.textTertiary
                    font.pixelSize: SemanticTokens.fontSizeCaption
                    font.family: SemanticTokens.fontFamily
                }
            }
        }

        // Typing a code (this device adds another)
        SettingsRow {
            visible: root.on && root.enteringCode
            label: qsTr("Code from the other device")
            Row {
                anchors.verticalCenter: parent.verticalCenter
                spacing: 8
                FieldBox {
                    id: codeField
                    objectName: "deviceSyncCodeField"
                    width: 120
                    accessibleName: qsTr("Code from the other device")
                    placeholder: "123 456"
                    input.inputMethodHints: Qt.ImhDigitsOnly
                    input.maximumLength: 7
                    onAccepted: pairButton.clicked()
                }
                SettingsButton {
                    id: pairButton
                    objectName: "deviceSyncPairButton"
                    primary: true
                    enabled: !root.sync.adding
                    text: root.sync.adding ? qsTr("Pairing…") : qsTr("Pair")
                    onClicked: root.sync.addDevice(codeField.text.replace(/\s/g, ""))
                }
            }
        }

        Text {
            objectName: "deviceSyncPairingMessage"
            width: parent.width - 2 * ComponentTokens.settingsContentPadding
            visible: root.on && text.length > 0
            text: root.on ? root.sync.pairingMessage : ""
            color: root.on && root.sync.pairingMessageIsError ? SemanticTokens.statusError : SemanticTokens.textSecondary
            font.pixelSize: SemanticTokens.fontSizeCaption
            font.family: SemanticTokens.fontFamily
            wrapMode: Text.WordWrap
        }

        Row {
            visible: root.on
            spacing: 8
            SettingsButton {
                objectName: "deviceSyncAddButton"
                text: root.enteringCode ? qsTr("Cancel") : qsTr("Add Device…")
                // Once the group is offered the pairing must finish on both sides.
                enabled: root.sync && root.sync.joiningCode.length === 0
                         && (!root.sync.adding || root.sync.canCancelAdding)
                onClicked: {
                    if (root.enteringCode && root.sync.adding && !root.sync.cancelAdding())
                        return
                    root.enteringCode = !root.enteringCode
                    if (root.enteringCode) {
                        codeField.text = ""
                        codeField.input.forceActiveFocus()
                    }
                }
            }
            SettingsButton {
                objectName: "deviceSyncJoinButton"
                visible: root.sync && !root.sync.hasOtherDevices
                enabled: !root.enteringCode
                text: root.on && root.sync.joiningCode.length > 0 ? qsTr("Stop") : qsTr("Join My Devices…")
                onClicked: root.sync.joiningCode.length > 0 ? root.sync.cancelJoining() : root.sync.startJoining()
            }
        }

        SettingsToggle {
            objectName: "deviceSyncAutoCopyToggle"
            visible: root.on
            label: qsTr("Put pictures from my devices on the clipboard")
            description: qsTr("Off: a card shows the picture and you choose what to do. Either way it is added to the Library.")
            checked: root.sync ? root.sync.autoCopyToClipboard : false
            onToggled: function(checked) { root.sync.autoCopyToClipboard = checked }
        }

        // ── Receive from others ────────────────────────────────
        SettingsSection {
            visible: root.on
            title: qsTr("Receive from Others")
            description: qsTr("Let people nearby send you a picture for a while. You accept each one; it is saved to the folder below and never copied automatically.")
        }

        SettingsCombo {
            id: receiveCombo
            objectName: "deviceSyncReceiveCombo"
            visible: root.on
            label: qsTr("Receive mode")
            model: {
                var choices = [{ text: qsTr("Off"), value: 0 }]
                var minutes = root.sync ? root.sync.receiveMinuteChoices : []
                for (var i = 0; i < minutes.length; ++i)
                    choices.push({ text: qsTr("%n minute(s)", "", minutes[i]), value: minutes[i] })
                return choices
            }
            currentIndex: {
                var minutes = root.on ? root.sync.receiveMinutes : 0
                for (var i = 0; i < model.length; ++i) {
                    if (model[i].value === minutes)
                        return i
                }
                return 0
            }
            onActivated: function(index) { root.sync.setReceiveMinutes(model[index].value) }
        }

        Note {
            visible: root.on && root.sync.receiveSecondsRemaining > 0
            text: root.on ? qsTr("Receiving for %1 more. Others see you as “%2 · %3”.")
                .arg(root.formatSeconds(root.sync.receiveSecondsRemaining))
                .arg(root.sync.deviceName).arg(root.sync.fingerprint) : ""
        }

        SettingsPathPicker {
            objectName: "deviceSyncReceivedFolder"
            visible: root.on
            label: qsTr("Save received pictures to")
            path: root.sync ? root.sync.receivedFolder : ""
            onBrowseClicked: root.sync.browseReceivedFolder()
        }

        // ── Advanced ───────────────────────────────────────────
        SettingsSection {
            visible: root.on
            title: qsTr("Advanced")
            description: qsTr("If devices cannot find each other, for example on networks that block discovery, connect to the other device's IP address. Find it in the other device's network settings.")
        }

        SettingsRow {
            visible: root.on
            label: qsTr("Connect to address")
            Row {
                anchors.verticalCenter: parent.verticalCenter
                spacing: 8
                FieldBox {
                    id: addressField
                    objectName: "deviceSyncAddressField"
                    width: 160
                    accessibleName: qsTr("Connect to address")
                    placeholder: "192.168.1.20"
                    onAccepted: connectButton.clicked()
                }
                SettingsButton {
                    id: connectButton
                    objectName: "deviceSyncConnectButton"
                    text: qsTr("Connect")
                    onClicked: {
                        const connecting = root.sync.connectToAddress(addressField.text)
                        addressResult.text = connecting
                            ? qsTr("Connecting… The device appears once it answers.")
                            : qsTr("Enter an IPv4 address, like 192.168.1.20.")
                        root.onlineAtConnect = root.onlineDeviceCount()
                        if (connecting)
                            connectTimeout.restart()
                        else
                            connectTimeout.stop()
                    }
                }
            }
        }

        Note { id: addressResult; visible: root.on && text.length > 0 }

        Spacer {}
    }

    Connections {
        target: root.sync
        enabled: root.sync !== null
        function onPairingMessageChanged() {
            // A finished pairing closes the code entry; errors keep it open to retry.
            if (!root.sync.adding && root.sync.pairingMessage.length > 0 && !root.sync.pairingMessageIsError)
                root.enteringCode = false
        }
        // "Connecting…" is only true until one of my devices answers.
        function onDevicesChanged() {
            if (connectTimeout.running && root.onlineDeviceCount() > root.onlineAtConnect) {
                connectTimeout.stop()
                addressResult.text = ""
            }
        }
        function onRunningChanged() {
            connectTimeout.stop()
            addressResult.text = ""
        }
    }

    // Online devices of mine, other than this one.
    property int onlineAtConnect: 0
    function otherDevices() {
        const list = root.sync ? root.sync.devices : []
        return list.filter(device => !device.isSelf)
    }
    function onlineDeviceCount() {
        return otherDevices().filter(device => device.online).length
    }

    Timer {
        id: connectTimeout
        interval: root.sync ? root.sync.connectAnswerTimeoutMs : 0
        onTriggered: {
            // If every device of mine is online, the one at that address may
            // simply have been online already: nothing to report.
            addressResult.text = root.onlineDeviceCount() === root.otherDevices().length
                ? ""
                : qsTr("None of your devices answered at that address. Check the address, and that SnapTray is running there with Device Sync on.")
        }
    }
}
