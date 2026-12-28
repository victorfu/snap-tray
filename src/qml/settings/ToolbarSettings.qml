pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import SnapTrayQml

Column {
    id: root
    objectName: "toolbarSettings"
    required property var backend
    required property bool pin
    required property Flickable viewport

    function reveal(control: Item) {
        const margin = ComponentTokens.settingsContentPadding
        const top = control.mapToItem(viewport.contentItem, 0, 0).y
        const bottom = top + control.height
        if (top < viewport.contentY + margin)
            viewport.contentY = Math.max(0, top - margin)
        else if (bottom > viewport.contentY + viewport.height - margin)
            viewport.contentY = Math.min(viewport.contentHeight - viewport.height, bottom + margin - viewport.height)
    }

    readonly property var hiddenTools: pin ? root.backend.hiddenPinTools : root.backend.hiddenCaptureTools
    width: viewport.width - 2 * ComponentTokens.settingsContentPadding
    spacing: ComponentTokens.settingsColumnSpacing

    SettingsSection { title: qsTr("Toolbar") }

    Repeater {
        model: root.backend.toolbarTools(root.pin)
        delegate: CheckBox {
            id: tool
            required property var modelData
            objectName: "toolbarTool" + modelData.key
            width: root.width
            hoverEnabled: true
            spacing: ComponentTokens.settingsColumnSpacing
            enabled: !modelData.locked
            checked: modelData.locked || !root.hiddenTools.includes(modelData.key)
            text: modelData.label
            Accessible.description: modelData.locked ? qsTr("Always shown") : ""
            onVisualFocusChanged: if (visualFocus) root.reveal(tool)
            onToggled: root.backend.setToolVisible(root.pin, modelData.key, checked)
            indicator: Rectangle {
                implicitWidth: ComponentTokens.toggleHeight
                implicitHeight: implicitWidth
                x: tool.leftPadding
                anchors.verticalCenter: parent.verticalCenter
                radius: SemanticTokens.radiusSmall
                color: !tool.enabled ? ComponentTokens.buttonDisabledBackground
                    : !tool.checked ? ComponentTokens.buttonSecondaryBackground
                    : tool.down ? ComponentTokens.buttonPrimaryBackgroundPressed
                    : tool.hovered ? ComponentTokens.buttonPrimaryBackgroundHover
                    : ComponentTokens.buttonPrimaryBackground
                border.width: tool.enabled && tool.checked ? 0 : 1
                border.color: SemanticTokens.textSecondary
                SvgIcon {
                    anchors.centerIn: parent
                    source: "qrc:/icons/icons/done.svg"
                    iconSize: parent.width
                    visible: tool.checked
                    color: tool.enabled ? ComponentTokens.buttonPrimaryText : SemanticTokens.textSecondary
                }
            }
            contentItem: Text {
                leftPadding: tool.indicator.width + tool.spacing
                text: tool.modelData.locked ? tool.text + " · " + tool.Accessible.description : tool.text
                color: tool.enabled ? SemanticTokens.textPrimary : SemanticTokens.textSecondary
                font.family: SemanticTokens.fontFamily
                font.pixelSize: SemanticTokens.fontSizeBody
                wrapMode: Text.WordWrap
                verticalAlignment: Text.AlignVCenter
            }
            FocusFrame { showFocus: tool.visualFocus }
        }
    }

    SettingsButton {
        text: qsTranslate("SettingsRow", "Reset to default")
        onActiveFocusChanged: if (activeFocus) root.reveal(this)
        onClicked: root.backend.resetToolbar(root.pin)
    }
}
