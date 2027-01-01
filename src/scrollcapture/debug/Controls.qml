import QtQuick
import QtQuick.Layouts
import SnapTrayQml
import SnapTray.Scroll 1.0

GlassSurface {
    id: hud
    required property var controller
    readonly property string phase: controller.status
    readonly property bool failed: phase === "failed"
    readonly property bool expanded: height > controller.toolbarHeight && !failed
    readonly property string hint: qsTr("Do not scroll manually or switch windows.")
    glassBg: ComponentTokens.panelGlassBackground
    glassBgTop: ComponentTokens.panelGlassBackgroundTop
    glassHighlight: ComponentTokens.panelGlassHighlight
    glassBorder: ComponentTokens.panelGlassBorder
    glassRadius: 14

    Item {
        id: preview
        objectName: "livePreview"
        visible: hud.expanded
        anchors.top: parent.top
        anchors.bottom: toolbar.top
        width: parent.width
        clip: true

        Text {
            id: hintLabel
            anchors.top: parent.top
            anchors.topMargin: 12
            width: parent.width - 24
            anchors.horizontalCenter: parent.horizontalCenter
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            font.pixelSize: 13
            color: SemanticTokens.textSecondary
            text: hud.hint
        }
        Item {
            anchors.top: hintLabel.bottom
            anchors.bottom: parent.bottom
            anchors.margins: 14
            anchors.horizontalCenter: parent.horizontalCenter
            width: parent.width - 28
            readonly property size pixels: hud.controller.thumbnailSize
            readonly property real scaleFactor: Math.min(width / Math.max(1, pixels.width),
                                                         height / Math.max(1, pixels.height))
            ScrollRaster {
                id: thumbnail
                objectName: "liveThumbnail"
                anchors.centerIn: parent
                visible: parent.pixels.width > 0
                image: hud.controller.thumbnail
                width: Math.max(1, parent.pixels.width * parent.scaleFactor)
                height: Math.max(1, parent.pixels.height * parent.scaleFactor)
                Behavior on width { NumberAnimation { duration: SemanticTokens.reducedMotion ? 0 : SemanticTokens.durationFast } }
                Behavior on height { NumberAnimation { duration: SemanticTokens.reducedMotion ? 0 : SemanticTokens.durationFast } }
                Rectangle {
                    width: parent.width
                    height: 3
                    y: hud.controller.upward ? -height : parent.height
                    color: SemanticTokens.accentDefault
                }
            }
        }
        Rectangle {
            anchors.bottom: parent.bottom
            anchors.horizontalCenter: parent.horizontalCenter
            width: parent.width - 24
            height: 1
            color: hud.glassBorder
        }
    }

    RowLayout {
        id: toolbar
        anchors.bottom: parent.bottom
        anchors.horizontalCenter: parent.horizontalCenter
        width: parent.width - 20
        height: hud.failed ? parent.height : hud.controller.toolbarHeight
        spacing: 8
        Text {
            visible: !hud.failed
            text: hud.controller.upward ? "↑" : "↓"
            font.pixelSize: 28
            font.weight: Font.DemiBold
            color: SemanticTokens.accentDefault
            Accessible.ignored: true
        }
        ColumnLayout {
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            spacing: 3
            Text {
                Layout.fillWidth: true
                font.pixelSize: 15
                font.weight: Font.DemiBold
                color: hud.failed ? SemanticTokens.textError : SemanticTokens.textPrimary
                elide: Text.ElideRight
                text: hud.failed ? qsTr("Capture stopped")
                    : hud.phase === "attaching" ? qsTr("Finding scrollable area")
                    : hud.phase === "arming" ? qsTr("Getting ready…")
                    : hud.phase === "checking" ? qsTr("Checking final frame")
                    : !hud.controller.canFinish ? qsTr("Checking capture")
                    : (hud.controller.upward ? qsTr("Scrolling up") : qsTr("Scrolling down"))
            }
            Text {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                maximumLineCount: hud.failed ? 3 : 1
                textFormat: Text.PlainText
                elide: Text.ElideRight
                font.pixelSize: 13
                color: SemanticTokens.textSecondary
                text: hud.controller.message || (hud.controller.pixels > 0
                    ? qsTr("%1 pixels").arg(hud.controller.pixels.toLocaleString(Qt.locale(), "f", 0)) : hud.expanded ? "" : hud.hint)
            }
        }
        DialogButton {
            objectName: "cancel"
            text: qsTr("Cancel")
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
        DialogButton {
            objectName: "toggleThumbnail"
            visible: hud.controller.canExpand
            enabled: hud.phase === "arming" || hud.phase === "capturing"
            Layout.preferredWidth: 40
            style: "ghost"
            SvgIcon {
                anchors.centerIn: parent
                source: "qrc:/icons/icons/chevron-down.svg"
                iconSize: ComponentTokens.iconSizeMenu
                rotation: hud.expanded ? 0 : 180
                color: parent.enabled ? SemanticTokens.textPrimary : ComponentTokens.buttonDisabledText
            }
            Accessible.name: hud.expanded ? qsTr("Hide preview") : qsTr("Show preview")
            onClicked: hud.controller.toggleThumbnail()
        }
    }
}
