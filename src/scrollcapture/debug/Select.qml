import QtQuick
import SnapTrayQml

Item {
    id: picker
    required property var controller
    property point origin
    property rect box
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
    Rectangle {
        anchors.horizontalCenter: parent.horizontalCenter
        y: 44
        color: SemanticTokens.backgroundPrimary
        radius: SemanticTokens.radiusMedium
        width: instructions.width + 36
        height: instructions.height + 22
        Text {
            id: instructions
            anchors.centerIn: parent
            font.pixelSize: 15
            color: SemanticTokens.textPrimary
            text: (picker.controller.message || qsTr("長截圖 · 框選正文，避開固定工具列與捲軸"))
                + (area.pressed ? "　" + picker.box.width + " × " + picker.box.height : "　Esc " + qsTr("取消"))
        }
    }
    MouseArea {
        id: area
        anchors.fill: parent
        cursorShape: Qt.CrossCursor
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        function updateBox(mouse) {
            const x = Math.max(0, Math.min(width, Math.round(mouse.x)))
            const y = Math.max(0, Math.min(height, Math.round(mouse.y)))
            picker.box = Qt.rect(Math.min(x, picker.origin.x), Math.min(y, picker.origin.y),
                                 Math.abs(picker.origin.x - x), Math.abs(picker.origin.y - y))
        }
        onPressed: mouse => {
            if (mouse.button === Qt.RightButton) {
                picker.controller.cancel()
                return
            }
            picker.origin = Qt.point(Math.round(mouse.x), Math.round(mouse.y))
            updateBox(mouse)
        }
        onPositionChanged: mouse => { if (pressed) updateBox(mouse) }
        onReleased: mouse => {
            if (mouse.button !== Qt.LeftButton) return
            updateBox(mouse)
            picker.controller.select(picker.box)
        }
    }
}
