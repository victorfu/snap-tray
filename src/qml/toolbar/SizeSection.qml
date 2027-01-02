pragma ComponentBehavior: Bound
import QtQuick
import SnapTrayQml

/**
 * SizeSection: Step badge size selector (S/M/L).
 */
Item {
    id: root
    property var viewModel: null
    readonly property bool hasViewModel: root.viewModel !== null && root.viewModel !== undefined
    readonly property var sizeOptionsModel: root.hasViewModel ? root.viewModel.stepBadgeSizeOptions : []
    readonly property int stepBadgeSizeValue: root.hasViewModel ? root.viewModel.stepBadgeSize : 1

    readonly property int sectionPadding: 3

    implicitWidth: sectionPadding + sizeRow.width + 1
    implicitHeight: ComponentTokens.toolOptionTarget
    width: implicitWidth
    height: implicitHeight

    Row {
        id: sizeRow
        spacing: ComponentTokens.toolOptionGap
        anchors.left: parent.left
        anchors.leftMargin: root.sectionPadding
        anchors.verticalCenter: parent.verticalCenter

        Repeater {
            model: root.sizeOptionsModel

            Rectangle {
                id: badge
                required property var modelData
                width: ComponentTokens.toolOptionTarget
                height: width
                radius: ComponentTokens.annotationControlRadius
                // Screen readers (#248): the full size name, not the S/M/L dot.
                activeFocusOnTab: enabled
                Accessible.role: Accessible.RadioButton
                Accessible.name: [qsTr("Small"), qsTr("Medium"), qsTr("Large")][badge.modelData.value] || badge.modelData.label
                Accessible.checkable: true
                Accessible.checked: root.stepBadgeSizeValue === badge.modelData.value
                Accessible.onPressAction: {
                    if (root.hasViewModel)
                        root.viewModel.handleStepBadgeSizeSelected(badge.modelData.value)
                }
                color: ComponentTokens.toolOptionFill(sizeMouse, root.stepBadgeSizeValue === badge.modelData.value, "transparent")

                Rectangle {
                    anchors.centerIn: parent
                    width: {
                        if (badge.modelData.value === 0)
                            return 6
                        if (badge.modelData.value === 1)
                            return 10
                        return 14
                    }
                    height: width
                    radius: width / 2
                    color: root.stepBadgeSizeValue === badge.modelData.value
                        ? ComponentTokens.toolbarIconActive
                        : ComponentTokens.annotationInk
                }

                MouseArea {
                    id: sizeMouse
                    anchors.fill: parent
                    cursorShape: CursorTokens.toolbarControl
                    hoverEnabled: true
                    onClicked: {
                        if (root.hasViewModel)
                            root.viewModel.handleStepBadgeSizeSelected(badge.modelData.value)
                    }
                }
            }
        }
    }
}
