import QtQuick
import QtQuick.Layouts
import SnapTrayQml

Item {
    id: picker
    required property var controller
    readonly property bool permission: controller.status === "permission"
    readonly property rect box: controller.highlight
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
        onClicked: mouse => {
            locate.stop()
            if (mouse.button === Qt.RightButton) picker.controller.cancel()
            else if (!picker.permission) picker.controller.select(Qt.point(mouse.x, mouse.y), Boolean(mouse.modifiers & Qt.ShiftModifier))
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
    Rectangle {
        anchors.horizontalCenter: parent.horizontalCenter
        y: picker.permission ? (parent.height - height) / 2 : 44
        color: SemanticTokens.backgroundPrimary
        radius: SemanticTokens.radiusMedium
        width: Math.min(parent.width - 32, Math.max(hint.implicitWidth, permissions.implicitWidth) + 36)
        height: instructions.implicitHeight + 22
        ColumnLayout {
            id: instructions
            width: parent.width - 36
            anchors.centerIn: parent
            Text {
                id: hint
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignHCenter
                textFormat: Text.PlainText
                font.pixelSize: 15
                color: SemanticTokens.textPrimary
                text: (picker.controller.message || qsTr("Scrolling capture · Click a page or chat to scroll down from here"))
                    + "   Esc " + qsTr("Cancel")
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
