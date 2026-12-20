import QtQuick
import SnapTrayQml

/**
 * ColorPaletteSection: Custom color swatch + preset color palette + eyedropper.
 *
 * Layout: [Custom swatch] [3px] [6 preset swatches with 3px spacing] [6px] [Eyedropper]
 *
 * The swatches run unbroken and the eyedropper ends the row (#305): between
 * them, its line icon cut the solid row in two. Spacing alone sets it apart,
 * since the strip has no separators between its sections either.
 */
Item {
    id: root
    // The host shows a tooltip anchored on the item named itemName (#305).
    signal tooltipRequested(string itemName, string text)
    signal tooltipDismissed(string itemName)

    property var viewModel: null
    property int hostFocusIndex: -1
    function swatchAt(index) { return swatches.itemAt(index) }
    readonly property bool hasViewModel: root.viewModel !== null && root.viewModel !== undefined
    readonly property color currentColorValue: root.hasViewModel
        ? root.viewModel.currentColor
        : "transparent"
    // {color, name} entries; the name travels with its color (#248).
    readonly property var paletteModel: root.hasViewModel ? root.viewModel.colorPaletteOptions : []

    readonly property int sectionPadding: 4
    readonly property int swatchSize: 20
    readonly property int swatchSpacing: 3
    readonly property int indicatorSize: 10
    readonly property int pickIconSize: 14
    readonly property int pickButtonGap: 2 * swatchSpacing

    implicitWidth: sectionPadding + customSwatch.width + swatchSpacing + paletteRow.width
                   + pickButtonGap + colorPickButton.width + sectionPadding
    implicitHeight: swatchSize
    width: implicitWidth
    height: implicitHeight

    // Custom color swatch (shows current color)
    Rectangle {
        id: customSwatch
        objectName: "customColorSwatch"
        x: root.sectionPadding
        // Screen readers (#248): opens the color picker; reads the current color.
        Accessible.role: Accessible.Button
        Accessible.name: qsTr("Custom color") + ", " + root.currentColorValue.toString().toUpperCase()
        Accessible.onPressAction: {
            if (root.hasViewModel)
                root.viewModel.handleCustomColorClicked()
        }
        width: root.swatchSize
        height: root.swatchSize
        radius: 3
        color: root.currentColorValue
        border.width: 1
        border.color: {
            var lum = root.currentColorValue.r * 0.299 +
                      root.currentColorValue.g * 0.587 +
                      root.currentColorValue.b * 0.114
            return lum > 0.7
                ? Qt.rgba(96 / 255, 96 / 255, 96 / 255, 1.0)
                : Qt.rgba(192 / 255, 192 / 255, 192 / 255, 1.0)
        }

        Canvas {
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.margins: 1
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

        MouseArea {
            anchors.fill: parent
            cursorShape: CursorTokens.toolbarControl
            hoverEnabled: true
            onClicked: {
                if (root.hasViewModel)
                    root.viewModel.handleCustomColorClicked()
            }
        }
    }

    // Preset color swatches
    Row {
        id: paletteRow
        anchors.left: customSwatch.right
        anchors.leftMargin: root.swatchSpacing
        spacing: root.swatchSpacing

        Repeater {
            id: swatches
            model: root.paletteModel

            Rectangle {
                required property var modelData
                required property int index
                readonly property color swatchColor: modelData.color
                objectName: "colorSwatch_" + index
                activeFocusOnTab: true
                Keys.onSpacePressed: root.viewModel.handleColorClicked(index)
                Keys.onReturnPressed: root.viewModel.handleColorClicked(index)
                FocusFrame { showFocus: parent.activeFocus || root.hostFocusIndex === parent.index }
                Accessible.role: Accessible.RadioButton
                Accessible.name: modelData.name
                Accessible.checkable: true
                Accessible.checked: swatchColor == root.currentColorValue
                Accessible.onPressAction: {
                    if (root.hasViewModel)
                        root.viewModel.handleColorClicked(index)
                }
                width: root.swatchSize
                height: root.swatchSize
                radius: 3
                color: swatchColor
                border.width: 1
                border.color: {
                    var lum = swatchColor.r * 0.299 +
                              swatchColor.g * 0.587 +
                              swatchColor.b * 0.114
                    return lum > 0.7
                        ? Qt.rgba(96 / 255, 96 / 255, 96 / 255, 1.0)
                        : Qt.rgba(192 / 255, 192 / 255, 192 / 255, 1.0)
                }

                Rectangle {
                    x: -2
                    y: -2
                    width: parent.width + 4
                    height: parent.height + 4
                    radius: 4
                    color: "transparent"
                    border.width: 2
                    border.color: DesignSystem.accentDefault
                    visible: swatchColor == root.currentColorValue
                }

                Item {
                    anchors.centerIn: parent
                    visible: swatchColor == root.currentColorValue
                    readonly property color ink: swatchColor.r * 0.299 + swatchColor.g * 0.587
                        + swatchColor.b * 0.114 > 0.55 ? "black" : "white"
                    Rectangle { x: -6; y: 1; width: 6; height: 2; rotation: 45; color: parent.ink }
                    Rectangle { x: -3; y: -1; width: 10; height: 2; rotation: -45; color: parent.ink }
                }

                // Hover effect
                Rectangle {
                    anchors.fill: parent
                    radius: 3
                    color: "transparent"
                    border.width: 2
                    border.color: DesignSystem.accentDefault
                    visible: swatchMouse.containsMouse && swatchColor != root.currentColorValue
                }

                MouseArea {
                    id: swatchMouse
                    anchors.fill: parent
                    cursorShape: CursorTokens.toolbarControl
                    hoverEnabled: true
                    onClicked: {
                        if (root.hasViewModel)
                            root.viewModel.handleColorClicked(index)
                    }
                }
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
        Accessible.role: Accessible.Button
        Accessible.name: colorPickButton.label
        Accessible.description: qsTr("Shortcut: I")
        Accessible.onPressAction: {
            if (root.hasViewModel)
                root.viewModel.handleColorPickClicked()
        }
        width: root.swatchSize
        height: root.swatchSize
        radius: 3
        color: pickMouse.containsMouse
            ? (SemanticTokens.isDarkMode
                ? Qt.rgba(80 / 255, 80 / 255, 80 / 255, 1.0)
                : Qt.rgba(232 / 255, 232 / 255, 232 / 255, 1.0))
            : "transparent"

        SvgIcon {
            objectName: "colorPickIcon"
            anchors.centerIn: parent
            source: "qrc:/icons/icons/eyedropper.svg"
            iconSize: root.pickIconSize
            color: ComponentTokens.toolbarIcon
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
