pragma ComponentBehavior: Bound
import QtQuick
import SnapTrayQml

// The custom swatch and presets form one continuous row. The eyedropper
// follows the row, with the same visual gap to the adjacent marker toggle.
Item {
    id: root
    // The host shows a tooltip anchored on the item named itemName (#305).
    signal tooltipRequested(string itemName, string text)
    signal tooltipDismissed(string itemName)

    property var viewModel: null
    function swatchAt(index) { return swatches.itemAt(index) }
    readonly property bool hasViewModel: root.viewModel !== null && root.viewModel !== undefined
    readonly property color currentColorValue: root.hasViewModel
        ? root.viewModel.currentColor
        : "transparent"
    // {color, name} entries; the name travels with its color (#248).
    readonly property var paletteModel: root.hasViewModel ? root.viewModel.colorPaletteOptions : []

    readonly property int sectionPadding: 4
    readonly property int swatchSize: 20
    readonly property int swatchInset: (ComponentTokens.toolOptionTarget - swatchSize) / 2
    readonly property int indicatorSize: 10
    readonly property int pickIconSize: 14
    readonly property int pickButtonGap: ComponentTokens.toolOptionGap + (swatchSize - pickIconSize) / 2

    implicitWidth: sectionPadding + customSwatch.width + paletteRow.width
                   + pickButtonGap + colorPickButton.width + sectionPadding
    implicitHeight: ComponentTokens.toolOptionTarget
    width: implicitWidth
    height: implicitHeight

    component Swatch: Item {
        id: chip
        required property color color
        property bool selected: false
        signal activated()
        width: ComponentTokens.toolOptionTarget
        height: width
        readonly property real brightness: color.r * 0.299 + color.g * 0.587 + color.b * 0.114

        Rectangle {
            anchors.centerIn: parent
            width: root.swatchSize
            height: width
            radius: width / 2
            color: chip.color
            border.width: 1
            border.color: ComponentTokens.annotationEdge
        }

        Rectangle {
            anchors.fill: parent
            radius: width / 2
            color: "transparent"
            border.width: swatchMouse.pressed ? 3 : 2
            border.color: swatchMouse.pressed ? SemanticTokens.accentPressed
                        : chip.selected ? ComponentTokens.annotationAccent : ComponentTokens.annotationMuted
            visible: chip.selected || swatchMouse.containsMouse || swatchMouse.pressed
        }

        Item {
            anchors.centerIn: parent
            visible: chip.selected
            readonly property color ink: chip.brightness > 0.55 ? "black" : "white"
            Rectangle { x: -6; y: 1; width: 6; height: 2; rotation: 45; color: parent.ink }
            Rectangle { x: -3; y: -1; width: 10; height: 2; rotation: -45; color: parent.ink }
        }

        MouseArea {
            id: swatchMouse
            anchors.fill: parent
            cursorShape: CursorTokens.toolbarControl
            hoverEnabled: true
            onClicked: chip.activated()
        }
    }

    Swatch {
        id: customSwatch
        objectName: "customColorSwatch"
        x: root.sectionPadding
        color: root.currentColorValue
        activeFocusOnTab: enabled
        Accessible.role: Accessible.Button
        Accessible.name: qsTr("Custom color") + ", " + root.currentColorValue.toString().toUpperCase()
        Accessible.onPressAction: activated()
        onActivated: if (root.hasViewModel) root.viewModel.handleCustomColorClicked()

        Canvas {
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.margins: root.swatchInset + 1
            width: root.indicatorSize
            height: root.indicatorSize

            onPaint: {
                var ctx = getContext("2d")
                ctx.reset()

                var cx = width / 2
                var cy = height / 2
                var radius = Math.max(0, Math.min(width, height) / 2 - 1)
                var colors = [
                    "#FF0000",
                    "#FFF200",
                    "#00FF00",
                    "#00FFFF",
                    "#0000FF",
                    "#FF00FF"
                ]

                for (var i = 0; i < colors.length; i++) {
                    var start = (-90 + i * 60) * Math.PI / 180
                    var end = start + (60 * Math.PI / 180)
                    ctx.beginPath()
                    ctx.moveTo(cx, cy)
                    ctx.arc(cx, cy, radius, start, end, false)
                    ctx.closePath()
                    ctx.fillStyle = colors[i]
                    ctx.fill()
                }

                ctx.beginPath()
                ctx.arc(cx, cy, radius / 3, 0, Math.PI * 2, false)
                ctx.fillStyle = "#FFFFFF"
                ctx.fill()
            }
        }
    }

    Row {
        id: paletteRow
        anchors.left: customSwatch.right

        Repeater {
            id: swatches
            model: root.paletteModel

            Swatch {
                id: preset
                required property var modelData
                required property int index
                objectName: "colorSwatch_" + index
                color: modelData.color
                selected: color == root.currentColorValue
                activeFocusOnTab: true
                Keys.onSpacePressed: activated()
                Keys.onReturnPressed: activated()
                FocusFrame { showFocus: preset.activeFocus }
                Accessible.role: Accessible.RadioButton
                Accessible.name: modelData.name
                Accessible.checkable: true
                Accessible.checked: selected
                Accessible.onPressAction: activated()
                onActivated: if (root.hasViewModel) root.viewModel.handleColorClicked(index)
            }
        }
    }

    // Eyedropper (#271): the host samples a color from its own image. It ends
    // the color row and is drawn like any enabled toolbar icon (#305).
    Rectangle {
        id: colorPickButton
        objectName: "colorPickButton"
        readonly property string label: qsTr("Pick color from screen")
        readonly property string tooltipText: label + " (I)"
        anchors.left: paletteRow.right
        anchors.leftMargin: root.pickButtonGap
        activeFocusOnTab: enabled
        Accessible.role: Accessible.Button
        Accessible.name: colorPickButton.label
        Accessible.description: qsTr("Shortcut: I")
        Accessible.onPressAction: {
            if (root.hasViewModel)
                root.viewModel.handleColorPickClicked()
        }
        width: ComponentTokens.toolOptionTarget
        height: width
        radius: ComponentTokens.annotationControlRadius
        color: ComponentTokens.toolOptionFill(pickMouse, false, "transparent")

        SvgIcon {
            objectName: "colorPickIcon"
            anchors.centerIn: parent
            source: "qrc:/icons/icons/eyedropper.svg"
            iconSize: root.pickIconSize
            color: ComponentTokens.annotationInk
        }

        MouseArea {
            id: pickMouse
            anchors.fill: parent
            cursorShape: CursorTokens.toolbarControl
            hoverEnabled: true
            onEntered: root.tooltipRequested(colorPickButton.objectName, colorPickButton.tooltipText)
            onExited: root.tooltipDismissed(colorPickButton.objectName)
            // Picking starts on click; the tooltip must not sit over the session.
            onPressed: root.tooltipDismissed(colorPickButton.objectName)
            onClicked: {
                if (root.hasViewModel)
                    root.viewModel.handleColorPickClicked()
            }
        }
    }
}
