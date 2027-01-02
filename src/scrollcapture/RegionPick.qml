import QtQuick
import QtQuick.Layouts
import SnapTrayQml

Item {
    id: picker
    required property var controller
    readonly property bool selecting: drag.pressed && !controller.permission
    readonly property bool upward: drag.modifiers & Qt.ShiftModifier
        || (!(drag.modifiers & Qt.AltModifier) && controller.upward)
    readonly property bool manual: !upward && (controller.manual || (drag.modifiers & Qt.AltModifier))
    focus: true
    Keys.onEscapePressed: controller.requestClose()

    // A single input surface, including the hint. Any corner can start a drag.
    MouseArea {
        id: drag
        anchors.fill: parent
        hoverEnabled: true
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        cursorShape: controller.permission ? Qt.ArrowCursor : Qt.CrossCursor
        property point start
        property int modifiers: 0
        readonly property real px: Math.max(0, Math.min(width, mouseX))
        readonly property real py: Math.max(0, Math.min(height, mouseY))
        onPressed: mouse => {
            if (mouse.button === Qt.RightButton) { controller.requestClose(); return }
            modifiers = mouse.modifiers
            start = Qt.point(mouse.x, mouse.y)
        }
        onPositionChanged: mouse => modifiers = mouse.modifiers
        onReleased: mouse => {
            if (mouse.button !== Qt.LeftButton || controller.permission) return
            modifiers = mouse.modifiers
            controller.select(Qt.rect(Math.min(start.x, px), Math.min(start.y, py),
                                      Math.abs(start.x - px), Math.abs(start.y - py)),
                              picker.upward, picker.manual)
        }
    }

    Rectangle {
        id: box
        objectName: "selectionBox"
        x: Math.min(drag.start.x, drag.px)
        y: Math.min(drag.start.y, drag.py)
        width: picker.selecting ? Math.abs(drag.px - drag.start.x) : 0
        height: picker.selecting ? Math.abs(drag.py - drag.start.y) : 0
        color: "transparent"
        border.color: SemanticTokens.captureOverlayHintText
        border.width: 1
        Rectangle {
            readonly property int shade: Math.ceil(Math.max(picker.width, picker.height))
            anchors.centerIn: parent
            width: parent.width + shade * 2
            height: parent.height + shade * 2
            border.width: shade
            border.color: Qt.rgba(0, 0, 0, picker.selecting || controller.permission ? 0.38 : 0.12)
            color: "transparent"
        }
        Rectangle {
            visible: box.width > 2 && box.height > 2
            anchors.fill: parent
            anchors.margins: -1
            color: "transparent"
            border.color: Qt.rgba(0, 0, 0, 0.48)
        }
    }

    GlassSurface {
        id: hint
        objectName: "selectionHint"
        visible: !controller.permission
        readonly property int gap: 18
        readonly property bool hasError: !picker.selecting && controller.message.length > 0
        readonly property real cursorX: drag.containsMouse || drag.pressed ? drag.px : picker.width / 2
        readonly property real cursorY: drag.containsMouse || drag.pressed ? drag.py : picker.height / 2
        width: Math.min(picker.width - 16, label.implicitWidth + 24)
        height: label.contentHeight + 14
        x: Math.max(8, Math.min(picker.width - width - 8,
                    cursorX + gap + width + 8 <= picker.width ? cursorX + gap : cursorX - gap - width))
        y: {
            const below = cursorY + gap
            const above = cursorY - gap - height
            const fitsBelow = below + height + 8 <= picker.height
            if (picker.selecting) {
                if (cursorY <= drag.start.y && above >= 8) return above
                if (cursorY > drag.start.y && fitsBelow) return below
                if (box.y >= height + 12) return box.y - height - 6
                if (box.y + box.height + height + 12 <= picker.height) return box.y + box.height + 6
            }
            return Math.max(8, fitsBelow ? below : above)
        }
        glassBg: SemanticTokens.captureOverlayPanelBg
        glassBgTop: SemanticTokens.captureOverlayPanelBgTop
        glassHighlight: SemanticTokens.captureOverlayPanelHighlight
        glassBorder: SemanticTokens.captureOverlayPanelBorder
        glassRadius: 9
        Text {
            id: label
            objectName: "hintText"
            anchors.centerIn: parent
            width: parent.width - 24
            color: SemanticTokens.captureOverlayHintText
            font.pixelSize: 13
            font.weight: Font.Medium
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
            readonly property real scale: Screen.devicePixelRatio
            readonly property string mode: picker.manual ? qsTr("Manual") : picker.upward ? qsTr("Auto up") : qsTr("Auto down")
            text: hint.hasError ? controller.message
                : picker.selecting ? Math.round(box.width * scale) + " × " + Math.round(box.height * scale) + " px"
                : (picker.manual ? "" : picker.upward ? "↑  " : "↓  ") + mode + "   ·   " + qsTr("Drag to select")
        }
    }

    Rectangle {
        objectName: "permissions"
        visible: controller.permission
        anchors.centerIn: parent
        width: Math.min(parent.width - 32, 400)
        height: column.implicitHeight + 36
        color: SemanticTokens.backgroundPrimary
        radius: SemanticTokens.radiusMedium
        ColumnLayout {
            id: column
            width: parent.width - 36
            anchors.centerIn: parent
            spacing: 16
            Text {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignHCenter
                color: SemanticTokens.textPrimary
                font.pixelSize: 15
                text: controller.message
            }
            GridLayout {
                Layout.alignment: Qt.AlignHCenter
                columns: cancel.implicitWidth + settings.implicitWidth + columnSpacing > column.width ? 1 : 2
                DialogButton { id: cancel; text: qsTr("Cancel"); onClicked: controller.requestClose() }
                DialogButton { id: settings; text: qsTr("Open System Settings"); style: "primary"; onClicked: controller.openPermissions() }
            }
        }
    }
}
