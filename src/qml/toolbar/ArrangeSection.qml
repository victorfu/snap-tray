pragma ComponentBehavior: Bound
import QtQuick
import SnapTrayQml

/**
 * ArrangeSection: drawing order of the selected annotation (#268).
 *
 * Layout: [Send to Back] [Send Backward] [Bring Forward] [Bring to Front]
 * Buttons that would change nothing (already at that end) are dimmed.
 */
Item {
    id: root
    property var viewModel: null
    readonly property bool hasViewModel: root.viewModel !== null && root.viewModel !== undefined
    readonly property var optionsModel: root.hasViewModel ? root.viewModel.zOrderOptions : []

    readonly property int sectionPadding: 3
    readonly property int buttonSize: ComponentTokens.toolOptionTarget
    readonly property int buttonSpacing: ComponentTokens.toolOptionGap
    readonly property int iconSize: 14
    readonly property real disabledOpacity: 0.35

    implicitWidth: sectionPadding + buttonRow.width + 1
    implicitHeight: buttonSize
    width: implicitWidth
    height: implicitHeight

    Row {
        id: buttonRow
        spacing: root.buttonSpacing
        anchors.left: parent.left
        anchors.leftMargin: root.sectionPadding
        anchors.verticalCenter: parent.verticalCenter

        Repeater {
            model: root.optionsModel

            Rectangle {
                id: arrangeButton
                required property var modelData
                objectName: "arrangeButton_" + arrangeButton.modelData.iconKey
                readonly property bool available: root.hasViewModel
                    && (arrangeButton.modelData.raises ? root.viewModel.canRaiseSelection
                                         : root.viewModel.canLowerSelection)
                readonly property string fullName: arrangeButton.modelData.shortcut.length > 0
                    ? arrangeButton.modelData.label + " (" + arrangeButton.modelData.shortcut + ")"
                    : arrangeButton.modelData.label
                function trigger() {
                    if (arrangeButton.available)
                        root.viewModel.handleZOrderRequested(arrangeButton.modelData.value)
                }
                enabled: available
                width: root.buttonSize
                height: root.buttonSize
                radius: ComponentTokens.annotationControlRadius
                color: arrangeButton.available
                    ? ComponentTokens.toolOptionFill(arrangeMouse, false, "transparent") : "transparent"
                activeFocusOnTab: enabled
                Accessible.role: Accessible.Button
                Accessible.name: arrangeButton.fullName
                Accessible.onPressAction: arrangeButton.trigger()

                SvgIcon {
                    anchors.centerIn: parent
                    source: "qrc:/icons/icons/" + arrangeButton.modelData.iconKey + ".svg"
                    iconSize: root.iconSize
                    color: ComponentTokens.annotationInk
                    opacity: arrangeButton.available ? 1.0 : root.disabledOpacity
                }

                MouseArea {
                    id: arrangeMouse
                    anchors.fill: parent
                    cursorShape: CursorTokens.toolbarControl
                    hoverEnabled: true
                    onClicked: arrangeButton.trigger()
                }
            }
        }
    }
}
