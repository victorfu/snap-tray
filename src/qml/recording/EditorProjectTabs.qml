pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import SnapTrayQml

// Each tab delegates navigation to the corresponding project category, including draft validation.
Row {
    id: root
    required property string section
    required property var categories
    readonly property var sections: ["appearance", "pointer", "audio", "keys"]
    height: 54
    Repeater {
        model: root.categories
        delegate: AbstractButton {
            id: tab
            required property int index
            required property var modelData
            readonly property bool current: root.sections[index] === root.section
            objectName: "editorTab" + index
            width: root.width / root.categories.length
            height: root.height
            enabled: modelData.available
            text: modelData.text
            hoverEnabled: true
            Accessible.role: Accessible.PageTab
            Accessible.selected: current
            Accessible.name: text
            Accessible.description: enabled ? modelData.summary : modelData.unavailableReason
            onClicked: if (enabled && !current) modelData.clicked()
            Keys.onReturnPressed: event => { if (!event.isAutoRepeat) clicked() }
            background: Rectangle {
                color: tab.hovered ? ComponentTokens.editorControlHover : "transparent"
                Rectangle {
                    anchors.bottom: parent.bottom
                    width: parent.width
                    height: tab.current ? 2 : 1
                    color: tab.current ? ComponentTokens.settingsControlFill : ComponentTokens.editorBorder
                }
            }
            contentItem: Column {
                topPadding: 7
                spacing: 4
                SvgIcon {
                    anchors.horizontalCenter: parent.horizontalCenter
                    source: tab.modelData.iconSource
                    iconSize: 17
                    color: caption.color
                }
                Text {
                    id: caption
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    elide: Text.ElideRight
                    text: tab.text
                    color: tab.current ? ComponentTokens.settingsSelectionInk : SemanticTokens.textSecondary
                    font.pixelSize: SemanticTokens.fontSizeCaption
                    font.weight: tab.current ? Font.DemiBold : Font.Medium
                }
            }
            FocusFrame { showFocus: tab.activeFocus }
            HoverHandler { id: hover }
            ToolTip.visible: hover.hovered
            ToolTip.text: tab.enabled ? tab.modelData.tooltipText : tab.modelData.unavailableReason
            ToolTip.delay: 400
        }
    }
}
