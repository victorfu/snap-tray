import QtQuick
import QtQuick.Layouts
import SnapTrayQml

GlassSurface {
    id: bar
    required property var controller
    readonly property bool autoMode: controller.mode !== 0
    glassBg: ComponentTokens.panelGlassBackground
    glassBgTop: ComponentTokens.panelGlassBackgroundTop
    glassHighlight: ComponentTokens.panelGlassHighlight
    glassBorder: ComponentTokens.panelGlassBorder
    glassRadius: 16
    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 10
        spacing: 6
        Text {
            Layout.fillWidth: true
            Layout.fillHeight: true
            transform: Translate { id: shake }
            SequentialAnimation {
                id: warning
                loops: 5
                NumberAnimation { target: shake; property: "x"; to: -4; duration: 25 }
                NumberAnimation { target: shake; property: "x"; to: 4; duration: 50 }
                NumberAnimation { target: shake; property: "x"; to: 0; duration: 25 }
            }
            Connections {
                target: bar.controller
                function onMismatch() { warning.restart() }
            }
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            wrapMode: Text.Wrap
            font.pixelSize: 13
            color: SemanticTokens.textPrimary
            text: bar.controller.hint || bar.controller.length.toLocaleString(Qt.locale(), "f", 0) + " px"
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            DialogButton {
                objectName: "cancelArea"
                text: qsTr("Cancel")
                onClicked: bar.controller.cancelled()
            }
            Item { Layout.fillWidth: true }
            DialogButton {
                objectName: "scrollDown"
                visible: bar.autoMode || bar.controller.direction === 0
                enabled: bar.controller.length > 0 && !bar.controller.working
                text: bar.autoMode ? qsTr("Stop") : qsTr("↓ Auto-Scroll")
                onClicked: bar.controller.automatic(false)
            }
            DialogButton {
                objectName: "scrollRight"
                visible: !bar.autoMode && !bar.controller.permission && bar.controller.direction === 0
                enabled: bar.controller.length > 0 && !bar.controller.working
                text: "→"
                Accessible.name: qsTr("Scroll right automatically")
                onClicked: bar.controller.automatic(true)
            }
            DialogButton {
                visible: bar.controller.permission && bar.controller.direction === 0
                text: qsTr("Settings")
                onClicked: bar.controller.settings()
            }
            Item { Layout.fillWidth: true }
            DialogButton {
                objectName: "doneArea"
                enabled: bar.controller.length > 0 && !bar.controller.working
                text: qsTr("Done")
                style: "primary"
                onClicked: bar.controller.finish()
            }
        }
    }
}
