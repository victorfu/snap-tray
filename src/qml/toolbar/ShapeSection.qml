pragma ComponentBehavior: Bound
import QtQuick
import SnapTrayQml

/**
 * ShapeSection: Shape type (rectangle/ellipse) + fill mode (outline/filled) toggle.
 *
 * Layout: [Rectangle] [Ellipse] | [FillToggle]
 */
Item {
    id: root
    property var viewModel: null
    readonly property bool hasViewModel: root.viewModel !== null && root.viewModel !== undefined
    readonly property var shapeOptionsModel: root.hasViewModel ? root.viewModel.shapeOptions : []
    readonly property var shapeFillOptionsModel: root.hasViewModel ? root.viewModel.shapeFillOptions : []
    readonly property int shapeTypeValue: root.hasViewModel ? root.viewModel.shapeType : 0
    readonly property int shapeFillModeValue: root.hasViewModel ? root.viewModel.shapeFillMode : 0

    readonly property int sectionPadding: 3

    implicitWidth: sectionPadding + shapeRow.width + ComponentTokens.toolOptionGap + fillBtn.width + 1
    implicitHeight: ComponentTokens.toolOptionTarget
    width: implicitWidth
    height: implicitHeight

    // Shape type buttons
    Row {
        id: shapeRow
        // A selected shape keeps its type; only new shapes choose one (#224).
        visible: !root.hasViewModel || root.viewModel.shapeTypeEditable
        width: visible ? implicitWidth : 0
        spacing: ComponentTokens.toolOptionGap
        anchors.left: parent.left
        anchors.leftMargin: root.sectionPadding
        anchors.verticalCenter: parent.verticalCenter

        Repeater {
            model: root.shapeOptionsModel

            Rectangle {
                id: shape
                required property var modelData
                width: ComponentTokens.toolOptionTarget
                height: width
                radius: ComponentTokens.annotationControlRadius
                // Screen readers (#248).
                activeFocusOnTab: enabled
                Accessible.role: Accessible.RadioButton
                Accessible.name: shape.modelData.iconKey === "ellipse" ? qsTr("Ellipse") : qsTr("Rectangle")
                Accessible.checkable: true
                Accessible.checked: root.shapeTypeValue === shape.modelData.value
                Accessible.onPressAction: {
                    if (root.hasViewModel)
                        root.viewModel.handleShapeTypeSelected(shape.modelData.value)
                }
                color: ComponentTokens.toolOptionFill(shapeMouse, root.shapeTypeValue === shape.modelData.value, "transparent")

                SvgIcon {
                    anchors.centerIn: parent
                    source: "qrc:/icons/icons/" + shape.modelData.iconKey + ".svg"
                    iconSize: 14
                    color: root.shapeTypeValue === shape.modelData.value
                        ? ComponentTokens.toolbarIconActive
                        : ComponentTokens.annotationInk
                }

                MouseArea {
                    id: shapeMouse
                    anchors.fill: parent
                    cursorShape: CursorTokens.toolbarControl
                    hoverEnabled: true
                    onClicked: {
                        if (root.hasViewModel)
                            root.viewModel.handleShapeTypeSelected(shape.modelData.value)
                    }
                }
            }
        }
    }

    // Fill mode toggle
    Rectangle {
        id: fillBtn
        anchors.left: shapeRow.right
        anchors.leftMargin: ComponentTokens.toolOptionGap
        anchors.verticalCenter: parent.verticalCenter
        width: ComponentTokens.toolOptionTarget
        height: width
        radius: ComponentTokens.annotationControlRadius
        // A toggle between outline and filled (#248): a checkbox, not a cycle.
        activeFocusOnTab: enabled
        Accessible.role: Accessible.CheckBox
        Accessible.name: qsTr("Filled")
        Accessible.checkable: true
        Accessible.checked: root.shapeFillModeValue === 1
        Accessible.onPressAction: fillBtn.toggleFill()
        Accessible.onToggleAction: fillBtn.toggleFill()
        // Toggle between 0 (outline) and 1 (filled)
        function toggleFill() {
            if (root.hasViewModel)
                root.viewModel.handleShapeFillModeSelected(root.shapeFillModeValue === 0 ? 1 : 0)
        }
        color: ComponentTokens.toolOptionFill(fillMouse, root.shapeFillModeValue === 1, "transparent")

        SvgIcon {
            anchors.centerIn: parent
            source: {
                var opts = root.shapeFillOptionsModel
                for (var i = 0; i < opts.length; i++) {
                    if (opts[i].value === root.shapeFillModeValue)
                        return "qrc:/icons/icons/" + opts[i].iconKey + ".svg"
                }
                return "qrc:/icons/icons/shape-outline.svg"
            }
            iconSize: 14
            color: root.shapeFillModeValue === 1
                ? ComponentTokens.toolbarIconActive
                : ComponentTokens.annotationInk
        }

        MouseArea {
            id: fillMouse
            anchors.fill: parent
            cursorShape: CursorTokens.toolbarControl
            hoverEnabled: true
            onClicked: fillBtn.toggleFill()
        }
    }
}
