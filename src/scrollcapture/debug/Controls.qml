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
                color: hud.failed ? SemanticTokens.textError : SemanticTokens.textPrimary
                elide: Text.ElideRight
                text: hud.failed ? qsTr("Capture stopped")
                    : hud.phase === "attaching" ? qsTr("Finding scrollable area")
                    : hud.phase === "arming" ? qsTr("Getting ready…")
                    : hud.phase === "checking" ? qsTr("Checking final frame")
                    : !hud.controller.canFinish ? qsTr("Checking capture")
                    : (hud.controller.upward ? qsTr("Scrolling up · %1 px") : qsTr("Scrolling down · %1 px")).arg(hud.controller.pixels)
            }
            Text {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                maximumLineCount: hud.compact ? 1 : 3
                textFormat: Text.PlainText
                elide: Text.ElideRight
                font.pixelSize: 13
                color: SemanticTokens.textSecondary
                text: hud.controller.message || qsTr("Do not scroll manually or switch windows.")
            }
        }
        DialogButton {
            objectName: "cancel"
            text: qsTr("Cancel")
            style: "ghost"
            onClicked: hud.controller.cancel()
        }
        DialogButton {
            objectName: "retry"
            visible: hud.failed
            text: qsTr("Reselect")
            onClicked: hud.controller.retry()
        }
        DialogButton {
            objectName: "finish"
            visible: !hud.failed
            enabled: hud.controller.canFinish
            text: qsTr("Finish now")
            style: "primary"
            onClicked: hud.controller.finish()
        }
    }
}
