import QtQuick
import QtQuick.Layouts
import SnapTrayQml
import SnapTray.Scroll 1.0

GlassSurface {
    id: hud
    required property var controller
    readonly property string phase: controller.status
    readonly property bool recovering: phase === "capturing" && controller.recovering
    readonly property bool failed: phase === "failed"
    readonly property bool expanded: height > controller.toolbarHeight && !failed
    readonly property string hint: {
        if (controller.message) return controller.message
        if (!controller.manual) return qsTr("Do not scroll manually or switch windows.")
        if (phase === "checking") return qsTr("Checking final frame")
        return phase === "capturing" ? qsTr("Scroll down slowly. Stop when ready to finish.")
                                     : qsTr("Getting ready…")
    }
    readonly property int recoveryHeight: Math.ceil(instruction.y + instruction.implicitHeight + toolbar.height + 20)
    glassBg: ComponentTokens.panelGlassBackground
    glassBgTop: ComponentTokens.panelGlassBackgroundTop
    glassHighlight: ComponentTokens.panelGlassHighlight
    glassBorder: ComponentTokens.panelGlassBorder
    glassRadius: 14

    Text {
        id: failureTitle
        objectName: "failureTitle"
        visible: hud.failed
        anchors.top: parent.top
        anchors.topMargin: 12
        anchors.horizontalCenter: parent.horizontalCenter
        width: parent.width - 24
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.Wrap
        font.pixelSize: 15
        font.weight: Font.DemiBold
        color: SemanticTokens.textError
        text: qsTr("Capture stopped")
    }

    // The instruction stays visible even when there is only a title bar to dock in.
    Text {
        id: instruction
        objectName: "captureInstruction"
        anchors.top: parent.top
        anchors.topMargin: hud.failed ? failureTitle.y + failureTitle.height + 5 : hud.expanded ? 12 : 2
        anchors.horizontalCenter: parent.horizontalCenter
        width: parent.width - 24
        height: hud.expanded || hud.failed ? implicitHeight : toolbar.y - y - 1
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
        font.pixelSize: 13
        fontSizeMode: hud.expanded || hud.failed ? Text.FixedSize : Text.Fit
        minimumPixelSize: 11
        color: hud.controller.recovering ? SemanticTokens.textError
            : hud.controller.message ? SemanticTokens.textPrimary : SemanticTokens.textSecondary
        text: hud.hint
    }

    Item {
        id: preview
        objectName: "livePreview"
        visible: hud.expanded
        anchors.top: instruction.bottom
        anchors.bottom: toolbar.top
        anchors.bottomMargin: 6
        width: parent.width
        clip: true

        Item {
            anchors.top: parent.top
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
                    objectName: "growingEdge"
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
        objectName: "captureActions"
        anchors.bottomMargin: hud.failed ? 10 : 2
        anchors.bottom: parent.bottom
        anchors.horizontalCenter: parent.horizontalCenter
        width: parent.width - 20
        height: hud.failed ? 40 : 28
        readonly property bool compact: hud.width < 420
        spacing: compact ? 4 : 8
        Text {
            visible: !hud.failed && !toolbar.compact
            text: hud.controller.upward ? "↑" : "↓"
            font.pixelSize: 23
            font.weight: Font.DemiBold
            color: SemanticTokens.accentDefault
            Accessible.ignored: true
        }
        RowLayout {
            visible: !hud.failed
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            spacing: toolbar.spacing
            Text {
                id: heading
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                font.pixelSize: 14
                font.weight: Font.DemiBold
                color: SemanticTokens.textPrimary
                elide: Text.ElideRight
                text: hud.phase === "attaching" ? qsTr("Finding scrollable area")
                    : hud.phase === "arming" ? qsTr("Getting ready…")
                    : hud.phase === "checking" ? qsTr("Checking final frame")
                    : hud.controller.manual ? qsTr("Manual scroll")
                    : !hud.controller.canFinish ? qsTr("Checking capture")
                    : (hud.controller.upward ? qsTr("Scrolling up") : qsTr("Scrolling down"))
                visible: !pixelCount.visible || implicitWidth + pixelCount.implicitWidth + toolbar.spacing <= parent.width
            }
            Text {
                id: pixelCount
                objectName: "pixelCount"
                visible: hud.controller.pixels > 0 && !hud.failed
                Layout.fillWidth: !heading.visible
                font.pixelSize: 13
                color: SemanticTokens.textPrimary
                text: qsTr("%1 pixels").arg(hud.controller.pixels.toLocaleString(Qt.locale(), "f", 0))
            }
        }
        Item { visible: hud.failed; Layout.fillWidth: true }
        DialogButton {
            Layout.preferredHeight: toolbar.height
            objectName: "cancel"
            text: qsTr("Cancel")
            onClicked: hud.controller.cancel()
        }
        DialogButton {
            Layout.preferredHeight: toolbar.height
            objectName: "retry"
            visible: hud.failed || (hud.recovering && !hud.controller.hasSegment)
            text: qsTr("Reselect")
            onClicked: hud.controller.retry()
        }
        DialogButton {
            Layout.preferredHeight: toolbar.height
            objectName: "reviewSegment"
            visible: hud.recovering && hud.controller.hasSegment
            text: qsTr("Review segment")
            onClicked: hud.controller.reviewSegment()
        }
        DialogButton {
            Layout.preferredHeight: toolbar.height
            objectName: "finish"
            visible: !hud.failed && !hud.recovering
            enabled: hud.controller.canFinish
            text: hud.controller.manual ? qsTr("Finish") : qsTr("Finish now")
            style: "primary"
            onClicked: hud.controller.finish()
        }
        DialogButton {
            Layout.preferredHeight: toolbar.height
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
