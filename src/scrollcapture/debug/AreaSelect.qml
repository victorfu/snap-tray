import QtQuick
import QtQuick.Layouts
import SnapTrayQml

Item {
    id: root
    required property var controller
    property bool classic: false
    property rect selection: Qt.rect(0, 0, 0, 0)
    readonly property bool selected: selection.width > 0 && selection.height > 0
    focus: true
    Keys.onEscapePressed: controller.cancelled()
    Keys.onReturnPressed: if (start.enabled) start.clicked()

    // Four flat panels keep the selected pixels unobscured.
    Repeater {
        model: [Qt.rect(0, 0, root.width, box.y),
                Qt.rect(0, box.y, box.x, box.height),
                Qt.rect(box.x + box.width, box.y, root.width - box.x - box.width, box.height),
                Qt.rect(0, box.y + box.height, root.width, root.height - box.y - box.height)]
        Rectangle {
            required property rect modelData
            x: modelData.x
            y: modelData.y
            width: modelData.width
            height: modelData.height
            color: "#75000000"
        }
    }
    MouseArea {
        id: drag
        anchors.fill: parent
        cursorShape: root.controller.permission ? Qt.ArrowCursor : Qt.CrossCursor
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        property point anchor
        onPressed: mouse => {
            if (mouse.button === Qt.RightButton) { root.controller.cancelled(); return }
            if (root.controller.permission) return
            anchor = Qt.point(mouse.x, mouse.y)
            root.selection = Qt.rect(anchor.x, anchor.y, 0, 0)
        }
        onPositionChanged: mouse => {
            if (!pressed || root.controller.permission) return
            const px = Math.max(0, Math.min(width, mouse.x))
            const py = Math.max(0, Math.min(height, mouse.y))
            root.selection = Qt.rect(Math.min(anchor.x, px), Math.min(anchor.y, py),
                                     Math.abs(px - anchor.x), Math.abs(py - anchor.y))
        }
    }
    Rectangle {
        id: box
        x: root.selection.x
        y: root.selection.y
        width: root.selection.width
        height: root.selection.height
        color: "transparent"
        border.width: root.selected ? 2 : 0
        border.color: "white"
        MouseArea {
            anchors.fill: parent
            cursorShape: Qt.SizeAllCursor
            property point origin
            onPressed: mouse => origin = Qt.point(mouse.x, mouse.y)
            onPositionChanged: mouse => {
                if (!pressed) return
                root.selection = Qt.rect(Math.max(0, Math.min(root.width - width, box.x + mouse.x - origin.x)),
                                         Math.max(0, Math.min(root.height - height, box.y + mouse.y - origin.y)),
                                         width, height)
            }
        }
        Repeater {
            model: root.selected && !drag.pressed ? 4 : 0
            Item {
                id: grip
                required property int index
                readonly property bool rightEdge: index % 2 === 1
                readonly property bool bottomEdge: index >= 2
                x: (rightEdge ? box.width : 0) - width / 2
                y: (bottomEdge ? box.height : 0) - height / 2
                width: 26
                height: 26
                Rectangle {
                    anchors.centerIn: parent
                    width: 11
                    height: 11
                    radius: 6
                    border.color: "#80000000"
                    color: "white"
                }
                MouseArea {
                    anchors.fill: parent
                    cursorShape: grip.rightEdge === grip.bottomEdge ? Qt.SizeFDiagCursor : Qt.SizeBDiagCursor
                    property point opposite
                    onPressed: opposite = Qt.point(box.x + (grip.rightEdge ? 0 : box.width),
                                                   box.y + (grip.bottomEdge ? 0 : box.height))
                    onPositionChanged: mouse => {
                        if (!pressed) return
                        const p = mapToItem(root, mouse.x, mouse.y)
                        const px = grip.rightEdge ? Math.min(root.width, Math.max(opposite.x + 1, p.x))
                                                  : Math.max(0, Math.min(opposite.x - 1, p.x))
                        const py = grip.bottomEdge ? Math.min(root.height, Math.max(opposite.y + 1, p.y))
                                                   : Math.max(0, Math.min(opposite.y - 1, p.y))
                        root.selection = Qt.rect(Math.min(opposite.x, px), Math.min(opposite.y, py),
                                                 Math.abs(px - opposite.x), Math.abs(py - opposite.y))
                    }
                }
            }
        }
    }

    GlassSurface {
        visible: !drag.pressed
        width: Math.min(root.width, Math.max(340, row.implicitWidth + 28))
        height: column.implicitHeight + 24
        x: Math.max(0, Math.min(root.width - width, (root.selected ? box.x + box.width / 2 : root.width / 2) - width / 2))
        y: !root.selected ? (root.height - height) / 2
           : box.y + box.height + 16 + height < root.height ? box.y + box.height + 16
           : Math.max(0, box.y - height - 16)
        glassBg: ComponentTokens.panelGlassBackground
        glassBgTop: ComponentTokens.panelGlassBackgroundTop
        glassHighlight: ComponentTokens.panelGlassHighlight
        glassBorder: ComponentTokens.panelGlassBorder
        glassRadius: 16
        ColumnLayout {
            id: column
            anchors.centerIn: parent
            width: parent.width - 24
            spacing: 10
            Text {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignHCenter
                color: SemanticTokens.textPrimary
                font.pixelSize: 14
                text: root.controller.hint || (root.selected
                    ? Math.round(box.width * Screen.devicePixelRatio) + " × " + Math.round(box.height * Screen.devicePixelRatio) + " px"
                    : qsTr("Drag around the scrolling content. Leave fixed bars outside."))
            }
            RowLayout {
                id: row
                Layout.alignment: Qt.AlignHCenter
                DialogButton { text: qsTr("Cancel"); onClicked: root.controller.cancelled() }
                DialogButton {
                    visible: !root.controller.permission
                    text: root.classic ? "Classic" : "Vision"
                    onClicked: root.classic = !root.classic
                }
                DialogButton {
                    visible: !root.controller.permission && root.selected
                    text: qsTranslate("AreaControls", "↓ Auto-Scroll")
                    onClicked: root.controller.begin(root.selection, false, true)
                }
                DialogButton {
                    id: start
                    objectName: "startCapture"
                    style: "primary"
                    enabled: root.selected || root.controller.permission
                    text: root.controller.permission ? qsTr("Open System Settings") : qsTr("Start Capture")
                    onClicked: root.controller.permission ? root.controller.settings() : root.controller.begin(root.selection, root.classic, false)
                }
            }
        }
    }
}
