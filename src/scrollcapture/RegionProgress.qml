import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import SnapTrayQml

GlassSurface {
    id: bar
    required property var controller
    glassBg: SemanticTokens.captureOverlayPanelBg
    glassBgTop: SemanticTokens.captureOverlayPanelBgTop
    glassHighlight: SemanticTokens.captureOverlayPanelHighlight
    glassBorder: SemanticTokens.captureOverlayPanelBorder
    glassRadius: height / 2

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 15
        anchors.rightMargin: 6
        spacing: 6
        Rectangle {
            width: 8
            height: 8
            radius: 4
            color: bar.controller.tooFast ? "#ffb648" : bar.controller.pixels ? "#64e7be" : SemanticTokens.captureOverlayIconNormal
        }
        Text {
            id: status
            objectName: "progressText"
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            Layout.leftMargin: 3
            color: SemanticTokens.captureOverlayHintText
            font.pixelSize: 13
            font.weight: Font.Medium
            fontSizeMode: Text.Fit
            minimumPixelSize: 11
            maximumLineCount: 1
            elide: Text.ElideRight
            readonly property string count: bar.controller.pixels.toLocaleString(Qt.locale(), "f", 0) + " px"
            text: !bar.controller.pixels ? qsTr("Getting ready…")
                : bar.controller.tooFast ? qsTr("Scroll more slowly")
                : bar.controller.manual ? qsTranslate("RegionPick", "Manual")
                    + (!bar.controller.moving ? " ↕  " : bar.controller.upward ? " ↑  " : " ↓  ") + count
                : (bar.controller.upward ? "↑  " : "↓  ") + count
        }
        Button {
            id: finish
            objectName: "finish"
            enabled: bar.controller.pixels > 0
            Layout.preferredHeight: 30
            leftPadding: 12
            rightPadding: 8
            text: qsTr("Finish")
            Accessible.name: text
            onClicked: bar.controller.finish()
            opacity: enabled ? 1 : 0.6
            background: Rectangle {
                radius: height / 2
                color: finish.down ? "#c4c8cf" : finish.hovered ? "white" : "#f2f3f5"
            }
            contentItem: RowLayout {
                spacing: 6
                Text {
                    font.pixelSize: 13
                    font.weight: Font.DemiBold
                    text: finish.text
                    color: "#202127"
                }
                Rectangle {
                    implicitWidth: key.implicitWidth + 8
                    implicitHeight: 18
                    radius: 5
                    color: Qt.rgba(0, 0, 0, 0.07)
                    Text {
                        id: key
                        anchors.centerIn: parent
                        font.pixelSize: 11
                        color: "#42434a"
                        text: "Esc"
                    }
                }
            }
        }
        Button {
            id: cancel
            objectName: "cancel"
            Layout.preferredWidth: 30
            Layout.preferredHeight: 30
            Accessible.name: qsTr("Cancel")
            ToolTip.text: Accessible.name
            ToolTip.delay: 450
            ToolTip.visible: hovered
            onClicked: bar.controller.requestClose()
            background: Rectangle {
                radius: width / 2
                color: cancel.down ? SemanticTokens.captureOverlayPanelBorder
                     : cancel.hovered ? SemanticTokens.captureOverlayControlHoverBg : "transparent"
            }
            contentItem: Text {
                text: "×"
                font.pixelSize: 19
                color: SemanticTokens.captureOverlayHintText
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
            }
        }
    }
}
