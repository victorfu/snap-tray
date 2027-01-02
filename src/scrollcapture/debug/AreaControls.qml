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
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            wrapMode: Text.Wrap
            font.pixelSize: 13
            color: SemanticTokens.textPrimary
            text: bar.controller.hint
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
                visible: bar.autoMode || bar.controller.direction !== 2
                enabled: bar.controller.length > 0 && !bar.controller.working
                text: bar.autoMode ? qsTr("Stop Auto-Scroll") : qsTr("↓ Auto-Scroll")
                onClicked: bar.controller.automatic(false)
            }
            DialogButton {
                objectName: "scrollRight"
                visible: !bar.autoMode && bar.controller.direction !== 1
                enabled: bar.controller.length > 0 && !bar.controller.working
                text: bar.controller.direction === 2 ? qsTr("Auto-Scroll →") : "→"
                Accessible.name: qsTr("Scroll right automatically")
                onClicked: bar.controller.automatic(true)
            }
            DialogButton {
                visible: bar.controller.permission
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
