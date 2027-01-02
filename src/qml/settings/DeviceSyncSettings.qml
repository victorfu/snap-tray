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

    readonly property var sync: settingsBackend?.deviceSync ?? null
    readonly property bool on: !!sync && sync.running
    property bool advanced: false
    property bool receiveExpanded: false
    property bool settingsFailed: false
    property bool returningFromSettings: false

    function openNetworkSettings() {
        returningFromSettings = sync.openNetworkSettings()
        settingsFailed = !returningFromSettings
    }
    readonly property bool limited: on && !sync.discoveryAvailable
    readonly property bool checking: checkTimer.running

    function recheck() {
        if (!on || checking)
            return
        sync.refresh()
        checkTimer.start()
    }

    Timer {
        id: checkTimer
        interval: 1200
        onTriggered: if (root.limited) root.sync.refresh()
    }

    Connections {
        target: root.Window.window
        function onActiveChanged() {
            if (!root.visible || !root.Window.active)
                return
            const returning = root.returningFromSettings
            root.returningFromSettings = false
            if (returning && root.sync.networkStartFailed)
                root.sync.retryStart()
            else if (returning || root.limited || pairing.visible)
                root.recheck()
        }
    }
    component FieldBox: Rectangle {
        id: box
        property alias text: editor.text
        property alias input: editor
        property string accessibleName: ""
        property string placeholder: ""
        signal accepted()
        height: 30
        radius: SemanticTokens.radiusMedium
        color: ComponentTokens.settingsRaised
        border.width: 1
        border.color: editor.activeFocus ? ComponentTokens.focusRingColor : ComponentTokens.settingsControlEdge

        TextInput {
            id: editor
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
            anchors.fill: editor
            verticalAlignment: Text.AlignVCenter
            text: box.placeholder
            visible: editor.text.length === 0 && !editor.activeFocus
            color: SemanticTokens.textTertiary
            font.pixelSize: SemanticTokens.fontSizeBody
            font.family: SemanticTokens.fontFamily
            elide: Text.ElideRight
        }
    }

    component Note: Text {
        width: parent ? parent.width - 2 * ComponentTokens.settingsContentPadding : 0
        color: SemanticTokens.textSecondary
        font.pixelSize: SemanticTokens.fontSizeCaption
        font.family: SemanticTokens.fontFamily
        font.letterSpacing: SemanticTokens.letterSpacingDefault
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
        visible: text.length > 0
    }

    component DeviceRow: Rectangle {
        id: deviceRow
        required property var modelData
        readonly property string displayName: modelData.isSelf ? qsTr("This device") : modelData.name
        width: content.width - 2 * ComponentTokens.settingsContentPadding
        height: Math.max(details.implicitHeight, action.height) + 20
        color: ComponentTokens.settingsCard
        radius: SemanticTokens.radiusMedium
        border.color: ComponentTokens.settingsControlEdge

        Column {
            id: details
            anchors.left: parent.left
            anchors.right: action.left
            anchors.margins: 12
            anchors.verticalCenter: parent.verticalCenter
            spacing: 2
            Text {
                width: parent.width
                textFormat: Text.PlainText
                elide: Text.ElideRight
                text: deviceRow.displayName
                color: SemanticTokens.textPrimary
                font.family: SemanticTokens.fontFamily
                font.pixelSize: SemanticTokens.fontSizeBody
                font.weight: Font.Medium
            }
            Note {
                width: parent.width
                text: (deviceRow.modelData.online ? "●  " + qsTr("Online") : "○  " + qsTr("Offline"))
                    + "  ·  " + deviceRow.modelData.fingerprint
            }
        }
        SettingsButton {
            id: action
            objectName: "deviceSyncRemove_" + deviceRow.modelData.id
            anchors.right: parent.right
            anchors.rightMargin: 12
            anchors.verticalCenter: parent.verticalCenter
            text: deviceRow.modelData.isSelf ? qsTr("Leave") : qsTr("Remove")
            Accessible.name: text + " · " + deviceRow.displayName + " · " + deviceRow.modelData.fingerprint
            onClicked: removal.request(deviceRow.modelData.id)
        }
    }

    component Disclosure: AbstractButton {
        id: section
        required property bool expanded
        width: content.width - 2 * ComponentTokens.settingsContentPadding
        height: Math.max(42, contentItem.implicitHeight + 16)
        leftPadding: 12
        rightPadding: 12
        hoverEnabled: true
        Accessible.expanded: expanded
        background: Rectangle {
            radius: SemanticTokens.radiusMedium
            color: section.hovered ? ComponentTokens.buttonSecondaryBackgroundHover : ComponentTokens.settingsCard
            border.color: section.activeFocus ? SemanticTokens.borderFocus : SemanticTokens.borderDefault
        }
        contentItem: Text {
            text: section.text
            color: SemanticTokens.textPrimary
            font.family: SemanticTokens.fontFamily
            font.pixelSize: SemanticTokens.fontSizeBody
            font.weight: Font.Medium
            verticalAlignment: Text.AlignVCenter
            rightPadding: 20
            wrapMode: Text.Wrap
            Text {
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                color: SemanticTokens.textSecondary
                text: section.expanded ? "▾" : "›"
                font.pixelSize: 17
            }
        }
    }

    function formatSeconds(seconds) {
        var m = Math.floor(seconds / 60)
        var s = seconds % 60
        return m + ":" + (s < 10 ? "0" : "") + s
    }

    Column {
        id: content
        width: Math.min(root.width, ComponentTokens.settingsMaxContentWidth + 2 * ComponentTokens.settingsContentPadding)
        x: (root.width - width) / 2
        padding: ComponentTokens.settingsContentPadding
        spacing: SemanticTokens.spacing8

        SettingsPageHeader {
            title: qsTr("Device Sync")
            description: root.on ? "" : qsTr("Send screenshots to your other computers, or to someone nearby, over your local network.")
        }

        SettingsCard {
            highlighted: true
            SettingsToggle {
                objectName: "deviceSyncEnabledToggle"
                trailingSwitch: true
                label: qsTr("Turn on Device Sync")
                description: root.on ? "" : qsTr("SnapTray listens on your local network only while this is on. Pictures are sent encrypted and never leave your network.")
                checked: root.sync ? root.sync.enabled : false
                onToggled: function(checked) { if (root.sync) root.sync.enabled = checked }
            }
        }

        // Turned on but not running: say why instead of showing an empty page.
        Note {
            objectName: "deviceSyncStartError"
            color: SemanticTokens.textError
            text: root.sync ? root.sync.startErrorMessage : ""
        }

        SettingsButton {
            visible: !!root.sync && !!root.sync.networkStartFailed
            text: qsTr("Network settings") + " ↗"
            onClicked: root.openNetworkSettings()
        }
        Note {
            text: root.settingsFailed ? qsTr("Open network settings manually.") : ""
        }
        SettingsButton {
            objectName: "deviceSyncRetryButton"
            visible: root.sync !== null && root.sync.startErrorMessage.length > 0
            text: qsTr("Try Again")
            onClicked: root.sync.retryStart()
        }

        Rectangle {
            visible: root.on
            width: parent.width - 2 * ComponentTokens.settingsContentPadding
            height: identity.implicitHeight + 24
            color: ComponentTokens.settingsCard
            radius: SemanticTokens.radiusMedium
            border.color: ComponentTokens.settingsControlEdge

            Column {
                id: identity
                x: 12
                y: 12
                width: parent.width - 24
                spacing: 8
                SettingsRow {
                    width: parent.width
                    label: qsTr("This device") + "  ·  " + (root.on ? root.sync.fingerprint : "")
                    FieldBox {
                        id: deviceNameField
                        objectName: "deviceSyncNameField"
                        width: parent.width
                        anchors.verticalCenter: parent.verticalCenter
                        accessibleName: qsTr("This device's name")
                        text: root.on ? root.sync.deviceName : ""
                        input.maximumLength: 64
                        input.onEditingFinished: {
                            if (!root.on) return
                            if (deviceNameField.text.trim().length > 0)
                                root.sync.deviceName = deviceNameField.text.trim()
                            deviceNameField.text = Qt.binding(function() { return root.on ? root.sync.deviceName : "" })
                        }
                    }
                }
                Note {
                    width: parent.width
                    objectName: "deviceSyncDiscoveryWarning"
                    text: root.checking ? qsTr("Checking network…")
                        : !root.limited ? qsTr("●  Device discovery active")
                        : Qt.platform.os === "osx"
                          ? qsTr("Discovery limited. Allow SnapTray in Privacy & Security → Local Network.")
                          : Qt.platform.os === "windows"
                            ? qsTr("Discovery limited. Check that the firewall allows SnapTray on private networks.")
                            : qsTr("Discovery limited. Check your network and firewall.")
                    color: root.checking ? SemanticTokens.textSecondary
                         : root.limited ? SemanticTokens.textWarning : SemanticTokens.textSuccess
                }
                Flow {
                    width: parent.width
                    visible: root.limited || root.advanced
                    spacing: 8
                    SettingsButton {
                        text: qsTr("Network settings") + " ↗"
                        onClicked: root.openNetworkSettings()
                    }
                    SettingsButton {
                        text: qsTr("Try Again")
                        enabled: !root.checking
                        onClicked: root.recheck()
                    }
                }
            }
        }

        SettingsSection {
            visible: root.on
            title: qsTr("My Devices")
            description: qsTr("Your own computers. Pictures sent between them arrive without asking.")
        }

        Repeater {
            model: root.on ? root.otherDevices().sort((a, b) => Number(b.online) - Number(a.online)) : []
            DeviceRow {}
        }

        SettingsButton {
            objectName: "deviceSyncAddButton"
            visible: root.on
            primary: root.on && !root.sync.hasOtherDevices
            text: "+  " + qsTr("Pair device")
            onClicked: pairing.begin()
        }

        Note {
            visible: root.on && !pairing.visible && text.length > 0
            text: root.on ? root.sync.pairingMessage : ""
            color: root.on && root.sync.pairingMessageIsError ? SemanticTokens.textError : SemanticTokens.textSecondary
        }

        SettingsToggle {
            objectName: "deviceSyncAutoCopyToggle"
            trailingSwitch: true
            visible: root.on
            label: qsTr("Put pictures from my devices on the clipboard")
            description: qsTr("Off: a card shows the picture and you choose what to do. Either way it is added to the Library.")
            checked: root.sync ? root.sync.autoCopyToClipboard : false
            onToggled: function(checked) { root.sync.autoCopyToClipboard = checked }
        }

        // ── Receive from others ────────────────────────────────
        Disclosure {
            objectName: "deviceSyncReceiveSection"
            visible: root.on
            expanded: root.receiveExpanded
            text: qsTr("Receive from Others")
                + (root.on && root.sync.receiveSecondsRemaining > 0
                   ? "  ·  " + root.formatSeconds(root.sync.receiveSecondsRemaining) : "")
            onClicked: root.receiveExpanded = !root.receiveExpanded
        }
        Note {
            visible: root.on && root.receiveExpanded
            text: qsTr("Let people nearby send you a picture for a while. You accept each one; it is saved to the folder below and never copied automatically.")
        }

        SettingsCombo {
            id: receiveCombo
            objectName: "deviceSyncReceiveCombo"
            visible: root.on && root.receiveExpanded
            label: qsTr("Receive mode")
            model: {
                var choices = [{ text: qsTr("Off"), value: 0 }]
                var minutes = root.sync ? root.sync.receiveMinuteChoices : []
                for (let i = 0; i < minutes.length; ++i)
                    choices.push({ text: qsTr("%n minute(s)", "", minutes[i]), value: minutes[i] })
                return choices
            }
            currentIndex: {
                var minutes = root.on ? root.sync.receiveMinutes : 0
                for (let i = 0; i < model.length; ++i) {
                    if (model[i].value === minutes)
                        return i
                }
                return 0
            }
            onActivated: function(index) { root.sync.setReceiveMinutes(model[index].value) }
        }

        Note {
            visible: root.on && root.receiveExpanded && root.sync.receiveSecondsRemaining > 0
            text: root.on ? qsTr("Receiving for %1 more. Others see you as “%2 · %3”.")
                .arg(root.formatSeconds(root.sync.receiveSecondsRemaining))
                .arg(root.sync.deviceName).arg(root.sync.fingerprint) : ""
        }

        SettingsPathPicker {
            objectName: "deviceSyncReceivedFolder"
            visible: root.on && root.receiveExpanded
            label: qsTr("Save received pictures to")
            path: root.sync ? root.sync.receivedFolder : ""
            onBrowseClicked: root.sync.browseReceivedFolder()
        }

        Disclosure {
            visible: root.on
            expanded: root.advanced
            text: qsTr("Advanced")
            onClicked: root.advanced = !root.advanced
        }
        Repeater {
            model: root.on && root.advanced && root.sync.hasOtherDevices
                ? root.sync.devices.filter(device => device.isSelf) : []
            DeviceRow {}
        }
        // ── Advanced ───────────────────────────────────────────
        SettingsSection {
            visible: root.on && root.advanced
            description: qsTr("If devices cannot find each other, for example on networks that block discovery, connect to the other device's IP address. Find it in the other device's network settings.")
        }

        SettingsRow {
            visible: root.on && root.advanced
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

        // Append the result below the controls so a completed transfer never moves a button.
        Note {
            objectName: "deviceSyncLastSendError"
            text: root.on ? root.sync.lastSendError : ""
            color: SemanticTokens.textError
            Accessible.role: Accessible.StaticText
            Accessible.name: text
        }

        Note { id: addressResult; visible: root.on && root.advanced && text.length > 0 }

        Spacer {}
    }

    component SyncPopup: Popup {
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(440, parent ? parent.width - 32 : 440)
        padding: 20
        modal: true
        focus: true
        background: Rectangle {
            color: ComponentTokens.settingsCard
            border.color: ComponentTokens.settingsControlEdge
            radius: SemanticTokens.radiusMedium
        }
    }

    SyncPopup {
        id: removal
        objectName: "deviceSyncRemovalDialog"
        property string deviceId: ""
        readonly property var device: root.on && deviceId && root.sync.hasOtherDevices
            ? root.sync.devices.find(item => item.id === deviceId) : null

        function request(id) {
            deviceId = id
            if (device) open()
        }

        // Closing clears deviceId, so wait until the device binding has settled.
        onDeviceChanged: if (!device && visible) Qt.callLater(close)
        onOpened: cancelRemoval.forceActiveFocus()
        onClosed: deviceId = ""

        contentItem: Column {
            spacing: 12
            Note {
                objectName: "deviceSyncRemovalTarget"
                width: parent.width
                text: !removal.device ? "" : (removal.device.isSelf ? qsTr("This device") : removal.device.name)
                    + "  ·  " + removal.device.fingerprint
                color: SemanticTokens.textPrimary
                font.pixelSize: SemanticTokens.fontSizeBody
                font.weight: Font.DemiBold
            }
            Note {
                width: parent.width
                text: removal.device?.isSelf ? qsTr("Leave? This device will need to pair again.")
                                             : qsTr("Remove? It will need to pair again.")
                color: SemanticTokens.textPrimary
                font.pixelSize: SemanticTokens.fontSizeBody
            }
            Row {
                anchors.right: parent.right
                spacing: 8
                DialogButton {
                    id: cancelRemoval
                    text: qsTr("Cancel")
                    onClicked: removal.close()
                }
                DialogButton {
                    objectName: "deviceSyncConfirmRemoval"
                    text: removal.device?.isSelf ? qsTr("Leave") : qsTr("Remove")
                    border.color: SemanticTokens.statusError
                    enabled: !!removal.device
                    onClicked: {
                        const id = removal.deviceId
                        removal.close()
                        root.sync.removeDevice(id)
                    }
                }
            }
        }
    }

    SyncPopup {
        id: pairing
        objectName: "deviceSyncPairingDialog"
        closePolicy: Popup.NoAutoClose
        property bool entering: false
        property bool useAddress: false
        readonly property bool validAddress: !useAddress
            || (!!root.sync && root.sync.isPairingAddressValid(pairAddress.text))
        readonly property bool busy: root.on && root.sync.adding
        readonly property bool canDismiss: !busy || root.sync.canCancelAdding

        function begin() {
            useAddress = false
            pairAddress.text = ""
            codeField.text = ""
            entering = root.sync.hasOtherDevices || busy
            open()
            if (entering) {
                if (!busy) root.sync.cancelAdding()
                codeField.input.forceActiveFocus()
            } else if (!root.sync.joiningCode)
                root.sync.startJoining()
        }

        function dismiss() {
            if (!canDismiss || (busy && !root.sync.cancelAdding())) return
            if (root.on && root.sync.joiningCode) root.sync.cancelJoining()
            close()
        }

        function submit() {
            if (visible && !busy && !validAddress) {
                pairAddress.input.forceActiveFocus()
                return
            }
            if (visible && !busy && pairButton.enabled)
                root.sync.addDevice(codeField.text.replace(/\s/g, ""), useAddress ? pairAddress.text : "")
        }

        contentItem: Column {
            spacing: 14
            Keys.onEscapePressed: if (pairing.canDismiss) pairing.dismiss()
            Text {
                text: qsTr("Pair device")
                color: SemanticTokens.textPrimary
                font.family: SemanticTokens.fontFamily
                font.pixelSize: 18
                font.weight: Font.DemiBold
            }
            Flow {
                visible: root.on && !root.sync.hasOtherDevices
                width: parent.width
                spacing: 8
                SettingsButton {
                    objectName: "deviceSyncJoinButton"
                    text: qsTr("Show code")
                    primary: !pairing.entering
                    enabled: !pairing.busy && root.on
                    onClicked: {
                        if (root.sync.joiningCode) return
                        pairing.entering = false
                        root.sync.startJoining()
                    }
                }
                SettingsButton {
                    text: qsTr("Enter code")
                    primary: pairing.entering
                    enabled: !pairing.busy
                    onClicked: {
                        if (pairing.entering) {
                            codeField.input.forceActiveFocus()
                            return
                        }
                        root.sync.cancelJoining()
                        pairing.entering = true
                        codeField.input.forceActiveFocus()
                    }
                }
            }
            Note {
                width: parent.width
                font.pixelSize: SemanticTokens.fontSizeBody
                text: pairing.entering ? qsTr("Code from the other device")
                    : qsTr("On the other computer, select Pair device → Enter code.")
            }
            Text {
                objectName: "deviceSyncJoiningCode"
                visible: !pairing.entering && text.length > 0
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
            Note {
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                visible: !pairing.entering && root.on && root.sync.joiningCode.length > 0
                text: qsTr("Expires in %1").arg(root.formatSeconds(root.on ? root.sync.joiningSecondsRemaining : 0))
            }
            FieldBox {
                id: codeField
                height: 40
                input.font.pixelSize: 20
                input.font.letterSpacing: 3
                input.horizontalAlignment: TextInput.AlignHCenter
                objectName: "deviceSyncCodeField"
                width: parent.width
                visible: pairing.entering
                enabled: !pairing.busy
                accessibleName: qsTr("Code from the other device")
                placeholder: "123 456"
                input.inputMethodHints: Qt.ImhDigitsOnly
                input.validator: RegularExpressionValidator { regularExpression: /(?:\s*[0-9]){0,6}\s*/ }
                input.onTextEdited: {
                    const digits = codeField.text.replace(/\s/g, "")
                    if (digits.length === 6 && !pairing.useAddress)
                        Qt.callLater(function() {
                            if (!pairing.useAddress) pairing.submit()
                        })
                }
                onAccepted: pairing.submit()
            }
            SettingsButton {
                visible: pairing.entering
                enabled: !pairing.busy
                text: (pairing.useAddress ? "▾  " : "▸  ") + qsTr("Pair using IP address")
                onClicked: {
                    pairing.useAddress = !pairing.useAddress
                    if (pairing.useAddress) pairAddress.input.forceActiveFocus()
                }
            }
            FieldBox {
                id: pairAddress
                objectName: "deviceSyncPairAddress"
                width: parent.width
                visible: pairing.entering && pairing.useAddress
                enabled: !pairing.busy
                accessibleName: qsTr("Connect to address")
                placeholder: "192.168.1.20"
                onAccepted: pairing.submit()
            }
            Note {
                objectName: "deviceSyncPairingMessage"
                width: parent.width
                readonly property bool invalid: pairing.entering && !pairing.validAddress
                    && pairAddress.text.trim().length > 0
                text: invalid ? qsTr("Enter an IPv4 address, like 192.168.1.20.")
                              : root.on ? root.sync.pairingMessage : ""
                color: invalid || (root.on && root.sync.pairingMessageIsError)
                    ? SemanticTokens.textError : SemanticTokens.textSecondary
            }
            SettingsButton {
                visible: root.on && !pairing.busy && (root.limited || root.sync.pairingMessageIsError)
                text: qsTr("Network settings") + " ↗"
                onClicked: root.openNetworkSettings()
            }
            Note {
                width: parent.width
                text: root.settingsFailed ? qsTr("Open network settings manually.") : ""
            }
            Flow {
                width: parent.width
                spacing: 8
                SettingsButton {
                    text: qsTr("Cancel")
                    enabled: pairing.canDismiss
                    onClicked: pairing.dismiss()
                }
                SettingsButton {
                    id: pairButton
                    objectName: "deviceSyncPairButton"
                    visible: pairing.entering
                    enabled: root.on && pairing.entering && !pairing.busy
                        && codeField.text.replace(/\s/g, "").length === 6
                        && pairing.validAddress
                    primary: true
                    text: pairing.busy ? qsTr("Pairing…") : qsTr("Pair")
                    onClicked: pairing.submit()
                }
            }
        }
    }

    Connections {
        target: root.sync
        enabled: root.sync !== null
        function onPairingMessageChanged() {
            if (!root.sync.adding && root.sync.pairingMessage.length > 0 && !root.sync.pairingMessageIsError)
                pairing.close()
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
            root.settingsFailed = false
            root.returningFromSettings = false
            if (root.sync.running)
                checkTimer.start()
            else {
                checkTimer.stop()
                pairing.close()
            }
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
