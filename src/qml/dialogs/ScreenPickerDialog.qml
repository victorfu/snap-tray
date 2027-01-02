pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import SnapTrayQml

DialogBase {
    id: root

    property var viewModel: null
    property bool expanded: false
    property bool summaryOnly: vm && vm.summaryOnly
    readonly property var vm: viewModel || null
    readonly property int cardGap: 12
    readonly property int screenCount: viewModel ? viewModel.screens.length : 0
    readonly property var deviceOptions: buildDeviceOptions()

    function buildDeviceOptions() {
        const options = [
            {
                text: qsTr("System Default"),
                value: ""
            }
        ];
        const devices = viewModel ? viewModel.inputDevices : [];
        for (let i = 0; i < devices.length; i++)
            options.push(devices[i]);
        return options;
    }

    function deviceIndex(deviceId) {
        for (let i = 0; i < deviceOptions.length; i++) {
            if (deviceOptions[i].value === deviceId)
                return i;
        }
        return 0;
    }

    // Load devices after the dialog is on screen so it never opens late.
    function loadDevicesIfNeeded() {
        if (viewModel && !viewModel.devicesLoaded)
            viewModel.loadDevices();
    }
    Component.onCompleted: Qt.callLater(root.loadDevicesIfNeeded)

    compactHeader: true
    title: qsTr("Recording setup")
    property real availableScreenWidth: Screen.desktopAvailableWidth
    property real availableScreenHeight: Screen.desktopAvailableHeight
    readonly property int screenMargin: 80
    readonly property int gutter: width < 480 ? 14 : 20
    // On very short screens the privacy summary alone can consume the viewport.
    // Use one scroll chain for settings, disclosure and explicit confirmation.
    readonly property bool scrollFooter: availableScreenHeight < 360
    readonly property bool shortWindow: availableScreenHeight < 820
    readonly property bool inlineAudio: width >= 640 && vm && vm.devicesLoaded && !vm.waiting && !vm.deviceMissing && (!vm.microphoneTestActive || vm.listening)
    readonly property bool mic: vm && vm.microphoneEnabled && vm.outputHasAudio
    readonly property bool keys: vm && vm.editMode && vm.recordShortcutKeys
    readonly property var target: vm && vm.selectedIndex >= 0 ? vm.screens[vm.selectedIndex] : null
    readonly property var reader: vm && vm.prompterDisplay >= 0 ? vm.screens[vm.prompterDisplay] : null
    readonly property string rangeText: {
        if (!vm || !vm.preselectArea) return qsTranslate("RecordingAreaSelector", "Full Screen")
        return vm.editMode ? qsTr("The whole screen is still recorded; the preview opens cropped to the area.")
                           : qsTr("Only the area is recorded.")
    }
    readonly property string keyText: {
        if (!vm) return ""
        if (vm.editMode && !vm.keyRecordingSupported) return qsTr("Not available on this system yet")
        if (!keys) return qsTr("Keys off for this recording")
        const permission = vm.needsKeyPermission ? qsTr("Permission required at start") + " · " : ""
        return permission + (vm.recordTypedText
            ? qsTr("Every key, including what you type. Do not use while entering passwords.")
            : qsTranslate("RecordingSettings", "Shortcuts only"))
    }
    dialogWidth: Math.min(Math.max(300, availableScreenWidth - 32), screenCount > 1 ? 704 : 560)

    function dismiss() {
        if (viewModel)
            viewModel.cancel();
        else if (root.Window.window)
            root.Window.window.close();
    }
    onCloseRequested: {
        if (vm && vm.identifying)
            vm.hideMarkers();
        else
            dismiss();
    }
    function focusAdvanced(keys) {
        summaryOnly = false;
        expanded = true;
        Qt.callLater(function () {
            if (!root || !root.Window.window)
                return;
            root.revealRequested(keys);
        });
    }
    signal revealRequested(bool keys)
    Connections {
        target: root.vm
        function onSelectionChanged() {
            if (root.vm && (root.vm.deviceMissing || root.vm.selectedIndex < 0))
                root.summaryOnly = false;
        }
        function onPrompterChanged() {
            if (root.vm && root.vm.prompterError && !root.expanded)
                root.focusAdvanced(false);
        }
    }

    component Note: Text {
        width: parent.width
        textFormat: Text.PlainText
        font.family: SemanticTokens.fontFamily
        font.pixelSize: DesignSystem.fontSizeSmallBody
        color: SemanticTokens.textSecondary
        wrapMode: Text.Wrap
        Accessible.name: text
    }
    component Divider: Rectangle {
        width: parent.width
        height: 1
        color: ComponentTokens.settingsDivider
    }

    headerActions: Component {
        Row {
            spacing: 8
            DialogButton {
                id: identify
                objectName: "setupIdentify"
                height: 32
                visible: root.screenCount > 1
                text: qsTr("Identify displays")
                onClicked: {
                    forceActiveFocus();
                    if (root.vm.identifying)
                        root.vm.hideMarkers();
                    else
                        root.vm.identify();
                }
            }
            DialogButton {
                visible: root.summaryOnly && !root.keys
                text: qsTr("Change")
                height: 32
                onClicked: root.summaryOnly = false
            }
            SettingsButton {
                width: 32
                Accessible.name: qsTr("Cancel")
                onClicked: root.dismiss()
                SvgIcon {
                    anchors.centerIn: parent
                    source: "qrc:/icons/icons/close.svg"
                    color: SemanticTokens.iconColor
                    iconSize: ComponentTokens.iconSizeMenu
                }
            }
        }
    }
    contentItem: Component {
        Item {
            // Leave 16 logical pixels below a short window. A 360px work
            // area then fits 344px exactly at 1x, 1.25x, 1.5x and 2x.
            readonly property int bottomInset: root.availableScreenHeight < 480 ? 16 : root.screenMargin
            readonly property int room: Math.max(48, root.availableScreenHeight - 48 - root.footerHeight - bottomInset)
            implicitHeight: root.summaryOnly && !root.scrollFooter ? 0 : Math.min(setupScroller.contentHeight + 4, room)
            visible: !root.summaryOnly || root.scrollFooter
            Flickable {
                id: setupScroller
                objectName: "setupScroller"
                anchors.fill: parent
                anchors.leftMargin: root.gutter
                anchors.rightMargin: root.gutter
                contentWidth: width
                contentHeight: footerInScroll.y + footerInScroll.height + 12
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar {
                    policy: ScrollBar.AsNeeded
                }
                function reveal(item) {
                    for (let node = item; node; node = node.parent) {
                        if (node !== contentColumn && node !== footerInScroll)
                            continue;
                        const y = item.mapToItem(contentColumn, 0, 0).y;
                        if (y < contentY + 4)
                            contentY = Math.max(0, y - 4);
                        else if (y + item.height + 4 > contentY + height)
                            contentY = y + item.height + 4 - height;
                        return;
                    }
                }
                Connections {
                    target: root.Window.window
                    function onActiveFocusItemChanged() {
                        if (root.Window.window)
                            setupScroller.reveal(root.Window.window.activeFocusItem);
                    }
                }
                Connections {
                    target: root
                    function onRevealRequested(keys) {
                        const row = keys ? (typed.visible ? typed : shortcuts) : prompterDisplay;
                        row.nextItemInFocusChain().forceActiveFocus();
                        setupScroller.reveal(row);
                    }
                }
                Column {
                    id: contentColumn
                    width: setupScroller.width
                    visible: !root.summaryOnly
                    spacing: root.shortWindow ? 3 : 6
                    Rectangle {
                        width: parent.width
                        height: displays.implicitHeight + 16
                        radius: ComponentTokens.settingsCardRadius
                        color: ComponentTokens.settingsSidebarBg
                        Flow {
                            id: displays
                            x: 8
                            y: 8
                            width: parent.width - 16
                            spacing: root.cardGap
                            readonly property int columns: width < 360 ? 1 : Math.min(3, Math.max(1, root.screenCount))
                            Repeater {
                                id: cards
                                model: root.vm ? root.vm.screens : []
                                delegate: AbstractButton {
                                    id: card
                                    required property var modelData
                                    required property int index
                                    objectName: "setupScreen" + index
                                    readonly property bool selected: root.vm && root.vm.selectedIndex === index
                                    readonly property bool single: root.screenCount === 1
                                    width: Math.floor((displays.width - root.cardGap * (displays.columns - 1)) / displays.columns)
                                    height: imageFrame.height + (single ? 0 : 46)
                                    activeFocusOnTab: true
                                    hoverEnabled: true
                                    Accessible.role: Accessible.RadioButton
                                    Accessible.name: modelData.tooltip
                                    Accessible.checkable: true
                                    Accessible.checked: selected
                                    ToolTip.visible: hovered
                                    ToolTip.delay: 600
                                    ToolTip.text: modelData.tooltip
                                    onClicked: {
                                        forceActiveFocus();
                                        root.vm.selectScreen(index);
                                    }
                                    Keys.onPressed: function (event) {
                                        const delta = event.key === Qt.Key_Right ? 1 : event.key === Qt.Key_Left ? -1
                                            : event.key === Qt.Key_Up ? -displays.columns
                                            : event.key === Qt.Key_Down ? displays.columns : 0
                                        if (!delta && event.key !== Qt.Key_Return && event.key !== Qt.Key_Enter)
                                            return;
                                        event.accepted = true;
                                        const next = cards.itemAt(index + delta);
                                        if (next && !event.isAutoRepeat) {
                                            next.forceActiveFocus()
                                            root.vm.selectScreen(index + delta)
                                        }
                                    }
                                    background: Rectangle {
                                        id: imageFrame
                                        width: card.width
                                        height: card.single ? 52 : Math.round(Math.min(root.shortWindow ? 94 : 180, width * 9 / 16))
                                        radius: 10
                                        color: ComponentTokens.settingsRaised
                                        border.color: card.selected ? ComponentTokens.settingsControlFill : card.hovered ? ComponentTokens.settingsControlEdge : ComponentTokens.settingsDivider
                                        border.width: card.selected ? 2 : 1
                                        Image {
                                            anchors.fill: parent
                                            anchors.margins: 4
                                            visible: !card.single && card.modelData.hasThumbnail
                                            fillMode: Image.PreserveAspectFit
                                            source: visible && root.vm ? "image://dialog/" + card.modelData.thumbnailId + "?" + root.vm.thumbnailCacheBuster : ""
                                        }
                                        Note {
                                            anchors.centerIn: parent
                                            width: parent.width - 76
                                            horizontalAlignment: Text.AlignHCenter
                                            visible: card.single || !card.modelData.hasThumbnail
                                            text: card.single ? card.modelData.title + "\n" + card.modelData.detail : qsTr("Preview unavailable")

                                            maximumLineCount: 2
                                            elide: Text.ElideRight
                                        }
                                        Rectangle {
                                            x: 9
                                            y: 9
                                            width: 24
                                            height: 24
                                            visible: !card.single
                                            radius: 7
                                            color: ComponentTokens.buttonPrimaryBackground
                                            Text {
                                                anchors.centerIn: parent
                                                text: card.modelData.number
                                                color: ComponentTokens.buttonPrimaryText
                                                font.bold: true
                                            }
                                        }
                                        Rectangle {
                                            anchors.right: parent.right
                                            anchors.bottom: parent.bottom
                                            anchors.margins: 9
                                            width: 24
                                            height: 24
                                            radius: 12
                                            visible: card.selected
                                            color: ComponentTokens.buttonPrimaryBackground
                                            Text {
                                                anchors.centerIn: parent
                                                text: "✓"
                                                color: ComponentTokens.buttonPrimaryText
                                            }
                                        }
                                        FocusFrame {
                                            showFocus: card.activeFocus
                                        }
                                    }
                                    contentItem: Column {
                                        visible: !card.single
                                        topPadding: imageFrame.height + 4
                                        spacing: 2
                                        Note {
                                            text: card.modelData.title
                                            color: SemanticTokens.textPrimary
                                            font.weight: Font.DemiBold
                                            horizontalAlignment: Text.AlignHCenter
                                        }
                                        Note {
                                            text: card.modelData.detail
                                            maximumLineCount: 1
                                            elide: Text.ElideMiddle
                                            horizontalAlignment: Text.AlignHCenter
                                        }
                                    }
                                }
                            }
                        }
                    }

                    Item {
                        width: parent.width
                        height: root.inlineAudio ? micToggle.height : audioRows.implicitHeight + micToggle.height
                        SettingsToggle {
                            id: micToggle
                            trailingSwitch: true
                            objectName: "setupMicrophoneToggle"
                            width: parent.width
                            label: qsTr("Microphone")
                            description: root.viewModel && !root.viewModel.outputHasAudio ? qsTr("Not recorded with the current output format") : ""
                            enabled: root.viewModel ? root.viewModel.outputHasAudio : false
                            checked: root.viewModel ? root.viewModel.microphoneEnabled : false
                            onToggled: function (checked) {
                                root.viewModel.microphoneEnabled = checked;
                            }
                        }

                        Flow {
                            id: audioRows
                            spacing: 8
                            width: root.inlineAudio ? parent.width - 220 : parent.width
                            anchors.right: parent.right
                            anchors.rightMargin: root.inlineAudio ? 52 : 0
                            y: root.inlineAudio ? 3 : micToggle.height
                            SettingsCombo {
                                id: inputControl
                                trailingControl: true
                                objectName: "setupDeviceCombo"
                                width: root.inlineAudio ? Math.max(120, parent.width - testFlow.width - 10) : parent.width
                                label: root.inlineAudio ? "" : qsTr("Input device")
                                accessibleName: qsTr("Input device")
                                labelWidth: root.inlineAudio ? 0 : preferredLabelWidth
                                controlWidth: root.inlineAudio ? width : 0
                                model: root.deviceOptions
                                currentIndex: root.deviceIndex(root.viewModel ? root.viewModel.selectedDevice : "")
                                visible: root.viewModel ? (root.mic && root.viewModel.devicesLoaded) : false
                                onActivated: function (index) {
                                    root.viewModel.selectedDevice = root.deviceOptions[index].value;
                                }
                            }

                            Flow {
                                id: testFlow
                                objectName: "setupMicrophoneTest"
                                width: root.inlineAudio ? testButton.width + (root.vm && root.vm.listening ? meter.width + 8 : 0) : parent.width
                                spacing: 8
                                visible: root.mic
                                DialogButton {
                                    id: testButton
                                    objectName: "setupMicrophoneTestButton"
                                    height: 30
                                    enabled: root.vm && root.vm.devicesLoaded && !root.vm.waiting
                                    text: {
                                        if (!root.vm || !root.vm.devicesLoaded) return "…"
                                        if (root.vm.listening) return qsTr("Stop Test")
                                        if (root.vm.waiting) return root.vm.microphoneTestStatus
                                        return root.vm.deviceMissing || root.vm.microphoneTestActive
                                            ? qsTr("Retry") : qsTr("Test Microphone")
                                    }
                                    onClicked: {
                                        if (root.vm.deviceMissing) {
                                            root.vm.stopMicrophoneTest();
                                            root.vm.loadDevices();
                                        } else
                                            root.vm.toggleMicrophoneTest();
                                    }
                                }
                                Row {
                                    id: meter
                                    objectName: "setupMicrophoneLevel"
                                    height: 30
                                    spacing: 4
                                    visible: root.vm && root.vm.listening
                                    Accessible.role: Accessible.ProgressBar
                                    Accessible.name: qsTr("Microphone level")
                                    Repeater {
                                        model: 16
                                        Rectangle {
                                            required property int index
                                            anchors.verticalCenter: parent.verticalCenter
                                            width: 4
                                            height: 15
                                            radius: 2
                                            color: root.vm && root.vm.microphoneLevel * 16 > index ? ComponentTokens.settingsControlFill : ComponentTokens.settingsDivider
                                        }
                                    }
                                }
                                Note {
                                    visible: !root.inlineAudio && text.length > 0
                                    text: {
                                        if (!root.vm || root.vm.waiting) return ""
                                        if (root.vm.microphoneTestStatus) return root.vm.microphoneTestStatus
                                        return root.vm.deviceMissing ? qsTranslate("SnapTray::ScreenPickerViewModel", "Selected microphone not found") : ""
                                    }
                                }
                            }
                        }
                    }
                    Divider {}
                    SettingsToggle {
                        trailingSwitch: true
                        objectName: "setupSystemAudioToggle"
                        width: parent.width
                        label: qsTr("System audio")
                        description: root.viewModel && root.viewModel.devicesLoaded && !root.viewModel.systemAudioSupported ? qsTr("Not supported on this system") : ""
                        enabled: root.viewModel ? (root.viewModel.outputHasAudio && root.viewModel.systemAudioSupported) : false

                        checked: root.viewModel ? root.viewModel.systemAudioEnabled : false
                        onToggled: function (checked) {
                            root.viewModel.systemAudioEnabled = checked;
                        }
                    }

                    Text {
                        width: parent.width
                        wrapMode: Text.Wrap
                        text: root.viewModel ? root.viewModel.audioNote : ""
                        visible: text !== ""
                        font.pixelSize: SemanticTokens.fontSizeCaption
                        font.family: SemanticTokens.fontFamily
                        color: SemanticTokens.textWarning
                    }

                    Divider {}
                    SettingsToggle {
                        trailingSwitch: true
                        objectName: "setupPreselectAreaToggle"
                        width: parent.width
                        label: qsTr("Choose an area first")
                        checked: root.viewModel ? root.viewModel.preselectArea : false
                        onToggled: function (checked) {
                            root.viewModel.preselectArea = checked;
                        }
                    }

                    Divider {}
                    SettingsSegments {
                        stacked: width < 500
                        objectName: "setupRecordingMode"
                        width: parent.width
                        label: qsTr("After recording")
                        visible: root.viewModel ? root.viewModel.recordingModeSupported : false
                        model: [
                            {
                                text: qsTr("Edit in the preview"),
                                value: true
                            },
                            {
                                text: qsTr("Save right away"),
                                value: false
                            }
                        ]
                        currentIndex: root.viewModel && root.viewModel.editMode ? 0 : 1
                        onActivated: function (index) {
                            root.viewModel.editMode = index === 0;
                        }
                    }

                    SettingsCombo {
                        trailingControl: true
                        objectName: "setupQuickSaveAction"
                        width: parent.width
                        label: qsTr("After saving")
                        visible: root.viewModel ? !root.viewModel.editMode : false
                        model: [
                            {
                                text: qsTr("Do nothing"),
                                value: 0
                            },
                            {
                                text: qsTr("Copy the file"),
                                value: 1
                            },
                            {
                                text: qsTr("Show in folder"),
                                value: 2
                            }
                        ]
                        currentIndex: root.viewModel ? root.viewModel.quickSaveAction : 0
                        onActivated: function (index) {
                            root.viewModel.quickSaveAction = index;
                        }
                    }

                    Divider {}
                    DialogButton {
                        id: advanced
                        objectName: "setupAdvanced"
                        style: "ghost"
                        height: 32
                        text: qsTr("More options") + (root.expanded ? "  ⌃" : "  ⌄")
                        Accessible.expanded: root.expanded
                        onClicked: {
                            root.expanded = !root.expanded;
                            Qt.callLater(function () {
                                if (advanced && root.expanded)
                                    setupScroller.contentY = Math.min(advanced.y, Math.max(0, setupScroller.contentHeight - setupScroller.height));
                            });
                        }
                    }
                    Column {
                        objectName: "recordingSetup"
                        width: parent.width
                        spacing: 8
                        visible: root.expanded
                        SettingsCombo {
                            id: prompterDisplay
                            trailingControl: true
                            width: parent.width
                            label: qsTr("Teleprompter display")
                            enabled: (root.vm && root.vm.prompterLost) || model.some(entry => entry.value >= 0 && !entry.disabled)
                            minimumPopupWidth: Math.max(0, width - 170)
                            Connections {
                                target: root.vm
                                function onScreensChanged() { prompterDisplay.dismissPopup() }
                            }
                            stacked: width < 500
                            model: [
                                {
                                    text: qsTr("Off"),
                                    value: -1
                                }
                            ].concat(root.viewModel && root.viewModel.screens ? root.viewModel.screens.map((s, i) => ({
                                        text: s.title + " · " + s.name + (i === root.vm.selectedIndex ? " · " + qsTr("Record Screen") : ""),
                                        value: i,
                                        disabled: !root.vm.canPromptOn(i)
                                    })) : [])
                            currentIndex: root.vm && root.vm.prompterLost ? -1 : root.vm ? root.vm.prompterDisplay + 1 : 0
                            customText: qsTr("The teleprompter requires a separate display.")
                            onActivated: index => {
                                if (!model[index].disabled)
                                    root.vm.prompterDisplay = index - 1;
                            }
                        }
                        Text {
                            width: parent.width
                            wrapMode: Text.Wrap
                            text: root.viewModel && root.viewModel.prompterError
                                ? root.viewModel.prompterError : qsTr("The teleprompter requires a separate display.")

                            color: root.vm && root.vm.prompterError ? SemanticTokens.textError : SemanticTokens.textSecondary
                            font.pixelSize: SemanticTokens.fontSizeCaption
                        }
                        SettingsToggle {
                            id: previewScript
                            trailingSwitch: true
                            objectName: "setupPreviewScript"
                            width: parent.width
                            visible: prompterDisplay.currentIndex > 0
                            enabled: scriptEditor.length > 0
                            label: qsTr("Preview script")
                            onToggled: value => checked = value
                            onVisibleChanged: if (!visible)
                                checked = false
                        }

                        RecordingPrompterView {
                            objectName: "setupScriptReader"
                            width: parent.width
                            height: 180
                            visible: previewScript.visible && previewScript.checked
                            script: visible ? scriptEditor.text : ""
                            fontPixels: root.vm ? root.vm.prompterFontSize : 28
                            onFontPixelsChanged: if (root.viewModel)
                                root.viewModel.prompterFontSize = fontPixels
                        }

                        ScrollView {
                            id: scriptBox
                            objectName: "prompterScriptBox"
                            width: parent.width
                            height: 120
                            visible: prompterDisplay.currentIndex > 0 && !previewScript.checked
                            clip: true
                            TextArea {
                                id: scriptEditor
                                objectName: "setupScriptEditor"
                                Component.onCompleted: if (root.vm) text = root.vm.prompterScript
                                placeholderText: qsTr("Type or paste your script for this recording")
                                Accessible.name: placeholderText
                                wrapMode: TextEdit.Wrap
                                textFormat: TextEdit.PlainText
                                color: SemanticTokens.textPrimary
                                background: Rectangle {
                                    color: SemanticTokens.backgroundElevated
                                }
                                onTextChanged: if (root.viewModel)
                                    root.viewModel.prompterScript = text
                                onActiveFocusChanged: if (root.viewModel)
                                    root.viewModel.setEditingScript(activeFocus)
                            }
                        }

                        SettingsToggle {
                            id: shortcuts
                            trailingSwitch: true
                            objectName: "setupRecordKeysToggle"
                            width: parent.width
                            label: qsTr("Record shortcut keys")
                            description: {
                                if (!root.vm || !root.vm.keyRecordingSupported)
                                    return qsTr("Not available on this system yet")
                                if (!root.vm.editMode)
                                    return qsTr("Edit mode only: quick mode keeps no editing tracks.")
                                if (Qt.platform.os === "windows")
                                    return qsTr("For shortcut hints in the preview: keys held with Ctrl, Alt or Win, and keys like Enter or Esc.")
                                if (Qt.platform.os === "osx")
                                    return qsTr("For shortcut hints in the preview: keys held with Control, Option or Command, and keys like Enter or Esc.")
                                return qsTr("For shortcut hints in the preview: keys held with Ctrl, Alt or Super, and keys like Enter or Esc.")
                            }
                            enabled: root.viewModel ? (root.viewModel.keyRecordingSupported && root.viewModel.editMode) : false
                            checked: root.keys
                            onToggled: function (checked) {
                                root.viewModel.recordShortcutKeys = checked;
                            }
                        }

                        SettingsToggle {
                            id: typed
                            trailingSwitch: true
                            objectName: "setupRecordTypedTextToggle"
                            width: parent.width
                            visible: root.viewModel ? (root.viewModel.recordShortcutKeys && root.viewModel.editMode) : false
                            label: qsTr("Also record typed text")
                            description: qsTr("Every key, including what you type. Do not use while entering passwords.")
                            checked: root.viewModel ? root.viewModel.recordTypedText : false
                            onToggled: function (checked) {
                                root.viewModel.recordTypedText = checked;
                            }
                        }

                        SettingsToggle {
                            trailingSwitch: true
                            width: parent.width
                            visible: root.viewModel && root.viewModel.editMode
                            label: qsTr("Automatically add zooms")
                            checked: root.viewModel ? root.viewModel.autoZoomOnOpen : false
                            onToggled: function (checked) {
                                root.viewModel.autoZoomOnOpen = checked;
                            }
                        }

                        Text {
                            objectName: "setupRecordingModeNote"
                            width: parent.width
                            wrapMode: Text.Wrap
                            visible: root.viewModel ? root.viewModel.recordingModeSupported : false
                            text: root.viewModel && root.viewModel.editMode ? qsTr("Edit mode: trim, crop and add effects in the preview, then save. Pointer, window and key tracks are kept for editing.") : qsTr("Quick mode: the file is saved in its final format as soon as you stop, with no preview and no editing tracks.")
                            font.pixelSize: SemanticTokens.fontSizeCaption
                            font.family: SemanticTokens.fontFamily
                            color: SemanticTokens.textSecondary
                        }
                    }
                }
                Loader {
                    id: footerInScroll
                    active: root.scrollFooter
                    y: root.summaryOnly ? 0 : contentColumn.implicitHeight
                    x: -root.gutter
                    width: root.width
                    sourceComponent: root.setupActions
                }
            }
        }
    }
    readonly property Component emptyFooter: Component { Item { implicitHeight: 0 } }
    buttonBar: scrollFooter ? emptyFooter : setupActions
    readonly property Component setupActions: Component {
        Column {
            width: root.width
            spacing: 6
            Rectangle {
                width: parent.width - 2 * root.gutter
                x: root.gutter
                height: info.implicitHeight + 16
                radius: 10
                color: ComponentTokens.settingsSidebarActiveItem
                Column {
                    id: info
                    x: 10
                    y: 8
                    width: parent.width - 20
                    spacing: 3
                    Note {
                        objectName: "setupTarget"
                        horizontalAlignment: Text.AlignHCenter
                        color: SemanticTokens.textPrimary
                        font.weight: Font.DemiBold
                        text: (root.target ? root.target.title : qsTr("Choose a screen to start recording"))
                            + (root.reader ? "   ·   " + qsTr("Teleprompter display") + " " + root.reader.title : "")
                            + "   ·   " + root.rangeText
                    }
                    Note {
                        objectName: "setupOutputSummary"
                        horizontalAlignment: Text.AlignHCenter
                        text: root.vm ? root.vm.outputSummary : ""
                    }
                    Note {
                        visible: root.vm && root.vm.editMode
                        horizontalAlignment: Text.AlignHCenter
                        text: root.vm && root.vm.keepProjects
                            ? qsTranslate("RecordingPrivacy", "Editable projects keep the original recording and any recorded keys.")
                            : qsTranslate("RecordingPrivacy", "Without an editable project, saving deletes the temporary recording and its key data.")
                    }
                    Rectangle {
                        width: parent.width
                        height: privacyRow.height + (root.keys ? 10 : 0)
                        radius: 7
                        color: root.keys && root.vm.recordTypedText ? (SemanticTokens.isDarkMode ? "#463421" : "#FFF3E0") : "transparent"

                        Row {
                            id: privacyRow
                            anchors.centerIn: parent
                            width: parent.width - 12
                            spacing: 6
                            SvgIcon {
                                visible: root.keys
                                anchors.verticalCenter: parent.verticalCenter
                                iconSize: 16
                                source: "qrc:/icons/icons/keyboard.svg"
                                color: privacy.color
                            }
                            Note {
                                id: privacy
                                objectName: "setupPrivacy"
                                anchors.verticalCenter: parent.verticalCenter
                                horizontalAlignment: Text.AlignHCenter
                                width: parent.width - (root.keys ? change.width + 28 : 0)
                                color: root.keys && root.vm.recordTypedText ? (SemanticTokens.isDarkMode ? "#FFD294" : "#794000") : SemanticTokens.textPrimary
                                text: root.keyText
                            }
                            DialogButton {
                                id: change
                                visible: root.keys
                                text: qsTr("Change")
                                height: 28
                                onClicked: root.focusAdvanced(true)
                            }
                        }
                    }
                }
            }
            Divider {}
            Flow {
                width: parent.width - 2 * root.gutter
                x: root.gutter
                spacing: 8
                bottomPadding: 10
                Column {
                    visible: !root.summaryOnly
                    width: parent.width - actions.width >= 238 ? parent.width - actions.width - 8 : parent.width
                    SettingsToggle {
                        objectName: "setupShowBeforeRecordingToggle"
                        width: parent.width
                        trailingSwitch: true
                        label: qsTr("Show this setup before every recording")
                        checked: root.vm && root.vm.showSetupBeforeRecording
                        onToggled: checked => root.vm.showSetupBeforeRecording = checked
                    }
                    Note {
                        text: qsTr("Settings are saved automatically")
                    }
                }
                Row {
                    id: actions
                    spacing: 8
                    DialogButton {
                        id: cancelAction
                        text: qsTr("Cancel")
                        onClicked: root.dismiss()
                    }
                    DialogButton {
                        objectName: "setupStartButton"
                        text: root.vm && root.vm.preselectArea ? qsTr("Next: Select area") : qsTr("Start Recording")
                        enabled: root.vm && root.vm.canStart
                        style: "primary"
                        width: Math.min(implicitWidth, root.width - root.gutter * 2 - cancelAction.width - 8)
                        onClicked: {
                            root.vm.confirm()
                            if (root.vm && root.vm.prompterError) root.focusAdvanced(false)
                        }
                    }
                }
            }
        }
    }
}
