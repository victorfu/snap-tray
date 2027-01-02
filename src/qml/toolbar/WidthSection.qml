import QtQuick
import SnapTrayQml

/**
 * WidthSection: Stroke width preview and Mosaic width presets.
 *
 * Non-Mosaic tools use the original 28x28 preview. Mosaic replaces it with
 * three common-width shortcuts.
 */
Item {
    id: root
    objectName: "widthSection"
    property var viewModel: null
    readonly property bool hasViewModel: root.viewModel !== null && root.viewModel !== undefined
    readonly property int currentWidthValue: root.hasViewModel ? root.viewModel.currentWidth : 1
    readonly property int minWidthValue: root.hasViewModel ? root.viewModel.minWidth : 1
    readonly property int maxWidthValue: root.hasViewModel ? root.viewModel.maxWidth : 1
    readonly property bool mosaicActive: root.hasViewModel && root.viewModel.mosaicActive
    readonly property var mosaicWidthPresetModel: root.hasViewModel
                                                    ? root.viewModel.mosaicWidthPresetOptions
                                                    : []
    readonly property int controlSpacing: ComponentTokens.toolOptionGap
    readonly property int sectionPadding: 3
    readonly property int sectionTrailingPadding: 1

    implicitWidth: root.mosaicActive
        ? root.sectionPadding + mosaicWidthPresetRow.width + root.sectionTrailingPadding
        : previewSlot.width
    implicitHeight: 28
    width: implicitWidth
    height: implicitHeight

    Row {
        anchors.left: parent.left
        anchors.leftMargin: root.mosaicActive ? root.sectionPadding : 0
        anchors.verticalCenter: parent.verticalCenter
        height: root.height
        spacing: root.controlSpacing

        Item {
            id: previewSlot
            objectName: "widthPreviewSlot"
            visible: !root.mosaicActive
            width: 28
            height: 28

            // Screen readers (#248): the width is only adjustable with the
            // mouse wheel, so offer it as a slider with increase/decrease.
            // Qt's accessibility value interface reads value, minimumValue,
            // maximumValue and stepSize from the item for the Slider role.
            readonly property real value: root.currentWidthValue
            readonly property real minimumValue: root.minWidthValue
            readonly property real maximumValue: root.maxWidthValue
            readonly property real stepSize: 1
            activeFocusOnTab: enabled
            Accessible.role: Accessible.Slider
            Accessible.name: qsTr("Width") + ", " + root.currentWidthValue
            Accessible.onIncreaseAction: if (root.hasViewModel) root.viewModel.handleWidthWheelDelta(1)
            Accessible.onDecreaseAction: if (root.hasViewModel) root.viewModel.handleWidthWheelDelta(-1)

            // Stroke width sample
            Rectangle {
                id: widthPreviewContainer
                objectName: "widthPreviewContainer"
                anchors.centerIn: parent
                width: 22
                height: 22
                radius: ComponentTokens.annotationControlRadius
                color: ComponentTokens.annotationSelected

                // Width preview dot
                Rectangle {
                    id: widthDot
                    objectName: "widthPreviewDot"

                    readonly property real minDot: 4
                    readonly property real maxDot: 20
                    readonly property real ratio: (root.currentWidthValue - root.minWidthValue) /
                                                  Math.max(1, root.maxWidthValue - root.minWidthValue)

                    // Even diameters keep the dot on whole pixels inside the
                    // 22px container; half-pixel offsets render lopsided on
                    // the software scene graph (Windows 10).
                    width: 2 * Math.round((minDot + ratio * (maxDot - minDot)) / 2)
                    height: width
                    x: (parent.width - width) / 2
                    y: (parent.height - height) / 2
                    radius: width / 2
                    color: "white"
                }
            }
        }

        Row {
            id: mosaicWidthPresetRow
            objectName: "mosaicWidthPresetRow"
            visible: root.mosaicActive
            spacing: root.controlSpacing
            anchors.verticalCenter: parent.verticalCenter

            Repeater {
                model: root.mosaicWidthPresetModel

                Rectangle {
                    required property var modelData

                    objectName: "mosaicWidthPresetButton_" + modelData.value
                    activeFocusOnTab: enabled
                    Accessible.role: Accessible.RadioButton
                    Accessible.name: qsTr("Width") + ", " + modelData.value
                    Accessible.checkable: true
                    Accessible.checked: selected
                    Accessible.onPressAction: {
                        if (root.hasViewModel)
                            root.viewModel.handleMosaicWidthPresetSelected(modelData.value)
                    }
                    width: ComponentTokens.toolOptionTarget
                    height: width
                    radius: ComponentTokens.annotationControlRadius
                    readonly property bool selected: root.currentWidthValue === modelData.value
                    color: ComponentTokens.toolOptionFill(presetMouse, selected, "transparent")

                    Rectangle {
                        objectName: "mosaicWidthPresetDot_" + modelData.value
                        anchors.centerIn: parent
                        width: modelData.previewDiameter
                        height: width
                        radius: width / 2
                        color: parent.selected
                            ? ComponentTokens.toolbarIconActive
                            : ComponentTokens.annotationInk
                    }

                    MouseArea {
                        id: presetMouse
                        objectName: "mosaicWidthPresetMouseArea_" + modelData.value
                        anchors.fill: parent
                        cursorShape: CursorTokens.toolbarControl
                        hoverEnabled: true

                        onClicked: {
                            if (root.hasViewModel)
                                root.viewModel.handleMosaicWidthPresetSelected(modelData.value)
                        }

                        // Let ToolOptionsStrip consume Mosaic wheel events.
                        onWheel: function(wheel) {
                            wheel.accepted = false
                        }
                    }
                }
            }
        }
    }
}
