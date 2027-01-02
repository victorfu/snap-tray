import QtQuick
import SnapTrayQml
import SnapTray.Scroll 1.0

Item {
    id: root
    required property var controller
    readonly property rect box: controller.box
    readonly property bool dockLeft: box.x >= width - box.x - box.width
    readonly property real space: dockLeft ? box.x : width - box.x - box.width
    Rectangle {
        x: root.box.x - 2
        y: root.box.y - 2
        width: root.box.width + 4
        height: root.box.height + 4
        color: "transparent"
        border.color: "#2279ff"
        border.width: 2
        radius: 4
    }
    GlassSurface {
        id: card
        visible: root.controller.length > 0
        width: Math.max(90, Math.min(164, root.space - 24))
        height: Math.min(root.height - 24, Math.max(100, Math.min(400, root.box.height)))
        x: root.space < width + 18 ? 10 : root.dockLeft ? root.box.x - width - 10 : root.box.x + root.box.width + 10
        y: Math.min(root.height - height - 10, Math.max(10, root.box.y + (root.box.height - height) / 2))
        glassBg: ComponentTokens.panelGlassBackground
        glassBgTop: ComponentTokens.panelGlassBackgroundTop
        glassHighlight: ComponentTokens.panelGlassHighlight
        glassBorder: ComponentTokens.panelGlassBorder
        glassRadius: 14
        ScrollRaster {
            anchors.fill: parent
            anchors.margins: 9
            anchors.bottomMargin: 32
            image: root.controller.preview
        }
        Text {
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 8
            anchors.horizontalCenter: parent.horizontalCenter
            text: root.controller.length.toLocaleString(Qt.locale(), "f", 0) + " px"
            font.pixelSize: 12
            color: SemanticTokens.textPrimary
        }
    }
}
