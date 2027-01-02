import QtQuick
import QtQuick.Layouts
import SnapTrayQml

Item {
    id: picker
    required property var controller
    readonly property bool permission: controller.status === "permission"
    readonly property rect box: controller.highlight
    enum Mode { Manual, Down, Up }
    property int mode: Select.Down
    focus: true
    Keys.onEscapePressed: controller.cancel()

    Rectangle {
        x: picker.box.x - margin
        y: picker.box.y - margin
        readonly property int margin: Math.ceil(Math.max(picker.width, picker.height))
        width: picker.box.width + margin * 2
        height: picker.box.height + margin * 2
        color: "transparent"
        border.width: margin
        border.color: Qt.rgba(0, 0, 0, 0.38)
    }
    Rectangle {
        x: picker.box.x
        y: picker.box.y
        width: picker.box.width
        height: picker.box.height
        visible: width > 4 && height > 4
        color: "transparent"
        border.width: 3
        border.color: SemanticTokens.accentDefault
        Rectangle {
            anchors.fill: parent
            anchors.margins: 3
            color: "transparent"
            border.color: "white"
        }
    }
    MouseArea {
        id: area
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: picker.box.width > 0 ? Qt.PointingHandCursor : Qt.ArrowCursor
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        property int retries: 0
        onPositionChanged: {
            retries = 0
            if (!picker.permission && !locate.running) locate.start()
        }
        onExited: locate.stop()
        onClicked: mouse => {
            locate.stop()
            if (mouse.button === Qt.RightButton) picker.controller.cancel()
            else if (!picker.permission) {
                const mode = mouse.modifiers & Qt.ShiftModifier ? Select.Up
                           : mouse.modifiers & Qt.AltModifier ? Select.Manual : picker.mode
                picker.controller.select(Qt.point(mouse.x, mouse.y), mode === Select.Up, mode === Select.Manual)
            }
        }
        Timer {
            id: locate
            interval: 110
            onTriggered: {
                picker.controller.hover(Qt.point(area.mouseX, area.mouseY))
                if (picker.box.width === 0 && ++area.retries < 8) restart()
            }
        }
    }
    component ModeButton: DialogButton {
        required property int choice
        readonly property bool selected: picker.mode === choice
        Layout.fillWidth: true
        Layout.preferredHeight: 34
        style: selected ? "primary" : "secondary"
        Accessible.role: Accessible.RadioButton
        Accessible.checkable: true
        Accessible.checked: selected
        onClicked: picker.mode = choice
    }

    Rectangle {
        objectName: "modePanel"
        anchors.horizontalCenter: parent.horizontalCenter
        y: picker.permission ? (parent.height - height) / 2 : 20
        color: SemanticTokens.backgroundPrimary
        radius: SemanticTokens.radiusMedium
        width: Math.min(parent.width - 24, Math.max(490, modes.naturalWidth + 32,
                                                     permissions.implicitWidth + 32))
        height: instructions.implicitHeight + 24
        // Padding and gaps between actions must never select the window beneath.
        MouseArea {
            anchors.fill: parent
            hoverEnabled: true
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            onClicked: mouse => {
                if (mouse.button === Qt.RightButton) picker.controller.cancel()
            }
        }
        ColumnLayout {
            id: instructions
            width: parent.width - 32
            anchors.centerIn: parent
            spacing: 10
            RowLayout {
                Layout.fillWidth: true
                Text {
                    objectName: "selectionHint"
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    wrapMode: Text.Wrap
                    textFormat: Text.PlainText
                    font.pixelSize: 15
                    color: SemanticTokens.textPrimary
                    font.weight: Font.DemiBold
                    text: picker.controller.message || (picker.mode === Select.Down
                          ? qsTr("Click once in the page text to scroll down automatically.")
                          : picker.mode === Select.Up
                            ? qsTr("Click once in the page text to scroll up automatically.")
                            : qsTr("Click once in the page text, then scroll down yourself."))
                }
                DialogButton {
                    visible: !picker.permission
                    Layout.preferredHeight: 30
                    text: qsTr("Cancel") + "  Esc"
                    style: "ghost"
                    onClicked: picker.controller.cancel()
                }
            }
            GridLayout {
                id: modes
                readonly property real naturalWidth: manual.implicitWidth + down.implicitWidth
                                                     + up.implicitWidth + 2 * columnSpacing
                visible: !picker.permission
                Layout.fillWidth: true
                columns: instructions.width >= naturalWidth ? 3 : 1
                columnSpacing: 8
                rowSpacing: 6
                ModeButton {
                    id: down
                    objectName: "autoDown"
                    choice: Select.Down
                    text: qsTr("Auto down")
                }
                ModeButton {
                    id: up
                    objectName: "autoUp"
                    choice: Select.Up
                    text: qsTr("Auto up")
                }
                ModeButton {
                    id: manual
                    objectName: "manualMode"
                    choice: Select.Manual
                    text: qsTr("Manual")
                }
            }
            RowLayout {
                id: permissions
                visible: picker.permission
                Layout.alignment: Qt.AlignRight
                DialogButton { text: qsTr("Cancel"); onClicked: picker.controller.cancel() }
                DialogButton { text: qsTr("Open System Settings"); style: "primary"; onClicked: picker.controller.openPermissions() }
            }
        }
    }
}
