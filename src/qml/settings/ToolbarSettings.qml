pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import SnapTrayQml

Column {
    id: root
    objectName: "toolbarSettings"
    required property var backend
    required property bool pin
    required property Flickable viewport

    readonly property var tools: backend.toolbarTools(pin)
    readonly property var hiddenTools: pin ? backend.hiddenPinTools : backend.hiddenCaptureTools
    readonly property bool syncEnabled: backend.deviceSync?.enabled === true
    readonly property var shown: tools.filter(tool => tool.locked || (!hiddenTools.includes(tool.key)
        && (!tool.requiresOCR || backend.ocrSupported)
        && (tool.key !== "SendToDevice" || syncEnabled)))
    readonly property string fixedNames: tools.filter(tool => tool.locked).map(tool => labelFor(tool)).join(", ")
    readonly property real gap: SemanticTokens.spacing8
    readonly property bool compact: viewport.height < 670
    readonly property bool combineImageTools: !pin && tools.some(t => t.category === "image")
    width: Math.min(viewport.width - 2 * ComponentTokens.settingsContentPadding, ComponentTokens.settingsMaxContentWidth)
    spacing: ComponentTokens.settingsColumnSpacing

    // The modal lives in the window overlay, outside the page's visibility tree.
    onVisibleChanged: if (!visible && editor.visible) editor.close()

    function labelFor(tool) {
        switch (tool.key) {
        case "LiveText": return qsTr("Live Text")
        case "SendToDevice": return qsTr("Send to Device")
        case "Done": return qsTranslate("RecordingPreview", "Done")
        case "Pin": return qsTranslate("HistoryWindow", "Pin")
        case "Copy": return qsTranslate("HistoryWindow", "Copy")
        case "QRCode": return qsTranslate("QRCodeResultViewModel", "QR Code")
        default: return tool.label
        }
    }

    SettingsSection { title: qsTr("Toolbar"); iconSource: "qrc:/icons/icons/pencil.svg" }

    component Preview: Rectangle {
        id: bar
        height: 40
        color: ComponentTokens.toolbarBackground
        border.color: ComponentTokens.toolbarPopupBorder
        radius: ComponentTokens.toolbarRadius
        readonly property int step: Math.max(8, Math.min(32, Math.floor((width - 2 * root.gap) / root.shown.length)))

        Row {
            anchors.centerIn: parent
            Repeater {
                model: root.shown
                delegate: Item {
                    id: slot
                    required property var modelData
                    required property int index
                    width: bar.step
                    height: bar.height
                    Rectangle {
                        objectName: "toolbarPreviewSeparator" + slot.modelData.key
                        visible: slot.index > 0 && (slot.modelData.separatorBefore
                            || root.shown[slot.index - 1]?.group !== slot.modelData.group)
                        anchors.verticalCenter: parent.verticalCenter
                        width: 1
                        height: 18
                        color: ComponentTokens.toolbarSeparator
                    }
                    SvgIcon {
                        anchors.centerIn: parent
                        objectName: "toolbarPreviewIcon" + slot.modelData.key
                        iconSize: Math.min(19, slot.width - 4)
                        source: slot.modelData.icon
                        color: slot.modelData.isAction ? ComponentTokens.toolbarActionIcon : ComponentTokens.toolbarIcon
                    }
                    HoverHandler { id: hover }
                    ToolTip.visible: hover.hovered
                    ToolTip.delay: 350
                    ToolTip.text: slot.modelData.label
                }
            }
        }
    }

    Preview { width: root.width }

    RowLayout {
        width: root.width
        Text {
            objectName: "toolbarCount"
            Layout.fillWidth: true
            text: qsTr("%1 tools shown").arg(root.shown.length)
            color: SemanticTokens.textSecondary
            font.family: SemanticTokens.fontFamily
            font.pixelSize: SemanticTokens.fontSizeBody
            wrapMode: Text.WordWrap
        }
        SettingsButton {
            id: customize
            objectName: "customizeToolbar"
            text: qsTr("Customize…")
            onActiveFocusChanged: {
                if (!activeFocus) return
                const bottom = mapToItem(root.viewport.contentItem, 0, height).y
                if (bottom > root.viewport.contentY + root.viewport.height)
                    root.viewport.contentY = Math.max(0, root.viewport.contentHeight - root.viewport.height)
            }
            onClicked: editor.open()
        }
    }

    component ToolTile: CheckBox {
        id: tile
        required property var modelData
        objectName: "toolbarTool" + modelData.key
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.preferredWidth: 1
        implicitHeight: root.compact ? Math.max(60, caption.implicitHeight + 34) : Math.max(74, caption.implicitHeight + 44)
        text: root.labelFor(modelData)
        checked: !root.hiddenTools.includes(modelData.key)
        hoverEnabled: true
        padding: root.compact ? 5 : root.gap
        Accessible.description: modelData.key === "SendToDevice" && !root.syncEnabled
            ? qsTranslate("DeviceSyncSettings", "Turn on Device Sync") : ""
        ToolTip.visible: (hovered || visualFocus) && Accessible.description.length > 0
        ToolTip.text: Accessible.description
        ToolTip.delay: 350
        onToggled: root.backend.setToolVisible(root.pin, modelData.key, checked)
        onVisualFocusChanged: {
            if (!visualFocus) return
            const yPos = mapToItem(scroll.contentItem, 0, 0).y
            if (yPos < scroll.contentY + root.gap)
                scroll.contentY = Math.max(0, yPos - root.gap)
            else if (yPos + height + root.gap > scroll.contentY + scroll.height)
                scroll.contentY = Math.min(scroll.contentHeight - scroll.height, yPos + height + root.gap - scroll.height)
        }
        indicator: null
        background: Rectangle {
            radius: SemanticTokens.radiusMedium
            color: tile.checked ? Qt.alpha(SemanticTokens.accentDefault, tile.down ? 0.34 : tile.hovered ? 0.26 : 0.18)
                                : tile.down ? ComponentTokens.buttonSecondaryBackgroundPressed
                                : tile.hovered ? ComponentTokens.buttonSecondaryBackgroundHover
                                : ComponentTokens.settingsSidebarBg
            border.color: tile.checked ? ComponentTokens.focusRingColor : ComponentTokens.buttonSecondaryBorder
            FocusFrame { showFocus: tile.visualFocus }
        }
        contentItem: Item {
            Column {
                width: parent.width
                anchors.verticalCenter: parent.verticalCenter
                spacing: root.compact ? 4 : 5
                SvgIcon {
                    anchors.horizontalCenter: parent.horizontalCenter
                    source: tile.modelData.icon
                    iconSize: root.compact ? 20 : 22
                    color: tile.checked ? SemanticTokens.textPrimary : SemanticTokens.textSecondary
                }
                Text {
                    id: caption
                    width: parent.width
                    text: tile.text
                    color: SemanticTokens.textPrimary
                    font.family: SemanticTokens.fontFamily
                    font.pixelSize: SemanticTokens.fontSizeCaption
                    wrapMode: Text.Wrap
                    horizontalAlignment: Text.AlignHCenter
                }
            }
            Rectangle {
                anchors.right: parent.right
                visible: tile.checked
                width: 16
                height: width
                radius: width / 2
                color: ComponentTokens.buttonPrimaryBackground
                SvgIcon {
                    anchors.centerIn: parent
                    source: "qrc:/icons/icons/done.svg"
                    iconSize: 14
                    color: ComponentTokens.buttonPrimaryText
                }
            }
        }
    }

    component ToolGroup: Column {
        id: section
        required property string category
        required property string title
        readonly property var items: root.tools.filter(t => {
            const group = root.combineImageTools && t.category === "image" ? "drawing" : t.category
            return !t.locked && group === category
        })
        visible: items.length > 0
        width: groups.width
        spacing: root.compact ? 5 : root.gap
        Text {
            text: section.title.toUpperCase()
            font.family: SemanticTokens.fontFamily
            font.pixelSize: SemanticTokens.fontSizeCaption
            font.weight: Font.Medium
            color: ComponentTokens.settingsSectionText
        }
        GridLayout {
            width: (section.width + root.gap) * columns / section.columnsAvailable - root.gap
            columns: Math.max(1, Math.min(section.items.length, section.columnsAvailable))
            columnSpacing: root.gap
            rowSpacing: root.compact ? 6 : root.gap
            Repeater {
                model: section.items
                ToolTile {}
            }
        }
        readonly property int columnsAvailable: Math.max(1, Math.min(5, Math.floor(width / 104)))
    }

    Popup {
        id: editor
        objectName: "toolbarEditor"
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        focus: true
        closePolicy: Popup.CloseOnEscape
        width: Math.min(640, parent ? parent.width - 24 : 640)
        height: Math.min(parent ? parent.height - 24 : 680, groups.implicitHeight + header.height + footer.height
                         + 2 * padding + 4 * root.gap)
        padding: root.compact ? 12 : 20
        onOpened: {
            scroll.contentY = 0
            closeButton.forceActiveFocus(customize.activationReason)
        }
        onClosed: {
            // Popup restores its last focused child before onOpened. Clear it
            // so each activation applies its own focus reason, even after Esc.
            closeButton.focus = false
            if (customize.visible) customize.forceActiveFocus(Qt.PopupFocusReason)
        }
        background: Rectangle {
            color: SemanticTokens.backgroundPrimary
            radius: ComponentTokens.dialogRadius
            border.color: ComponentTokens.dialogBorder
        }
        Overlay.modal: Rectangle { color: ComponentTokens.dialogOverlay }
        contentItem: Item {
            Column {
                id: header
                width: parent.width
                spacing: root.compact ? 4 : root.gap
                RowLayout {
                    width: parent.width
                    Text {
                        Layout.fillWidth: true
                        text: qsTr("Customize Toolbar")
                        font.family: SemanticTokens.fontFamily
                        font.pixelSize: SemanticTokens.fontSizeH2
                        font.weight: Font.DemiBold
                        color: SemanticTokens.textPrimary
                    }
                    ToolButton {
                        id: closeButton
                        objectName: "toolbarEditorClose"
                        Accessible.name: qsTranslate("BeautifyPanel", "Close")
                        Layout.preferredWidth: 28
                        Layout.preferredHeight: 28
                        onClicked: editor.close()
                        background: Rectangle {
                            color: closeButton.hovered ? ComponentTokens.buttonSecondaryBackgroundHover : "transparent"
                            radius: SemanticTokens.radiusSmall
                            FocusFrame {
                                objectName: "toolbarEditorCloseFocus"
                                showFocus: closeButton.visualFocus
                            }
                        }
                        contentItem: SvgIcon {
                            source: "qrc:/icons/icons/close.svg"
                            color: SemanticTokens.textPrimary
                            iconSize: 18
                        }
                    }
                }
                Preview { width: parent.width }
                Text {
                    width: parent.width
                    text: qsTr("Click a tool to show or hide it.")
                    color: SemanticTokens.textSecondary
                    font.family: SemanticTokens.fontFamily
                    font.pixelSize: SemanticTokens.fontSizeBody
                    wrapMode: Text.WordWrap
                }
            }

            Flickable {
                id: scroll
                anchors.top: header.bottom
                anchors.bottom: footer.top
                anchors.topMargin: root.gap
                anchors.bottomMargin: root.gap
                width: parent.width
                clip: true
                contentHeight: groups.height + 2 * root.gap
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar {
                    policy: scroll.contentHeight > scroll.height ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
                }
                Column {
                    id: groups
                    x: root.gap
                    y: root.gap
                    width: scroll.width - 2 * root.gap
                    spacing: root.compact ? root.gap : SemanticTokens.spacing16
                    ToolGroup {
                        category: "drawing"
                        title: root.combineImageTools ? qsTr("Drawing") + " · " + qsTr("Image tools") : qsTr("Drawing")
                    }
                    ToolGroup { category: "image"; title: qsTr("Image tools") }
                    ToolGroup { category: "actions"; title: qsTr("Recognition & actions") }
                }
            }

            Column {
                id: footer
                width: parent.width
                anchors.bottom: parent.bottom
                spacing: root.compact ? root.gap : SemanticTokens.spacing12
                RowLayout {
                    width: parent.width
                    spacing: root.gap
                    SvgIcon {
                        source: "qrc:/icons/icons/ratio-lock.svg"
                        iconSize: 16
                        color: SemanticTokens.textSecondary
                    }
                    Text {
                        Layout.fillWidth: true
                        objectName: "toolbarFixed"
                        text: qsTr("Always shown") + " · " + root.fixedNames
                        color: SemanticTokens.textSecondary
                        font.family: SemanticTokens.fontFamily
                        font.pixelSize: SemanticTokens.fontSizeBody
                        wrapMode: Text.WordWrap
                    }
                }
                Rectangle { width: parent.width; height: 1; color: SemanticTokens.borderDefault }
                RowLayout {
                    width: parent.width
                    SettingsButton {
                        objectName: "resetToolbar"
                        text: qsTranslate("SettingsRow", "Reset to default")
                        onClicked: root.backend.resetToolbar(root.pin)
                    }
                    Item { Layout.fillWidth: true }
                    SettingsButton {
                        objectName: "finishToolbar"
                        primary: true
                        text: qsTranslate("RecordingPreview", "Done")
                        onClicked: editor.close()
                    }
                }
            }
        }
    }
}
