pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import SnapTrayQml
import "ToolbarButtonState.js" as ButtonState

Item {
    id: root
    required property var viewModel
    property var buttons: []
    property int maximumWidth: 260
    property int maximumHeight: 400
    property int selectedIndex: -1
    readonly property int rowHeight: 34
    readonly property int separatorHeight: 8
    readonly property string suggestionHint: qsTranslate("SnapTray::QmlFloatingToolbar", "Right-click for actions") + " (Shift+F10)"
    readonly property int menuContentHeight: buttons.reduce(function(total, button, index) {
        return total + rowHeight + (index > 0 && button.separatorBefore ? separatorHeight : 0)
    }, 0)
    signal actionTriggered(int buttonId)
    signal dismissRequested()

    width: Math.max(1, Math.min(260, maximumWidth))
    height: Math.max(1, Math.min(maximumHeight, menuContentHeight + 12))

    function moveSelection(direction) {
        if (!buttons.length) return
        var next = selectedIndex
        if (next < 0) next = direction > 0 ? -1 : 0
        for (var i = 0; i < buttons.length; ++i) {
            next = (next + direction + buttons.length) % buttons.length
            if (!ButtonState.isDisabled(buttons[next], viewModel)) {
                selectedIndex = next
                list.Accessible.announce(buttons[next].tooltip)
                list.positionViewAtIndex(next, ListView.Contain)
                return
            }
        }
    }
    function showSelectedSuggestions() {
        if (selectedIndex < 0 || selectedIndex >= buttons.length) return
        const button = buttons[selectedIndex]
        if (!ButtonState.isDisabled(button, viewModel) && ButtonState.hasSuggestions(button.id, viewModel)) {
            dismissRequested()
            viewModel.suggestionsRequested()
        }
    }
    function activateSelected() {
        if (selectedIndex >= 0 && selectedIndex < buttons.length
                && !ButtonState.isDisabled(buttons[selectedIndex], viewModel))
            actionTriggered(buttons[selectedIndex].id)
    }

    GlassSurface {
        anchors.fill: parent
        glassRadius: ComponentTokens.annotationSurfaceRadius
        glassBg: ComponentTokens.annotationGlass
        glassBgTop: ComponentTokens.annotationGlassTop
        glassHighlight: ComponentTokens.annotationHighlight
        glassBorder: ComponentTokens.annotationEdge
    }
    ListView {
        id: list
        objectName: "toolbarOverflowList"
        anchors.fill: parent
        anchors.margins: Math.min(6, root.width / 4, root.height / 4)
        clip: true
        model: root.buttons
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
        Accessible.role: Accessible.PopupMenu
        delegate: Item {
            id: row
            required property var modelData
            required property int index
            readonly property bool separated: index > 0 && modelData.separatorBefore === true
            readonly property bool disabled: ButtonState.isDisabled(modelData, root.viewModel)
            readonly property bool hasSuggestions: ButtonState.hasSuggestions(modelData.id, root.viewModel)
            readonly property bool active: root.viewModel && ButtonState.isActive(modelData, root.viewModel)
            objectName: "overflowButton_" + modelData.id
            // Screen readers (#238): each row is a named menu item; the active
            // drawing tool reads as checked, a disabled row as unavailable.
            enabled: !disabled
            Accessible.role: Accessible.MenuItem
            Accessible.focused: root.selectedIndex === row.index
            Accessible.name: modelData.tooltip
            Accessible.description: hasSuggestions ? root.suggestionHint : ""
            Accessible.checkable: modelData.isDrawing === true || modelData.isCutout === true
            Accessible.checked: Accessible.checkable && active
            Accessible.onPressAction: if (!disabled) root.actionTriggered(modelData.id)
            width: list.width
            height: root.rowHeight + (separated ? root.separatorHeight : 0)
            Rectangle {
                visible: row.separated
                width: parent.width
                height: 1
                y: 3
                color: ComponentTokens.annotationDivider
            }
            Rectangle {
                anchors.fill: actionArea
                radius: ComponentTokens.annotationControlRadius
                color: mouse.pressed ? ComponentTokens.annotationPressed
                    : row.active ? ComponentTokens.annotationTint : ComponentTokens.annotationHover
                border.width: root.selectedIndex === row.index && !mouse.containsMouse ? 2 : 0
                border.color: ComponentTokens.annotationFocus
                visible: row.active || root.selectedIndex === row.index || mouse.containsMouse
            }
            Item {
                id: actionArea
                y: row.separated ? root.separatorHeight : 0
                width: parent.width
                height: root.rowHeight
                opacity: row.disabled ? 0.58 : 1
                readonly property color ink: row.active ? ComponentTokens.annotationAccent : ComponentTokens.annotationInk
                Rectangle {
                    visible: row.modelData.iconKey === "whiteboard" || row.modelData.iconKey === "blackboard"
                    x: 8
                    anchors.verticalCenter: parent.verticalCenter
                    width: 12
                    height: 12
                    radius: 2
                    color: row.modelData.iconKey === "whiteboard" ? ComponentTokens.annotationBoardPaper : ComponentTokens.annotationBoardSlate
                }
                SvgIcon {
                    anchors.left: parent.left
                    anchors.leftMargin: 6
                    anchors.verticalCenter: parent.verticalCenter
                    iconSize: 16
                    source: row.modelData.iconSource
                    color: row.modelData.iconKey === "whiteboard" ? ComponentTokens.annotationBoardPaperInk
                        : row.modelData.iconKey === "blackboard" ? ComponentTokens.annotationBoardSlateInk
                        : row.modelData.isCancel ? ComponentTokens.annotationDanger
                        : row.modelData.isAction || row.modelData.iconKey === "copy"
                            ? ComponentTokens.annotationAccent : actionArea.ink
                }
                SvgIcon {
                    objectName: "suggestionDot_" + row.modelData.id
                    visible: row.hasSuggestions
                    x: 20
                    y: 18
                    iconSize: 10
                    source: "qrc:/icons/icons/chevron-down.svg"
                    color: ComponentTokens.annotationAccent
                }
                Text {
                    anchors.left: parent.left
                    anchors.leftMargin: 30
                    anchors.right: parent.right
                    anchors.rightMargin: 6
                    anchors.verticalCenter: parent.verticalCenter
                    text: row.modelData.tooltip
                    color: actionArea.ink
                    font.pixelSize: SemanticTokens.fontSizeBody
                    font.family: SemanticTokens.fontFamily
                    elide: Text.ElideRight
                }
                MouseArea {
                    id: mouse
                    anchors.fill: parent
                    hoverEnabled: true
                    enabled: !row.disabled
                    acceptedButtons: row.hasSuggestions ? Qt.LeftButton | Qt.RightButton : Qt.LeftButton
                    ToolTip.visible: containsMouse && row.hasSuggestions
                    ToolTip.delay: 500
                    ToolTip.text: root.suggestionHint
                    onClicked: function(event) {
                        if (event.button === Qt.LeftButton) {
                            root.actionTriggered(row.modelData.id)
                        } else if (row.hasSuggestions) {
                            root.dismissRequested()
                            root.viewModel.suggestionsRequested()
                        }
                    }
                    onEntered: root.selectedIndex = row.index
                }
            }
        }
    }
}
