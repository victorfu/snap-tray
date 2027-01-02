import QtQuick
import SnapTrayQml

/**
 * LineStyleSection: Line style selector button (solid/dashed/dotted) that opens a native QMenu.
 */
Item {
    id: root
    objectName: "lineStyleSection"
    property var viewModel: null
    readonly property bool hasViewModel: root.viewModel !== null && root.viewModel !== undefined

    readonly property int buttonWidth: 52
    readonly property int buttonHeight: ComponentTokens.toolOptionTarget

    implicitWidth: buttonWidth
    implicitHeight: buttonHeight
    width: implicitWidth
    height: implicitHeight

    function openMenu() {
        if (!root.hasViewModel)
            return
        var mapped = buttonRect.mapToGlobal(0, buttonRect.height)
        root.viewModel.handleLineStyleDropdown(mapped.x, mapped.y)
    }

    function lineDashPattern(styleValue) {
        if (styleValue === 1)
            return [6, 4]
        if (styleValue === 2)
            return [1, 4]
        return []
    }

    component LinePreview: Canvas {
        required property int styleValue
        required property color strokeColor

        width: parent ? parent.width - 16 : 36
        height: 14

        onStyleValueChanged: requestPaint()
        onStrokeColorChanged: requestPaint()

        onPaint: {
            var ctx = getContext("2d")
            ctx.reset()
            ctx.lineWidth = 2
            ctx.strokeStyle = strokeColor
            ctx.lineCap = "round"
            ctx.setLineDash(root.lineDashPattern(styleValue))
            ctx.beginPath()
            ctx.moveTo(2, height / 2)
            ctx.lineTo(width - 2, height / 2)
            ctx.stroke()
        }
    }

    Rectangle {
        id: buttonRect
        // Screen readers (#248): opens the style menu; reads the current style.
        activeFocusOnTab: enabled
        Accessible.role: Accessible.ButtonMenu
        Accessible.name: root.hasViewModel ? qsTr("Line style") + ", " + root.viewModel.lineStyleLabel : qsTr("Line style")
        Accessible.onPressAction: root.openMenu()
        anchors.verticalCenter: parent.verticalCenter
        width: root.buttonWidth
        height: root.buttonHeight
        radius: ComponentTokens.annotationControlRadius
        color: ComponentTokens.toolOptionFill(styleMouse, false, ComponentTokens.annotationField)
        border.width: 1
        border.color: ComponentTokens.annotationEdge

        LinePreview {
            anchors.left: parent.left
            anchors.leftMargin: 4
            anchors.verticalCenter: parent.verticalCenter
            styleValue: root.hasViewModel ? root.viewModel.lineStyle : 0
            strokeColor: ComponentTokens.annotationInk
        }

        ToolbarChevron {
            anchors.right: parent.right
            anchors.rightMargin: 5
            anchors.verticalCenter: parent.verticalCenter
            strokeColor: ComponentTokens.annotationInk
        }

        MouseArea {
            id: styleMouse
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: CursorTokens.toolbarControl

            onClicked: root.openMenu()
        }
    }
}
