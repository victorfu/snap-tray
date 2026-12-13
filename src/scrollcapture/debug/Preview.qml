import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import SnapTrayQml
import SnapTray.Scroll 1.0

Rectangle {
    id: root
    required property var controller
    readonly property size pixels: controller.dimensions
    readonly property real factor: viewport.width * zoom / Math.max(1, pixels.width)
    property real zoom: 1
    color: SemanticTokens.backgroundPrimary
    focus: true
    Keys.onEscapePressed: controller.cancel()
    Shortcut { sequence: "Home"; onActivated: viewport.contentY = 0 }
    Shortcut { sequence: "End"; onActivated: root.jumpToBottom() }

    function jumpToBottom() { viewport.contentY = Math.max(0, viewport.contentHeight - viewport.height) }
    function magnify(value) {
        const y = viewport.contentY / Math.max(1, viewport.contentHeight - viewport.height)
        const x = viewport.contentX / Math.max(1, viewport.contentWidth - viewport.width)
        zoom = value
        viewport.contentY = y * Math.max(0, viewport.contentHeight - viewport.height)
        viewport.contentX = x * Math.max(0, viewport.contentWidth - viewport.width)
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 16
        spacing: 12
        RowLayout {
            Text {
                text: qsTr("長截圖片段")
                font.pixelSize: 18
                font.weight: Font.DemiBold
                color: SemanticTokens.textPrimary
            }
            Text {
                Layout.fillWidth: true
                elide: Text.ElideRight
                text: qsTr("未確認首尾 · %1 × %2 px").arg(root.pixels.width).arg(root.pixels.height)
                color: SemanticTokens.textSecondary
            }
            DialogButton { text: "−"; Accessible.name: qsTr("縮小"); Layout.preferredWidth: 40; enabled: root.zoom > 1; onClicked: root.magnify(root.zoom - 0.25) }
            Text { text: Math.round(root.zoom * 100) + "%"; color: SemanticTokens.textPrimary }
            DialogButton { text: "+"; Accessible.name: qsTr("放大"); Layout.preferredWidth: 40; enabled: root.zoom < 3; onClicked: root.magnify(root.zoom + 0.25) }
            DialogButton { text: qsTr("符合寬度"); onClicked: root.magnify(1) }
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            color: SemanticTokens.backgroundElevated
            radius: SemanticTokens.radiusMedium
            Item {
                id: paper
                anchors.fill: parent
                anchors.margins: 10
                anchors.rightMargin: 142
                clip: true
                ScrollRaster {
                    image: root.controller.image
                    width: viewport.width
                    height: Math.max(0, Math.min(viewport.height, viewport.contentHeight))
                    region: Qt.rect(viewport.contentX / root.factor, viewport.contentY / root.factor,
                                    width / root.factor, height / root.factor)
                }
                Flickable {
                    id: viewport
                    anchors.fill: parent
                    contentWidth: width * root.zoom
                    contentHeight: Math.max(0, root.pixels.height * root.factor)
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: ScrollBar {}
                    ScrollBar.horizontal: ScrollBar {}
                }
            }
            ColumnLayout {
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                anchors.right: parent.right
                anchors.margins: 10
                width: 118
                Item {
                    id: rail
                    Layout.fillHeight: true
                    Layout.fillWidth: true
                    readonly property real ratio: Math.min(width / Math.max(1, root.pixels.width),
                                                            height / Math.max(1, root.pixels.height))
                    ScrollRaster {
                        image: root.controller.image
                        width: Math.max(1, root.pixels.width * rail.ratio)
                        height: Math.max(1, root.pixels.height * rail.ratio)
                        anchors.centerIn: parent
                        Rectangle {
                            x: viewport.visibleArea.xPosition * parent.width
                            y: viewport.visibleArea.yPosition * parent.height
                            width: viewport.visibleArea.widthRatio * parent.width
                            height: viewport.visibleArea.heightRatio * parent.height
                            color: Qt.alpha(SemanticTokens.accentDefault, 0.15)
                            border.color: SemanticTokens.accentDefault
                            border.width: 2
                        }
                        MouseArea {
                            anchors.fill: parent
                            cursorShape: Qt.PointingHandCursor
                            function jump(mouse) {
                                viewport.contentX = Math.max(0, Math.min(viewport.contentWidth - viewport.width,
                                    mouse.x / width * viewport.contentWidth - viewport.width / 2))
                                viewport.contentY = Math.max(0, Math.min(viewport.contentHeight - viewport.height,
                                    mouse.y / height * viewport.contentHeight - viewport.height / 2))
                            }
                            onPressed: mouse => jump(mouse)
                            onPositionChanged: mouse => { if (pressed) jump(mouse) }
                        }
                    }
                }
                DialogButton { Layout.fillWidth: true; text: qsTr("頂端"); onClicked: viewport.contentY = 0 }
                DialogButton { Layout.fillWidth: true; text: qsTr("底端"); onClicked: root.jumpToBottom() }
            }
        }
        RowLayout {
            enabled: !root.controller.delivering
            DialogButton { text: qsTr("關閉"); onClicked: root.controller.cancel() }
            Text {
                Layout.fillWidth: true
                text: root.controller.delivering ? qsTr("處理中…") : root.controller.message
                color: SemanticTokens.textSecondary
                elide: Text.ElideMiddle
            }
            DialogButton { objectName: "pin"; text: qsTr("釘選片段"); onClicked: root.controller.pin() }
            DialogButton { objectName: "save"; text: qsTr("儲存片段"); onClicked: root.controller.save() }
            DialogButton { objectName: "copy"; style: "primary"; text: qsTr("複製片段"); onClicked: root.controller.copy() }
        }
    }
}
