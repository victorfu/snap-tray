import QtQuick
import QtQuick.Layouts
import SnapTrayQml
import SnapTray.Scroll 1.0

GlassSurface {
    id: hud
    required property var controller
    readonly property string phase: controller.status
    readonly property bool compact: height < 90
    readonly property bool failed: phase === "failed"
    glassBg: ComponentTokens.panelGlassBackground
    glassBgTop: ComponentTokens.panelGlassBackgroundTop
    glassHighlight: ComponentTokens.panelGlassHighlight
    glassBorder: ComponentTokens.panelGlassBorder
    glassRadius: 14

    RowLayout {
        anchors.fill: parent
        anchors.margins: hud.compact ? 7 : 12
        spacing: 9
        ScrollRaster {
            visible: hud.controller.pixels > 0
            image: hud.controller.thumbnail
            Layout.preferredWidth: 62
            Layout.preferredHeight: hud.compact ? 48 : 74
        }
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 4
            Text {
                Layout.fillWidth: true
                font.pixelSize: 16
                font.weight: Font.DemiBold
                color: hud.failed ? SemanticTokens.statusError : SemanticTokens.textPrimary
                text: hud.failed ? qsTr("擷取中止")
                    : hud.phase === "attaching" ? qsTr("正在辨識捲動區域")
                    : hud.phase === "arming" ? qsTr("準備中，請稍候")
                    : hud.phase === "checking" ? qsTr("正在核對末幀")
                    : !hud.controller.canFinish ? qsTr("正在核對畫面")
                    : (hud.controller.upward ? qsTr("向上擷取 · %1 px") : qsTr("向下擷取 · %1 px")).arg(hud.controller.pixels)
            }
            Text {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                maximumLineCount: hud.compact ? 1 : 3
                elide: Text.ElideRight
                font.pixelSize: 13
                color: SemanticTokens.textSecondary
                text: hud.controller.message || qsTr("請勿手動捲動或切換視窗。")
            }
        }
        DialogButton {
            objectName: "cancel"
            text: qsTr("取消")
            style: "ghost"
            onClicked: hud.controller.cancel()
        }
        DialogButton {
            objectName: "retry"
            visible: hud.failed
            text: qsTr("重新選取")
            onClicked: hud.controller.retry()
        }
        DialogButton {
            objectName: "finish"
            visible: !hud.failed
            enabled: hud.controller.canFinish
            text: qsTr("提前完成")
            style: "primary"
            onClicked: hud.controller.finish()
        }
    }
}
