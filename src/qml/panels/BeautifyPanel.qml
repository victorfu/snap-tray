import QtQuick
import QtQuick.Controls.Basic
import SnapTrayQml

// Beautify (#227): results first. Named styles and backgrounds come before the
// pixel controls, which sit under a collapsible Customize. Names and order
// follow the recording editor's Canvas (Background, Padding, Corners, Shadow,
// Aspect ratio).
Item {
    id: root

    property bool studio: false
    property bool regionMode: false
    property var studioToolbar: null
    property real zoom: 1
    property bool compare: false
    Shortcut {
        sequences: [StandardKey.Undo]
        enabled: root.studio && root.visible && !root.confirming && !root.namingStyle && !!root.backend
        onActivated: root.backend.stepLook(-1)
    }
    Shortcut {
        sequences: [StandardKey.Redo]
        enabled: root.studio && root.visible && !root.confirming && !root.namingStyle && !!root.backend
        onActivated: root.backend.stepLook(1)
    }
    signal applyRequested(int tool)
    function startStudio() {
        compare = false
        zoom = 1
        backend.beginLookHistory()
        Qt.callLater(function() { if (root) scroller.contentY = 0 })
    }

    signal dragStarted()
    signal dragMoved(double deltaX, double deltaY)
    signal dragFinished()

    readonly property var backend: typeof beautifyBackend !== "undefined" ? beautifyBackend : null
    // Stays as left while the panel is reused in a session.
    property bool customizeExpanded: false
    // Naming a style to save (#227); Esc then cancels naming instead of closing.
    property bool namingStyle: false
    readonly property bool exportMenuVisible: exportMenu.visible
    function dismissExportMenu() {
        exportMenu.close()
        if (exportArrow.enabled)
            exportArrow.forceActiveFocus(Qt.PopupFocusReason)
    }

    function cancelNaming() {
        if (!styleNameInput.inputMethodComposing)
            finishNamingStyle(false)
    }

    // The saved style being renamed, or -1 while naming a new one. The index
    // follows the style by name when the list changes under it.
    property int renamingIndex: -1
    property string renamingName: ""
    property bool committingName: false
    readonly property bool nameTaken: root.namingStyle && root.renamingIndex >= 0 && root.backend
        ? root.backend.customStyleNameTaken(styleNameInput.text, root.renamingIndex)
        : false
    // A new name needs a free place (the list is shared with other panels and
    // the recording editor); a saved name is updated in place.
    readonly property bool wouldNotFit: root.namingStyle && root.renamingIndex < 0 && root.backend
        ? root.backend.customStylesFull && !root.backend.customStyleNameTaken(styleNameInput.text, -1)
        : false

    function startNamingStyle() {
        if (!root.backend || !root.backend.canSaveStyle || root.backend.customStylesFull)
            return
        root.renamingIndex = -1
        openNameField(root.backend.suggestedCustomStyleName())
    }

    function startRenamingStyle(index) {
        if (!root.backend || index < 0 || index >= root.backend.customStyleModel.length)
            return
        root.renamingIndex = index
        root.renamingName = root.backend.customStyleModel[index].name
        openNameField(root.renamingName)
    }

    function openNameField(text) {
        styleNameInput.text = text
        root.namingStyle = true
        styleNameInput.forceActiveFocus()
        styleNameInput.selectAll()
    }

    // Returns false (field stays open) when a save or rename is refused.
    function finishNamingStyle(save) {
        if (save && root.backend && styleNameInput.text.trim().length > 0) {
            if (root.renamingIndex < 0 && root.backend.customStyleNameTaken(styleNameInput.text)) {
                requestUpdate(styleNameInput.text, -1)
                return false
            }
            root.committingName = true
            const ok = root.renamingIndex >= 0
                ? root.backend.renameCustomStyle(root.renamingIndex, styleNameInput.text)
                : root.backend.saveCustomStyle(styleNameInput.text)
            root.committingName = false
            if (!ok)
                return false
        }
        var renamed = root.renamingIndex
        root.namingStyle = false
        root.renamingIndex = -1
        root.renamingName = ""
        if (renamed < 0 && saveStyleButton.visible)
            saveStyleButton.forceActiveFocus()
        else if (renamed < 0 && root.backend)
            renamed = root.backend.currentCustomStyle
        // Renaming rebuilds the cards; give focus back to the renamed one.
        if (renamed >= 0)
            Qt.callLater(function() {
                if (!savedRepeater) return
                const card = savedRepeater.itemAt(renamed)
                if (card)
                    card.forceActiveFocus()
            })
        return true
    }

    // Deleting a style (here or in another panel) moves the one being
    // renamed; follow it by name, and stop renaming if it is gone.
    Connections {
        target: root.backend
        function onCustomStylesChanged() {
            if (!root.namingStyle || root.renamingIndex < 0 || root.committingName)
                return
            var model = root.backend.customStyleModel
            var wanted = root.renamingName.toLowerCase()
            for (let i = 0; i < model.length; ++i) {
                if (model[i].name.toLowerCase() === wanted) {
                    root.renamingIndex = i
                    return
                }
            }
            root.renamingIndex = -1
            root.finishNamingStyle(false)
        }
    }

    readonly property int contentMargin: 16
    readonly property int swatchSize: 30
    readonly property int styleCardHeight: studio && wide ? 68 : 86
    readonly property int styleCardWidth: Math.floor((contentColumn.width - (styleRow.columns - 1) * 8) / styleRow.columns)
    // How much of a style's padding and corners the small card drawing shows.
    readonly property real cardPaddingScale: 0.09
    readonly property real cardCornerScale: 0.25

    readonly property color backgroundStart: root.backend ? root.backend.primaryColor : "transparent"
    readonly property color backgroundEnd: root.backend && root.backend.secondaryColorVisible
        ? root.backend.secondaryColor : root.backgroundStart

    property int maxWidth: 360
    property int maxHeight: 740
    property bool outputBusy: false
    readonly property bool wide: maxWidth >= 960 && maxHeight >= 620
    readonly property int inspectorWidth: wide ? Math.max(304, Math.min(348, Math.round(width * 0.30))) : width
    readonly property int headerHeight: studio ? 54 : 44
    readonly property int footerHeight: 56
    readonly property int compactPreview: Math.min(204, Math.floor(maxHeight / 3))
    readonly property int naturalHeight: headerHeight + compactPreview + scroller.contentHeight + footerHeight
    onReplacingChanged: {
        if (!replacing && chooseImage.visible)
            chooseImage.forceActiveFocus()
    }
    readonly property bool replacing: backend ? backend.replacingImage : false
    readonly property bool confirming: confirmation.visible || replacing
    readonly property bool canOutput: backend && backend.imageReady && !outputBusy && !confirming
    width: Math.min(wide ? (studio ? 1280 : 1120) : 360, maxWidth)
    height: Math.min(wide ? (studio ? 820 : 740) : naturalHeight, maxHeight)

    property string updateName: ""
    property int updateIndex: -1
    property bool stale: false
    function requestUpdate(name, index) {
        if (!backend.beginStyleUpdate(name))
            return
        updateName = name.trim()
        updateIndex = index
        stale = false
        confirmation.open()
    }
    function applyUpdate() {
        if (stale || !confirmation.visible)
            return
        if (!backend.confirmStyleUpdate()) {
            stale = true
            cancelUpdate.forceActiveFocus()
            return
        }
        if (namingStyle)
            finishNamingStyle(false)
        confirmation.close()
    }
    function cancelConfirmation() {
        if (replacing && backend)
            backend.finishReplacement(false)
        confirmation.close()
    }
    function resetTransientState() {
        cancelConfirmation()
        if (namingStyle)
            finishNamingStyle(false)
    }

    Popup {
        id: confirmation
        objectName: "beautifyUpdateDialog"
        anchors.centerIn: parent
        width: Math.min(336, root.width - 32)
        padding: 20
        modal: true
        focus: true
        closePolicy: Popup.NoAutoClose
        onOpened: cancelUpdate.forceActiveFocus()
        onClosed: {
            if (root.backend) root.backend.cancelStyleUpdate()
            if (root.namingStyle)
                styleNameInput.forceActiveFocus()
            else if (!root.stale && root.updateIndex >= 0 && savedRepeater.itemAt(root.updateIndex))
                savedRepeater.itemAt(root.updateIndex).forceActiveFocus()
            else
                customizeHeader.forceActiveFocus()
        }
        background: Rectangle {
            radius: ComponentTokens.settingsCardRadius
            color: ComponentTokens.settingsRaised
            border.color: ComponentTokens.settingsDivider
        }
        contentItem: Column {
            spacing: 20
            Text {
                width: parent.width
                textFormat: Text.PlainText
                text: root.stale ? qsTr("Styles changed. Select again.") : qsTr("Replace “%1”?").arg(root.updateName)
                wrapMode: Text.Wrap
                color: SemanticTokens.textPrimary
                font.family: SemanticTokens.fontFamily
                font.pixelSize: SemanticTokens.fontSizeH3
                Accessible.role: Accessible.AlertMessage
                Accessible.name: text
            }
            Flow {
                width: parent.width
                spacing: 8
                layoutDirection: Qt.RightToLeft
                SettingsButton {
                    id: cancelUpdate
                    text: qsTr("Cancel")
                    onClicked: confirmation.close()
                }
                SettingsButton {
                    visible: !root.stale
                    text: qsTr("Update")
                    primary: true
                    onClicked: root.applyUpdate()
                }
            }
        }
    }

    Rectangle {
        anchors.fill: parent
        radius: 14
        color: ComponentTokens.settingsWorkspace
        border.color: ComponentTokens.settingsDivider
    }

    Item {
        id: header
        x: 12
        width: parent.width - 24
        height: root.headerHeight

        Item {
            id: titleArea
            anchors {
                left: parent.left
                top: parent.top
                bottom: parent.bottom
                right: closeButton.left
                rightMargin: 8
            }
        }

        MouseArea {
            id: dragArea
            objectName: "beautifyPanelDragArea"
            anchors.fill: titleArea
            z: 0
            cursorShape: pressed ? CursorTokens.panelDragActive : CursorTokens.panelDragIdle

            property point pressStart

            onPressed: function(mouse) {
                pressStart = Qt.point(mouse.x, mouse.y)
                root.dragStarted()
            }

            onPositionChanged: function(mouse) {
                if (pressed) {
                    const dx = mouse.x - pressStart.x
                    const dy = mouse.y - pressStart.y
                    root.dragMoved(dx, dy)
                }
            }

            // Keep a vertical drag moving the window,
            // and never leave the window marked as dragging.
            preventStealing: true
            onReleased: root.dragFinished()
            onCanceled: root.dragFinished()
        }

        Text {
            anchors {
                horizontalCenter: parent.horizontalCenter
                verticalCenter: parent.verticalCenter
            }
            visible: !root.studio || root.wide
            text: qsTr("Beautify")
            color: SemanticTokens.textPrimary
            font.pixelSize: SemanticTokens.fontSizeH3
            font.family: SemanticTokens.fontFamily
            font.weight: SemanticTokens.fontWeightSemiBold
        }

        Row {
            visible: root.studio
            enabled: !root.confirming
            anchors.verticalCenter: parent.verticalCenter
            spacing: 6
            SettingsButton {
                objectName: "studioBack"
                text: "←"
                width: 34
                Accessible.name: qsTr("Cancel")
                onClicked: root.backend.requestClose()
            }
            SettingsButton {
                objectName: "studioUndo"
                text: ""
                SvgIcon {
                    anchors.centerIn: parent
                    source: "qrc:/icons/icons/undo.svg"
                    iconSize: ComponentTokens.iconSizeMenu
                    color: ComponentTokens.annotationInk
                    opacity: parent.enabled ? 1 : 0.4
                }
                width: 32
                Accessible.name: qsTranslate("ToolRegistry", "Undo")
                enabled: !!root.backend && root.backend.canUndoLook
                onClicked: root.backend.stepLook(-1)
            }
            SettingsButton {
                objectName: "studioRedo"
                text: ""
                SvgIcon {
                    anchors.centerIn: parent
                    source: "qrc:/icons/icons/redo.svg"
                    iconSize: ComponentTokens.iconSizeMenu
                    color: ComponentTokens.annotationInk
                    opacity: parent.enabled ? 1 : 0.4
                }
                width: 32
                Accessible.name: qsTranslate("ToolRegistry", "Redo")
                enabled: !!root.backend && root.backend.canRedoLook
                onClicked: root.backend.stepLook(1)
            }
            SettingsButton {
                objectName: "studioCompare"
                text: root.wide ? qsTr("Compare") : ""
                SvgIcon {
                    anchors.centerIn: parent
                    visible: !root.wide
                    source: "qrc:/icons/icons/compare.svg"
                    iconSize: ComponentTokens.iconSizeMenu
                    color: root.compare ? ComponentTokens.buttonPrimaryText : ComponentTokens.annotationInk
                }
                Accessible.name: qsTr("Compare")
                width: root.wide ? implicitLabelWidth : 32
                readonly property real implicitLabelWidth: Math.max(98, compareMetrics.advanceWidth + 24)
                TextMetrics { id: compareMetrics; text: qsTr("Compare"); font.pixelSize: SemanticTokens.fontSizeBody }
                primary: root.compare
                onClicked: root.compare = !root.compare
            }
        }
        Row {
            visible: root.studio
            anchors.right: closeButton.left
            anchors.rightMargin: 8
            anchors.verticalCenter: parent.verticalCenter
            spacing: 8
            enabled: root.canOutput
            SettingsButton {
                visible: root.wide
                text: qsTranslate("HotkeySettings", "Reset")
                onClicked: root.backend.resetLook()
            }
            SettingsButton {
                objectName: "studioPin"
                visible: root.regionMode && root.width >= 340
                text: root.wide ? qsTranslate("HistoryWindow", "Pin") : ""
                width: root.wide ? Math.max(64, pinLabel.advanceWidth + 24) : 32
                TextMetrics { id: pinLabel; text: qsTranslate("HistoryWindow", "Pin"); font.pixelSize: SemanticTokens.fontSizeBody }
                Accessible.name: qsTranslate("HistoryWindow", "Pin")
                SvgIcon {
                    anchors.centerIn: parent
                    visible: !root.wide
                    source: "qrc:/icons/icons/pin.svg"
                    iconSize: ComponentTokens.iconSizeMenu
                    color: ComponentTokens.annotationInk
                }
                onClicked: root.applyRequested(-2)
            }
            SettingsButton {
                id: studioApply
                objectName: "studioApply"
                text: !root.wide ? "✓" : root.regionMode ? qsTranslate("RecordingPreview", "Done") : qsTr("Apply to Pin")
                width: root.wide ? Math.max(94, applyMetrics.advanceWidth + 30) : 38
                TextMetrics { id: applyMetrics; text: studioApply.text; font.pixelSize: SemanticTokens.fontSizeBody }
                Accessible.name: root.regionMode ? qsTranslate("RecordingPreview", "Done") : qsTr("Apply to Pin")
                primary: true
                onClicked: root.applyRequested(-1)
            }
        }
        Rectangle {
            id: closeButton
            objectName: "beautifyPanelDismissButton"
            anchors {
                right: parent.right
                verticalCenter: parent.verticalCenter
            }
            width: 28
            height: 28
            radius: 8
            color: closeMouse.pressed
                ? ComponentTokens.buttonGhostBackgroundPressed
                : closeMouse.containsMouse
                    ? ComponentTokens.buttonGhostBackgroundHover
                    : "transparent"

            Accessible.role: Accessible.Button
            activeFocusOnTab: true
            Keys.onReturnPressed: if (root.backend) root.backend.requestClose()
            Keys.onEnterPressed: if (root.backend) root.backend.requestClose()
            Keys.onSpacePressed: if (root.backend) root.backend.requestClose()
            FocusFrame { showFocus: closeButton.activeFocus }
            Accessible.name: qsTr("Close")
            Accessible.onPressAction: if (root.backend) root.backend.requestClose()

            Behavior on color {
                ColorAnimation { duration: SemanticTokens.durationFast }
            }

            SvgIcon {
                anchors.centerIn: parent
                source: "qrc:/icons/icons/close.svg"
                iconSize: ComponentTokens.iconSizeMenu
                color: SemanticTokens.iconColor
            }

            MouseArea {
                id: closeMouse
                objectName: "beautifyPanelDismissMouseArea"
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: CursorTokens.clickable
                onClicked: if (root.backend) root.backend.requestClose()
            }
        }
    }

    Rectangle {
        id: previewFrame
        objectName: "beautifyPreviewFrame"
        x: 1
        y: root.headerHeight
        width: root.wide ? root.width - root.inspectorWidth : root.width - 2
        height: root.wide ? root.height - y - root.footerHeight : root.compactPreview
        color: SemanticTokens.isDarkMode ? ComponentTokens.settingsWorkspace : ComponentTokens.settingsSidebarBg
        clip: true
        Flickable {
            id: canvas
            anchors.fill: parent
            anchors.margins: root.wide ? 24 : 12
            anchors.bottomMargin: studioBar.active ? (root.wide ? 72 : 50) : root.wide ? 24 : 12
            clip: true
            contentWidth: width * root.zoom
            contentHeight: height * root.zoom
            boundsBehavior: Flickable.StopAtBounds
            interactive: root.zoom > 1
            onContentWidthChanged: contentX = Math.max(0, (contentWidth - width) / 2)
            onContentHeightChanged: contentY = Math.max(0, (contentHeight - height) / 2)
            BeautifyPreviewItem {
                width: canvas.contentWidth
                height: canvas.contentHeight
                backend: root.backend
                original: root.compare
                visible: root.backend && root.backend.imageReady
            }
        }
        Flickable {
            id: barScroll
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: root.wide ? 10 : 2
            width: Math.min(studioBar.width, parent.width - 16)
            height: studioBar.height + 8
            clip: true
            contentWidth: studioBar.width
            contentHeight: height
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.horizontal: ScrollBar { policy: barScroll.contentWidth > barScroll.width ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff }
            Loader {
                id: studioBar
                active: root.studio && !!root.studioToolbar
                enabled: root.canOutput
                sourceComponent: FloatingToolbar {
                    studio: true
                    showDragHandle: false
                    viewModel: root.studioToolbar
                    onEditTool: toolId => root.applyRequested(toolId)
                }
            }
        }
        Text {
            width: parent.width - 48
            anchors.centerIn: parent
            visible: root.backend && !root.backend.imageReady
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            text: visible ? root.backend.imageStatus : ""
            color: SemanticTokens.textSecondary
            font.pixelSize: SemanticTokens.fontSizeBody
            font.family: SemanticTokens.fontFamily
        }
    }

    Rectangle {
        x: scroller.x
        y: scroller.y
        width: scroller.width - 1
        height: scroller.height
        color: ComponentTokens.settingsCard
        radius: root.studio && root.wide ? ComponentTokens.settingsCardRadius : 0
        border.width: root.studio && root.wide ? 1 : 0
        border.color: ComponentTokens.settingsDivider
    }
    Rectangle {
        width: parent.width - 2
        x: 1
        height: 1
        y: root.headerHeight
        color: ComponentTokens.settingsDivider
    }
    onCustomizeExpandedChanged: Qt.callLater(function() {
        if (!root) return
        if (root.customizeExpanded && !root.studio)
            scroller.contentY = Math.min(customizeHeader.y, Math.max(0, scroller.contentHeight - scroller.height))
        else
            scroller.contentY = 0
    })
    function revealFocus() {
        let item = root.Window.window ? root.Window.window.activeFocusItem : null
        for (let node = item; node; node = node.parent) {
            if (node === contentColumn) {
                let y = item.mapToItem(scroller.contentItem, 0, 0).y
                let end = y + item.height + 6
                if (y < scroller.contentY + 6)
                    scroller.contentY = Math.max(0, y - 6)
                else if (end > scroller.contentY + scroller.height)
                    scroller.contentY = end - scroller.height
                return
            }
        }
    }
    Connections {
        target: root.Window.window
        function onActiveFocusItemChanged() { Qt.callLater(root.revealFocus) }
    }
    Flickable {
        id: scroller
        objectName: "beautifyPanelScroller"
        x: root.width - width
        y: root.wide ? root.headerHeight + 1 : previewFrame.y + previewFrame.height
        width: root.inspectorWidth
        height: Math.max(0, root.height - y - root.footerHeight)
        enabled: !root.replacing
        onHeightChanged: Qt.callLater(root.revealFocus)
        clip: true
        contentWidth: width
        contentHeight: contentColumn.implicitHeight + 2 * root.contentMargin
        interactive: contentHeight > height
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { policy: scroller.interactive ? ScrollBar.AsNeeded : ScrollBar.AlwaysOff }

        Column {
            id: contentColumn
            x: root.contentMargin
            y: root.contentMargin
            width: scroller.width - 2 * root.contentMargin
            spacing: 12

            Text {
                id: snapshotNotice
                width: parent.width
                visible: root.backend && root.backend.historySnapshot && root.backend.imageReady
                text: qsTr("History snapshot. Choose a file to save this style.")
                color: ComponentTokens.settingsSelectionInk
                font.family: SemanticTokens.fontFamily
                font.pixelSize: SemanticTokens.fontSizeBody
                wrapMode: Text.Wrap
            }

            // ── Style ──────────────────────────────────────────────
            Item {
                width: parent.width
                height: styleCaption.implicitHeight

                Text {
                    id: styleCaption
                    anchors.left: parent.left
                    text: qsTr("Style").toUpperCase()
                    color: ComponentTokens.settingsSectionText
                    font.pixelSize: SemanticTokens.fontSizeCaption
                    font.weight: Font.Medium
                    font.family: SemanticTokens.fontFamily
                    font.letterSpacing: SemanticTokens.letterSpacingWide
                }

                Text {
                    objectName: "beautifyCustomStyleCaption"
                    anchors.left: styleCaption.right
                    anchors.leftMargin: SemanticTokens.spacing8
                    anchors.right: saveStyleButton.left
                    anchors.rightMargin: SemanticTokens.spacing8
                    anchors.verticalCenter: styleCaption.verticalCenter
                    elide: Text.ElideRight
                    visible: root.backend && (root.backend.historySnapshot || root.backend.currentStyle < 0)
                        && root.backend.currentCustomStyle < 0
                    text: qsTr("Custom")
                    color: SemanticTokens.textSecondary
                    font.pixelSize: SemanticTokens.fontSizeCaption
                    font.family: SemanticTokens.fontFamily
                }

                // Saves the current look by name; hidden once it is a saved style.
                Text {
                    id: saveStyleButton
                    objectName: "beautifySaveStyleButton"
                    anchors.right: parent.right
                    anchors.verticalCenter: styleCaption.verticalCenter
                    visible: root.backend ? root.backend.currentCustomStyle < 0 && !root.namingStyle : false
                    readonly property bool full: root.backend ? root.backend.customStylesFull : false
                    text: qsTr("Save style…")
                    enabled: root.backend && root.backend.canSaveStyle
                    color: full || !enabled ? SemanticTokens.textTertiary
                        : SemanticTokens.highContrast ? SemanticTokens.textPrimary
                        : SemanticTokens.isDarkMode ? DesignSystem.accentLight : SemanticTokens.accentPressed
                    font.pixelSize: SemanticTokens.fontSizeCaption
                    font.weight: Font.Medium
                    font.family: SemanticTokens.fontFamily
                    font.underline: saveStyleMouse.containsMouse && !full

                    activeFocusOnTab: true
                    Accessible.role: Accessible.Button
                    Accessible.name: qsTr("Save style…")
                    Accessible.description: full ? saveStyleButton.fullText : ""
                    Accessible.onPressAction: root.startNamingStyle()
                    Keys.onSpacePressed: root.startNamingStyle()
                    Keys.onReturnPressed: root.startNamingStyle()
                    readonly property string fullText: root.backend
                        ? qsTr("You can keep up to %1 saved styles. Delete one to save another.").arg(root.backend.maxCustomStyles)
                        : ""

                    FocusFrame { showFocus: saveStyleButton.activeFocus }

                    MouseArea {
                        id: saveStyleMouse
                        anchors.fill: parent
                        anchors.margins: -4
                        hoverEnabled: true
                        cursorShape: saveStyleButton.full ? Qt.ArrowCursor : CursorTokens.clickable
                        onClicked: root.startNamingStyle()
                    }

                    ToolTip.visible: saveStyleMouse.containsMouse && full
                    ToolTip.text: fullText
                    ToolTip.delay: 300
                }
            }

            // Name for the style being saved.
            Row {
                objectName: "beautifyStyleNameRow"
                width: parent.width
                spacing: 8
                visible: root.namingStyle
                height: visible ? 30 : 0
                Accessible.name: root.renamingIndex >= 0 ? qsTr("Rename style") : qsTr("Save style…")

                Rectangle {
                    width: parent.width - saveNameButton.width - cancelNameButton.width - 2 * parent.spacing
                    height: 30
                    radius: ComponentTokens.inputRadius
                    color: ComponentTokens.inputBackground
                    border.width: 1
                    border.color: root.nameTaken
                        ? SemanticTokens.statusError
                        : styleNameInput.activeFocus ? ComponentTokens.inputBorderFocus : ComponentTokens.inputBorder

                    TextInput {
                        id: styleNameInput
                        objectName: "beautifyStyleNameInput"
                        anchors.fill: parent
                        anchors.leftMargin: 8
                        anchors.rightMargin: 8
                        verticalAlignment: TextInput.AlignVCenter
                        maximumLength: 40
                        color: SemanticTokens.textPrimary
                        selectionColor: ComponentTokens.inputSelectionBackground
                        selectedTextColor: ComponentTokens.inputSelectionText
                        font.pixelSize: SemanticTokens.fontSizeBody
                        font.family: SemanticTokens.fontFamily
                        clip: true
                        selectByMouse: true
                        Accessible.role: Accessible.EditableText
                        Accessible.name: qsTr("Style name")
                        Keys.onReturnPressed: root.finishNamingStyle(true)
                        Keys.onEnterPressed: root.finishNamingStyle(true)
                        Keys.onEscapePressed: root.cancelNaming()
                    }
                }

                SettingsButton {
                    id: saveNameButton
                    objectName: "beautifyStyleNameSave"
                    text: root.renamingIndex >= 0 ? qsTr("Rename") : qsTr("Save")
                    primary: true
                    enabled: styleNameInput.text.trim().length > 0 && !root.nameTaken && !root.wouldNotFit
                        && (root.renamingIndex >= 0 || (root.backend && root.backend.canSaveStyle))
                    onClicked: root.finishNamingStyle(true)
                }

                SettingsButton {
                    id: cancelNameButton
                    text: qsTr("Cancel")
                    onClicked: root.finishNamingStyle(false)
                }
            }

            Text {
                objectName: "beautifyStyleNameTaken"
                width: parent.width
                visible: root.nameTaken
                text: qsTr("Another saved style already has this name.")
                color: SemanticTokens.textError
                font.pixelSize: SemanticTokens.fontSizeCaption
                font.family: SemanticTokens.fontFamily
                wrapMode: Text.Wrap
                Accessible.role: Accessible.AlertMessage
                Accessible.name: text
            }

            Text {
                objectName: "beautifyStyleNameFull"
                width: parent.width
                visible: root.wouldNotFit
                text: root.backend
                    ? qsTr("You can keep up to %1 saved styles. Delete one to save another.").arg(root.backend.maxCustomStyles)
                    : ""
                color: SemanticTokens.textError
                font.pixelSize: SemanticTokens.fontSizeCaption
                font.family: SemanticTokens.fontFamily
                wrapMode: Text.Wrap
                Accessible.role: Accessible.AlertMessage
                Accessible.name: text
            }

            Grid {
                columns: root.studio && root.wide ? 4 : 2
                id: styleRow
                width: parent.width
                spacing: 8

                Repeater {
                    model: root.backend ? root.backend.styleModel : []

                    delegate: StyleCard {
                        required property int index
                        required property var modelData
                        objectName: "beautifyStyle" + index
                        width: root.styleCardWidth
                        name: modelData.name
                        accessibleName: qsTr("Style: %1").arg(modelData.name)
                        padding: modelData.padding
                        cornerRadius: modelData.cornerRadius
                        shadowEnabled: modelData.shadowEnabled
                        shadowBlur: modelData.shadowBlur
                        startColor: root.backgroundStart
                        endColor: root.backgroundEnd
                        chosen: root.backend && !root.backend.historySnapshot && root.backend.currentStyle === index
                        onActivated: if (root.backend) root.backend.applyStyle(index)
                    }
                }
            }

            // Saved styles keep the whole look. Every row remains manageable at capacity.
            Flow {
                id: savedStyles
                objectName: "beautifySavedStyles"
                width: parent.width
                spacing: 8
                visible: savedRepeater.count > 0

                Repeater {
                    id: savedRepeater
                    model: root.backend ? root.backend.customStyleModel : []

                    delegate: Rectangle {
                        id: saved
                        required property int index
                        required property var modelData
                        objectName: "beautifySavedStyle" + index
                        readonly property bool chosen: root.backend && root.backend.currentCustomStyle === index
                        width: savedStyles.width
                        height: 38
                        radius: SemanticTokens.radiusSmall
                        border.color: chosen ? SemanticTokens.accentDefault : ComponentTokens.settingsDivider
                        color: ComponentTokens.settingsWorkspace
                        activeFocusOnTab: true
                        Accessible.role: Accessible.Button
                        Accessible.name: qsTr("Saved style: %1").arg(modelData.name)
                        Accessible.checkable: true
                        Accessible.checked: chosen
                        Accessible.onPressAction: root.backend.applyCustomStyle(index)
                        Keys.onSpacePressed: root.backend.applyCustomStyle(index)
                        Keys.onReturnPressed: root.backend.applyCustomStyle(index)
                        Keys.onDeletePressed: root.backend.deleteCustomStyle(index)
                        Keys.onPressed: function(event) {
                            if (event.key === Qt.Key_F2) {
                                root.startRenamingStyle(index)
                                event.accepted = true
                            }
                        }
                        FocusFrame { showFocus: saved.activeFocus }
                        Text {
                            x: 10
                            anchors.verticalCenter: parent.verticalCenter
                            width: actions.x - 16
                            elide: Text.ElideRight
                            textFormat: Text.PlainText
                            text: (saved.chosen ? "✓  " : "") + saved.modelData.name
                            color: saved.chosen ? ComponentTokens.settingsSelectionInk : SemanticTokens.textPrimary
                            font.family: SemanticTokens.fontFamily
                            font.pixelSize: SemanticTokens.fontSizeBody
                        }
                        MouseArea {
                            width: actions.x
                            height: parent.height
                            cursorShape: CursorTokens.clickable
                            hoverEnabled: true
                            ToolTip.visible: containsMouse
                            ToolTip.delay: 500
                            ToolTip.text: saved.modelData.name
                            onClicked: root.backend.applyCustomStyle(saved.index)
                        }
                        Row {
                            id: actions
                            anchors.right: parent.right
                            anchors.rightMargin: 4
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: 4
                            SettingsButton {
                                objectName: "beautifyStyleUpdate"
                                text: qsTr("Update")
                                enabled: root.backend && root.backend.canSaveStyle && !root.namingStyle
                                onClicked: root.requestUpdate(saved.modelData.name, saved.index)
                            }
                            StyleAction {
                                objectName: "beautifyStyleRename"
                                label: qsTr("Rename style %1").arg(saved.modelData.name)
                                icon: "qrc:/icons/icons/pencil.svg"
                                onClicked: root.startRenamingStyle(saved.index)
                            }
                            StyleAction {
                                objectName: "beautifyStyleDelete"
                                label: qsTr("Delete style %1").arg(saved.modelData.name)
                                icon: "qrc:/icons/icons/trash-2.svg"
                                onClicked: root.backend.deleteCustomStyle(saved.index)
                            }
                        }
                    }
                }
            }

            // ── Background ─────────────────────────────────────────
            Text {
                text: qsTr("Background").toUpperCase()
                color: ComponentTokens.settingsSectionText
                font.pixelSize: SemanticTokens.fontSizeCaption
                font.weight: Font.Medium
                font.family: SemanticTokens.fontFamily
                font.letterSpacing: SemanticTokens.letterSpacingWide
            }

            Flow {
                width: parent.width
                id: swatchRow
                spacing: SemanticTokens.spacing8

                Repeater {
                    id: presets
                    model: root.backend ? root.backend.presetModel : []

                    delegate: Rectangle {
                        id: swatch
                        required property int index
                        required property var modelData
                        readonly property bool chosen: root.backend ? root.backend.currentPreset === index : false

                        objectName: "beautifyBackground" + index
                        width: root.studio ? 29 : Math.floor((swatchRow.width - 3 * swatchRow.spacing) / 4)
                        height: root.studio ? 29 : 44
                        Rectangle {
                            anchors.fill: parent
                            anchors.margins: 3
                            visible: swatch.chosen
                            radius: root.studio ? width / 2 : SemanticTokens.radiusSmall - 2
                            color: "transparent"
                            border.color: ComponentTokens.settingsCard
                        }
                        Text {
                            anchors.centerIn: parent
                            visible: swatch.chosen
                            text: "✓"
                            color: ComponentTokens.buttonPrimaryText
                            style: Text.Outline
                            styleColor: Qt.rgba(0, 0, 0, 0.35)
                            font.pixelSize: SemanticTokens.fontSizeH3
                        }
                        radius: root.studio ? width / 2 : SemanticTokens.radiusSmall
                        border.width: chosen || presetMouse.containsMouse ? 2 : 1
                        border.color: chosen
                            ? SemanticTokens.accentDefault
                            : presetMouse.containsMouse
                                ? ComponentTokens.beautifyPresetHoverRing
                                : ComponentTokens.beautifyPreviewFrame

                        gradient: Gradient {
                            orientation: Gradient.Horizontal
                            GradientStop { position: 0.0; color: swatch.modelData.startColor }
                            GradientStop { position: 1.0; color: swatch.modelData.endColor }
                        }

                        activeFocusOnTab: true
                        Accessible.role: Accessible.Button
                        Accessible.name: qsTr("Background: %1").arg(modelData.name)
                        Accessible.checkable: true
                        Accessible.checked: chosen
                        Accessible.onPressAction: if (root.backend) root.backend.applyPreset(index)
                        Keys.onSpacePressed: if (root.backend) root.backend.applyPreset(index)
                        Keys.onReturnPressed: if (root.backend) root.backend.applyPreset(index)

                        FocusFrame {
                            showFocus: swatch.activeFocus
                            extraRadius: swatch.radius
                        }

                        MouseArea {
                            id: presetMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: CursorTokens.clickable
                            onClicked: if (root.backend) root.backend.applyPreset(swatch.index)
                        }

                        ToolTip.visible: presetMouse.containsMouse
                        ToolTip.text: modelData.name
                        ToolTip.delay: 500
                    }
                }
            }

            // ── Customize ──────────────────────────────────────────
            Rectangle {
                id: customizeHeader
                visible: !root.studio
                objectName: "beautifyCustomizeToggle"
                width: parent.width
                height: 32
                radius: SemanticTokens.radiusMedium
                color: customizeMouse.pressed
                    ? ComponentTokens.buttonGhostBackgroundPressed
                    : customizeMouse.containsMouse
                        ? ComponentTokens.buttonGhostBackgroundHover
                        : SemanticTokens.isDarkMode ? ComponentTokens.settingsRaised : ComponentTokens.settingsSidebarBg

                activeFocusOnTab: true
                Accessible.role: Accessible.Button
                Accessible.name: qsTr("Customize")
                Accessible.description: root.customizeExpanded
                    ? qsTr("Hide padding, corners, shadow and other details")
                    : qsTr("Show padding, corners, shadow and other details")
                Accessible.checkable: true
                Accessible.checked: root.customizeExpanded
                Accessible.onPressAction: root.customizeExpanded = !root.customizeExpanded
                Keys.onSpacePressed: root.customizeExpanded = !root.customizeExpanded
                Keys.onReturnPressed: root.customizeExpanded = !root.customizeExpanded

                Behavior on color {
                    ColorAnimation { duration: SemanticTokens.durationFast }
                }

                SvgIcon {
                    id: customizeChevron
                    anchors.left: parent.left
                    anchors.leftMargin: 4
                    anchors.verticalCenter: parent.verticalCenter
                    source: root.customizeExpanded
                        ? "qrc:/icons/icons/chevron-down.svg"
                        : "qrc:/icons/icons/chevron-right.svg"
                    iconSize: ComponentTokens.iconSizeMenu
                    color: SemanticTokens.iconColor
                }

                Text {
                    anchors.left: customizeChevron.right
                    anchors.leftMargin: SemanticTokens.spacing8
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    elide: Text.ElideRight
                    text: qsTr("Customize")
                    color: SemanticTokens.textPrimary
                    font.pixelSize: SemanticTokens.fontSizeBody
                    font.weight: Font.Medium
                    font.family: SemanticTokens.fontFamily
                }

                FocusFrame {
                    showFocus: customizeHeader.activeFocus
                    extraRadius: customizeHeader.radius
                }

                MouseArea {
                    id: customizeMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: CursorTokens.clickable
                    onClicked: root.customizeExpanded = !root.customizeExpanded
                }
            }

            Column {
                id: customizeContent
                objectName: "beautifyCustomizeContent"
                width: parent.width
                spacing: 4
                visible: root.studio || root.customizeExpanded
                // A Column still reserves its children's height while hidden.
                height: visible ? implicitHeight : 0

                SettingsCombo {
                    objectName: "beautifyBackgroundType"
                    label: qsTr("Background type")
                    model: root.backend ? root.backend.backgroundTypeModel : []
                    currentIndex: root.backend ? root.backend.backgroundType : 0
                    onActivated: function(index) {
                        if (root.backend)
                            root.backend.backgroundType = index
                    }
                }

                SettingsRow {
                    visible: root.backend && root.backend.imageBackground
                    label: root.backend ? root.backend.imageStatus : ""
                    SettingsButton {
                        id: chooseImage
                        objectName: "beautifyChooseImage"
                        activeFocusOnTab: true
                        text: qsTr("Choose image…")
                        onClicked: root.backend.pickBackgroundImage()
                    }
                }

                SettingsRow {
                    visible: !root.backend || root.backend.colorBackground
                    label: qsTr("Colors")

                    Row {
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 8

                        Repeater {
                            model: [
                                { secondary: false, name: qsTr("First color") },
                                { secondary: true, name: qsTr("Second color") }
                            ]

                            delegate: Rectangle {
                                id: colorChip
                                objectName: modelData.secondary ? "beautifyColorEnd" : "beautifyColorStart"
                                required property var modelData
                                visible: !modelData.secondary
                                    || (root.backend ? root.backend.secondaryColorVisible : false)
                                width: root.swatchSize
                                height: root.swatchSize
                                radius: 8
                                color: root.backend
                                    ? (modelData.secondary ? root.backend.secondaryColor : root.backend.primaryColor)
                                    : "transparent"
                                border.width: 1
                                border.color: ComponentTokens.beautifyPreviewFrame

                                function pick() {
                                    if (!root.backend)
                                        return
                                    if (modelData.secondary)
                                        root.backend.pickSecondaryColor()
                                    else
                                        root.backend.pickPrimaryColor()
                                }

                                activeFocusOnTab: true
                                Accessible.role: Accessible.Button
                                Accessible.name: modelData.name
                                Accessible.onPressAction: pick()
                                Keys.onSpacePressed: pick()
                                Keys.onReturnPressed: pick()

                                FocusFrame {
                                    showFocus: colorChip.activeFocus
                                    extraRadius: colorChip.radius
                                }

                                MouseArea {
                                    anchors.fill: parent
                                    cursorShape: CursorTokens.clickable
                                    onClicked: colorChip.pick()
                                }
                            }
                        }
                    }
                }

                Rectangle {
                    visible: root.studio
                    width: parent.width
                    height: 1
                    color: ComponentTokens.settingsDivider
                }
                SettingsSlider {
                    objectName: "beautifyPaddingSlider"
                    label: qsTr("Padding")
                    from: 16
                    to: 200
                    suffix: "px"
                    value: root.backend ? root.backend.padding : 16
                    onMoved: function(value) {
                        if (root.backend)
                            root.backend.padding = value
                    }
                }

                SettingsSlider {
                    objectName: "beautifyCornerSlider"
                    label: qsTr("Corners")
                    from: 0
                    to: 40
                    suffix: "px"
                    value: root.backend ? root.backend.cornerRadius : 0
                    onMoved: function(value) {
                        if (root.backend)
                            root.backend.cornerRadius = value
                    }
                }

                SettingsToggle {
                    objectName: "beautifyShadowToggle"
                    label: qsTr("Shadow")
                    checked: root.backend ? root.backend.shadowEnabled : false
                    onToggled: function(checked) {
                        if (root.backend)
                            root.backend.shadowEnabled = checked
                    }
                }

                SettingsSlider {
                    objectName: "beautifyBlurSlider"
                    label: qsTr("Shadow blur")
                    from: 0
                    to: 100
                    suffix: "px"
                    value: root.backend ? root.backend.shadowBlur : 0
                    opacity: enabled ? 1.0 : 0.45
                    enabled: root.backend ? root.backend.shadowEnabled : false
                    onMoved: function(value) {
                        if (root.backend)
                            root.backend.shadowBlur = value
                    }
                }

                // Shared with the recording frame's border (#269).
                SettingsToggle {
                    objectName: "beautifyBorderToggle"
                    label: qsTr("Border")
                    checked: root.backend ? root.backend.borderEnabled : false
                    onToggled: function(checked) {
                        if (root.backend)
                            root.backend.borderEnabled = checked
                    }
                }

                Rectangle {
                    visible: root.studio
                    width: parent.width
                    height: 1
                    color: ComponentTokens.settingsDivider
                }
                SettingsCombo {
                    objectName: "beautifyAspectRatio"
                    label: qsTr("Aspect ratio")
                    model: root.backend ? root.backend.aspectRatioModel : []
                    currentIndex: root.backend ? root.backend.aspectRatio : 0
                    onActivated: function(index) {
                        if (root.backend)
                            root.backend.aspectRatio = index
                    }
                }

                SettingsRow {
                    height: Math.max(36, alignmentGrid.implicitHeight)
                    label: qsTr("Alignment")
                    Grid {
                        id: alignmentGrid
                        columns: 3
                        spacing: 2
                        Repeater {
                            model: [qsTr("Top left"), qsTr("Top center"), qsTr("Top right"),
                                    qsTr("Middle left"), qsTr("Center"), qsTr("Middle right"),
                                    qsTr("Bottom left"), qsTr("Bottom center"), qsTr("Bottom right")]
                            delegate: SettingsButton {
                                required property int index
                                required property string modelData
                                objectName: "beautifyAnchor" + index
                                width: 30
                                height: 24
                                text: ["↖", "↑", "↗", "←", "•", "→", "↙", "↓", "↘"][index]
                                activeFocusOnTab: true
                                Accessible.name: modelData
                                Accessible.checkable: true
                                Accessible.checked: primary
                                primary: root.backend && root.backend.alignment === index
                                onClicked: if (root.backend) root.backend.alignment = index
                            }
                        }
                    }
                }
            }

        }
    }

    component StyleAction: SettingsButton {
        required property string label
        required property url icon
        width: height
        Accessible.name: label
        HoverHandler { id: hover }
        ToolTip.visible: hover.hovered
        ToolTip.delay: 400
        ToolTip.text: label
        SvgIcon {
            anchors.centerIn: parent
            source: parent.icon
            iconSize: ComponentTokens.iconSizeMenu
            color: SemanticTokens.iconColor
        }
    }

    component OutputButton: SettingsButton {
        id: output
        required property string caption
        required property url icon
        Accessible.name: caption
        Row {
            anchors.centerIn: parent
            spacing: SemanticTokens.spacing8
            SvgIcon {
                anchors.verticalCenter: parent.verticalCenter
                visible: label.implicitWidth + width + parent.spacing < output.width
                iconSize: ComponentTokens.iconSizeMenu
                source: output.icon
                color: label.color
            }
            Text {
                id: label
                text: output.caption
                color: !output.enabled ? ComponentTokens.buttonDisabledText
                    : output.primary ? ComponentTokens.buttonPrimaryText : ComponentTokens.buttonSecondaryText
                font.family: SemanticTokens.fontFamily
                font.pixelSize: SemanticTokens.fontSizeBody
                font.weight: Font.Medium
            }
        }
    }

    Rectangle {
        anchors.bottom: parent.bottom
        width: parent.width - 2
        x: 1
        height: root.footerHeight
        color: "transparent"
        Rectangle { width: parent.width; height: 1; color: ComponentTokens.settingsDivider }
        Text {
            x: 24
            anchors.verticalCenter: parent.verticalCenter
            visible: root.wide && !root.replacing
            text: root.backend && root.backend.imageReady ? root.backend.outputSize : ""
            font.family: SemanticTokens.fontFamily
            font.pixelSize: SemanticTokens.fontSizeBody
            color: SemanticTokens.textSecondary
        }
        Row {
            visible: root.studio && root.wide && !root.replacing
            anchors.verticalCenter: parent.verticalCenter
            x: (previewFrame.width - width) / 2
            spacing: 6
            SettingsButton { width: 32; text: "−"; enabled: root.zoom > 1; onClicked: root.zoom -= 0.25 }
            SettingsButton {
                text: root.zoom === 1 ? qsTr("Fit") : Math.round(root.zoom * 100) + "%"
                onClicked: root.zoom = 1
            }
            SettingsButton { width: 32; text: "+"; enabled: root.zoom < 4; onClicked: root.zoom += 0.25 }
        }
        Row {
            anchors.centerIn: parent
            visible: root.replacing
            spacing: 8
            SettingsButton {
                text: qsTr("Cancel")
                onClicked: root.cancelConfirmation()
                onVisibleChanged: if (visible) forceActiveFocus()
            }
            SettingsButton {
                text: qsTr("Use image")
                primary: true
                enabled: root.backend && root.backend.imageReady
                onClicked: root.backend.finishReplacement(true)
            }
        }
        Row {
            anchors.right: parent.right
            anchors.rightMargin: root.contentMargin
            anchors.verticalCenter: parent.verticalCenter
            visible: !root.replacing
            width: root.inspectorWidth - 2 * root.contentMargin
            spacing: SemanticTokens.spacing8
            OutputButton {
                width: Math.floor((parent.width - parent.spacing) / 2)
                enabled: root.canOutput
                objectName: "beautifyCopyButton"
                caption: qsTr("Copy")
                icon: "qrc:/icons/icons/copy.svg"
                onClicked: root.backend.requestCopy()
            }

            Row {
                width: Math.floor((parent.width - parent.spacing) / 2)
                enabled: root.canOutput
                onEnabledChanged: if (!enabled) exportMenu.close()

                OutputButton {
                    objectName: "beautifySaveButton"
                    width: parent.width - (exportArrow.visible ? exportArrow.width : 0)
                    caption: qsTr("Save")
                    icon: "qrc:/icons/icons/save.svg"
                    primary: true
                    topRightRadius: root.regionMode ? SemanticTokens.radiusMedium : 0
                    bottomRightRadius: topRightRadius
                    onClicked: root.backend.requestSave()
                }

                SettingsButton {
                    id: exportArrow
                    visible: !root.regionMode
                    objectName: "beautifyExportButton"
                    width: height
                    primary: true
                    topLeftRadius: 0
                    bottomLeftRadius: 0
                    Accessible.name: qsTr("Export...")
                    Accessible.expanded: exportMenu.visible
                    onClicked: exportMenu.open()
                    Keys.onDownPressed: exportMenu.open()
                    SvgIcon {
                        anchors.centerIn: parent
                        source: "qrc:/icons/icons/chevron-down.svg"
                        iconSize: ComponentTokens.iconSizeMenu
                        color: parent.enabled ? ComponentTokens.buttonPrimaryText : ComponentTokens.buttonDisabledText
                    }
                    ContextActionMenu {
                        id: exportMenu
                        objectName: "beautifyExportMenu"
                        x: exportArrow.width - width
                        y: -height - SemanticTokens.spacing4
                        menuName: qsTr("Save")
                        model: [{ id: "export", text: qsTr("Export..."), icon: "qrc:/icons/icons/save.svg" }]
                        onActionTriggered: if (exportArrow.enabled) root.backend.requestExport()
                        onOpened: contentItem.forceActiveFocus(Qt.PopupFocusReason)
                    }
                }
            }
        }
    }

    // Lightweight diagrams keep rapid adjustments independent of source resolution.
    component StyleCard: Item {
        id: card
        property string name
        property string accessibleName
        property int padding
        property int cornerRadius
        property bool shadowEnabled
        property int shadowBlur
        property color startColor
        property color endColor
        property bool chosen: false
        signal activated()

        height: root.styleCardHeight
        activeFocusOnTab: true
        Accessible.role: Accessible.Button
        Accessible.name: accessibleName
        Accessible.checkable: true
        Accessible.checked: chosen
        Accessible.onPressAction: card.activated()
        Keys.onSpacePressed: card.activated()
        Keys.onReturnPressed: card.activated()

        Rectangle {
            id: cardFrame
            anchors.top: parent.top
            width: parent.width
            height: parent.height - cardLabel.implicitHeight - 4
            radius: SemanticTokens.radiusSmall
            color: "transparent"
            border.width: card.chosen ? 2 : 1
            border.color: card.chosen
                ? SemanticTokens.accentDefault
                : cardMouse.containsMouse ? ComponentTokens.beautifyPresetHoverRing : ComponentTokens.beautifyPreviewFrame

            Rectangle {
                id: cardBackground
                anchors.fill: parent
                anchors.margins: 3
                radius: SemanticTokens.radiusSmall - 2
                clip: true
                gradient: Gradient {
                    orientation: Gradient.Horizontal
                    GradientStop { position: 0.0; color: card.startColor }
                    GradientStop { position: 1.0; color: card.endColor }
                }

                readonly property real inset: Math.max(2, card.padding * root.cardPaddingScale)

                Rectangle {
                    visible: inner.visible && card.shadowEnabled
                    x: inner.x + 1
                    y: inner.y + 2
                    width: inner.width
                    height: inner.height
                    radius: inner.radius
                    color: "#000000"
                    opacity: Math.min(0.45, 0.12 + card.shadowBlur / 200)
                }

                BeautifyStyleSample {
                    id: inner
                    x: cardBackground.inset
                    y: cardBackground.inset
                    width: cardBackground.width - 2 * cardBackground.inset
                    height: cardBackground.height - 2 * cardBackground.inset
                    radius: card.cornerRadius * root.cardCornerScale
                    source: root.backend ? root.backend.styleSample : undefined
                    visible: root.backend && root.backend.imageReady
                }
            }

            FocusFrame {
                showFocus: card.activeFocus
                extraRadius: cardFrame.radius
            }
        }

        Text {
            id: cardLabel
            anchors.bottom: parent.bottom
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            elide: Text.ElideRight
            text: card.name
            color: card.chosen ? SemanticTokens.textPrimary : SemanticTokens.textSecondary
            font.pixelSize: SemanticTokens.fontSizeCaption
            font.weight: card.chosen ? Font.Medium : Font.Normal
            font.family: SemanticTokens.fontFamily
        }

        MouseArea {
            id: cardMouse
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: CursorTokens.clickable
            onClicked: card.activated()
        }

    }
}
