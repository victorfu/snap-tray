pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import SnapTrayQml

/**
 * ContextActionMenu: Token-styled popup action menu with optional Lucide icons.
 */
Popup {
    id: root

    property var model: []
    property int menuWidth: 190
    property string menuName: ""

    signal actionTriggered(string actionId)
    property int selectedIndex: -1

    function moveSelection(step) {
        for (let n = 0; n < model.length; ++n) {
            selectedIndex = (selectedIndex + step + model.length) % model.length
            if (!model[selectedIndex].separator) {
                menuContent.Accessible.announce(model[selectedIndex].text)
                return
            }
        }
        selectedIndex = -1
    }

    function activate(index) {
        const action = model[index]
        if (!visible || !action || action.separator) return
        close()
        actionTriggered(action.id)
    }

    onAboutToShow: {
        selectedIndex = -1
        moveSelection(1)
    }

    padding: 6
    modal: false
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside | Popup.CloseOnReleaseOutside

    enter: Transition {
        NumberAnimation { property: "opacity"; from: 0.0; to: 1.0; duration: SemanticTokens.durationFast; easing.type: Easing.OutCubic }
    }

    exit: Transition {
        NumberAnimation { property: "opacity"; from: 1.0; to: 0.0; duration: SemanticTokens.durationFast; easing.type: Easing.InCubic }
    }

    background: Rectangle {
        radius: ComponentTokens.panelRadius
        color: ComponentTokens.panelGlassBackground
        border.width: 1
        border.color: ComponentTokens.panelGlassBorder
    }

    contentItem: Column {
        id: menuContent
        focus: true
        Accessible.role: Accessible.PopupMenu
        Accessible.name: root.menuName
        spacing: 2
        Keys.onPressed: function(event) {
            switch (event.key) {
            case Qt.Key_Home: root.selectedIndex = -1; root.moveSelection(1); break
            case Qt.Key_End: root.selectedIndex = 0; root.moveSelection(-1); break
            case Qt.Key_Up: root.moveSelection(-1); break
            case Qt.Key_Down: root.moveSelection(1); break
            case Qt.Key_Tab:
            case Qt.Key_Backtab:
            case Qt.Key_Escape: root.close(); break
            case Qt.Key_Enter:
            case Qt.Key_Return:
            case Qt.Key_Space:
                if (!event.isAutoRepeat) root.activate(root.selectedIndex)
                break
            default: return
            }
            event.accepted = true
        }

        Repeater {
            model: root.model

            delegate: Item {
                id: entry
                required property var modelData
                required property int index
                readonly property bool highlighted: root.selectedIndex === index
                Accessible.role: modelData.separator ? Accessible.Separator : Accessible.MenuItem
                Accessible.name: modelData.text || ""
                Accessible.focusable: !modelData.separator
                Accessible.focused: highlighted
                Accessible.onPressAction: root.activate(index)
                width: root.menuWidth
                height: entry.modelData.separator ? 9 : 34

                Rectangle {
                    visible: entry.modelData.separator === true
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    height: 1
                    color: SemanticTokens.borderDefault
                    opacity: 0.5
                }

                Rectangle {
                    visible: entry.modelData.separator !== true
                    anchors.fill: parent
                    radius: SemanticTokens.radiusSmall
                    color: mouseArea.pressed
                        ? ComponentTokens.thumbnailCardSelected
                        : entry.highlighted
                            ? ComponentTokens.thumbnailCardHover
                            : "transparent"

                    Behavior on color {
                        ColorAnimation { duration: SemanticTokens.durationFast; easing.type: Easing.InOutCubic }
                    }
                }

                SvgIcon {
                    visible: entry.modelData.separator !== true && entry.modelData.icon !== undefined && entry.modelData.icon !== ""
                    anchors.left: parent.left
                    anchors.leftMargin: SemanticTokens.spacing8
                    anchors.verticalCenter: parent.verticalCenter
                    source: entry.modelData.icon || ""
                    iconSize: ComponentTokens.iconSizeMenu
                    color: SemanticTokens.iconColor
                }

                Text {
                    visible: entry.modelData.separator !== true
                    anchors.left: parent.left
                    anchors.leftMargin: entry.modelData.icon !== undefined && entry.modelData.icon !== ""
                        ? 32
                        : SemanticTokens.spacing8
                    anchors.right: parent.right
                    anchors.rightMargin: SemanticTokens.spacing8
                    anchors.verticalCenter: parent.verticalCenter
                    text: entry.modelData.text || ""
                    color: SemanticTokens.textPrimary
                    font.pixelSize: SemanticTokens.fontSizeBody
                    font.family: SemanticTokens.fontFamily
                    font.weight: SemanticTokens.fontWeightMedium
                    elide: Text.ElideRight
                }

                MouseArea {
                    id: mouseArea
                    visible: entry.modelData.separator !== true
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: CursorTokens.clickable

                    onPositionChanged: root.selectedIndex = entry.index
                    onClicked: root.activate(entry.index)
                }
            }
        }
    }
}
