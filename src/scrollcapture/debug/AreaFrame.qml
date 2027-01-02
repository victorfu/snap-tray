import QtQuick
import SnapTrayQml
import SnapTray.Scroll 1.0

Item {
    id: root
    required property var controller
    readonly property rect box: controller.box
    readonly property bool dockLeft: box.x >= width - box.x - box.width
    readonly property rect toolbar: controller.toolbar
    readonly property real above: Math.min(box.y, toolbar.y)
    readonly property real below: height - Math.max(box.y + box.height, toolbar.y + toolbar.height)
    readonly property bool side: space >= 118 || Math.max(above, below) < 110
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
        readonly property real gap: 10
        width: root.side ? Math.max(96, Math.min(300, root.box.width, root.space - 2 * gap))
                         : Math.min(root.width - 2 * gap, Math.max(160, root.box.width))
        height: root.side ? Math.min(root.height - 2 * gap, Math.max(100, root.box.height))
                          : Math.min(150, root.box.height, Math.max(root.above, root.below) - 2 * gap)
        x: !root.side ? Math.max(gap, Math.min(root.width - width - gap, root.box.x + (root.box.width - width) / 2))
           : root.dockLeft ? Math.max(gap, root.box.x - width - gap)
           : Math.min(root.width - width - gap, root.box.x + root.box.width + gap)
        y: !root.side ? (root.above > root.below ? root.above - height - gap : root.height - root.below + gap)
           : Math.min(root.height - height - gap, Math.max(gap, root.box.y + (root.box.height - height) / 2))
        glassBg: ComponentTokens.panelGlassBackground
        glassBgTop: ComponentTokens.panelGlassBackgroundTop
        glassHighlight: ComponentTokens.panelGlassHighlight
        glassBorder: ComponentTokens.panelGlassBorder
        glassRadius: 14
        AreaPreview {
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
