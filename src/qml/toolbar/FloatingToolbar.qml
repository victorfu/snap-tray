import QtQuick
import SnapTrayQml
import "ToolbarButtonState.js" as ButtonState

/**
 * FloatingToolbar: Glass-effect toolbar for PinWindow annotation mode.
 *
 * Driven by a toolbar view model injected as the root "viewModel" property.
 * Uses GlassSurface for background, ToolbarButton for each tool, and
 * emits drag/tooltip signals handled by QmlWindowedToolbar C++ bridge.
 *
 * Visual structure:
 *   GlassSurface {
 *     Row { Repeater { ToolbarButton } }
 *     MouseArea (drag)
 *   }
 */
Item {
    id: root
    required property var viewModel
    property bool studio: false
    signal editTool(int toolId)
    function activateTool(id) {
        if (studio) editTool(id)
        else if (hasViewModel) viewModel.handleButtonClicked(id)
    }
    readonly property bool hasViewModel: root.viewModel !== null && root.viewModel !== undefined
    property var displayButtons: root.hasViewModel ? root.viewModel.buttons : []
    property var overflowButtons: []
    property int constrainedWidth: -1
    property bool showDragHandle: true
    property int iconPalette: 0
    readonly property bool useCaptureOverlayIconPalette: root.iconPalette === 1
    property color iconNormalColor: root.useCaptureOverlayIconPalette
        ? SemanticTokens.captureOverlaySelectionBorder
        : ComponentTokens.annotationInk
    property color iconActionColor: root.useCaptureOverlayIconPalette
        ? SemanticTokens.captureOverlaySelectionBorder
        : ComponentTokens.annotationAccent
    property color iconCancelColor: root.useCaptureOverlayIconPalette
        ? SemanticTokens.captureOverlaySelectionBorder
        : ComponentTokens.annotationDanger
    property color iconActiveColor: root.useCaptureOverlayIconPalette
        ? SemanticTokens.captureOverlaySelectionBorder
        : ComponentTokens.toolbarIconActive

    Accessible.role: Accessible.ToolBar
    Accessible.name: qsTranslate("GeneralSettings", "Annotations")

    // ── Keyboard navigation ──
    // The capture toolbar window never takes focus, so its host routes keys
    // here. Track the button by id: a relayout can move it into or out of More.
    readonly property int noKeyboardButton: -1
    readonly property int moreKeyboardButton: -2
    readonly property string moreTooltipText: qsTr("More")
    property int keyboardButton: noKeyboardButton
    onKeyboardButtonChanged: if (keyboardButton === noKeyboardButton) buttonUnhovered()
    readonly property bool keyboardActive: keyboardStops().indexOf(keyboardButton) >= 0

    function keyboardStops() {
        if (!hasViewModel) return []
        var stops = displayButtons.filter(function(button) {
            return !(button.isOCR && !viewModel.ocrAvailable)
                && (button.id === keyboardButton || !ButtonState.isDisabled(button, viewModel))
        }).map(function(button) { return button.id })
        if (overflowButtons.length > 0) stops.push(moreKeyboardButton)
        return stops
    }
    // Returns false when the move leaves the toolbar.
    function moveKeyboardFocus(direction, wrap) {
        var stops = keyboardStops()
        var index = stops.indexOf(keyboardButton)
        var next = index < 0 ? (direction > 0 ? 0 : stops.length - 1) : index + direction
        if (wrap && stops.length > 0) next = (next + stops.length) % stops.length
        var inside = next >= 0 && next < stops.length
        keyboardButton = inside ? stops[next] : noKeyboardButton
        return inside
    }
    function activateKeyboardButton() {
        buttonUnhovered()
        if (keyboardButton === moreKeyboardButton) {
            moreButton.clicked(moreButton.buttonId)
            return
        }
        var button = displayButtons.find(function(candidate) { return candidate.id === keyboardButton })
        if (button && !ButtonState.isDisabled(button, viewModel))
            activateTool(keyboardButton)
    }

    // ── Signals to C++ bridge ──
    signal buttonHovered(int buttonId, real anchorX, real anchorY,
                         real anchorW, real anchorH)
    signal buttonUnhovered()
    signal dragStarted()
    signal dragFinished()
    signal dragMoved(real deltaX, real deltaY)
    signal overflowRequested(real anchorX, real anchorY, real anchorW, real anchorH)

    // ── Layout constants (match WindowedToolbar dimensions) ──
    readonly property bool capture: hasViewModel && viewModel.captureToolbar === true
    readonly property int barHeight: capture ? 36 : 32
    readonly property int buttonWidth: 28
    readonly property int buttonHeight: capture ? 28 : 24
    readonly property int buttonSpacing: 2
    readonly property int separatorWidth: 8
    readonly property int groupGap: 4
    readonly property int margin: 8
    readonly property int separatorLineHeight: 16
    readonly property int dragHandleWidth: 16
    readonly property int contentSpacing: 6

    width: constrainedWidth > 0 ? constrainedWidth : contentRow.width + margin * 2
    height: barHeight

    // ── Glass background ──
    GlassSurface {
        anchors.fill: parent
        glassRadius: ComponentTokens.annotationSurfaceRadius
        glassBg: ComponentTokens.annotationGlass
        glassBgTop: ComponentTokens.annotationGlassTop
        glassHighlight: ComponentTokens.annotationHighlight
        glassBorder: ComponentTokens.annotationEdge
    }

    Item {
        id: contentRow
        anchors {
            left: parent.left
            leftMargin: Math.min(root.margin, Math.max(0, (root.width - 1) / 4))
            verticalCenter: parent.verticalCenter
        }
        width: buttonRow.width + (root.showDragHandle ? root.dragHandleWidth + root.contentSpacing : 0)
        height: root.barHeight
        z: 1

        Item {
            id: dragHandle
            visible: root.showDragHandle
            objectName: "toolbarDragHandle"
            width: root.dragHandleWidth
            height: root.barHeight

            Column {
                anchors.centerIn: parent
                spacing: 3

                Repeater {
                    model: 4

                    Row {
                        spacing: 3

                        Repeater {
                            model: 2

                            Rectangle {
                                width: 2
                                height: 2
                                radius: 1
                                color: dragArea.pressed ? ComponentTokens.annotationAccent : ComponentTokens.annotationMuted
                            }
                        }
                    }
                }
            }

            MouseArea {
                id: dragArea
                anchors.fill: parent
                cursorShape: pressed ? CursorTokens.panelDragActive : CursorTokens.panelDragIdle

                property point pressStart

                onPressed: function(mouse) {
                    pressStart = Qt.point(mouse.x, mouse.y)
                    root.dragStarted()
                }

                onPositionChanged: function(mouse) {
                    if (pressed) {
                        var dx = mouse.x - pressStart.x
                        var dy = mouse.y - pressStart.y
                        root.dragMoved(dx, dy)
                    }
                }

                onReleased: root.dragFinished()
                onCanceled: root.dragFinished()
            }
        }

        // ── Button row ──
        Row {
            id: buttonRow
            x: root.showDragHandle ? root.dragHandleWidth + root.contentSpacing : 0
            spacing: root.buttonSpacing

            Repeater {
                model: root.displayButtons

                Loader {
                    id: delegateLoader

                    // Unpack model data
                    readonly property var buttonData: modelData
                    readonly property int buttonId: buttonData.id
                    readonly property bool isSeparatorBefore: buttonData.separatorBefore
                    readonly property bool isOCR: buttonData.isOCR
                    readonly property bool isGroupStart: buttonData.groupStart === true

                    // Skip OCR button if not available
                    active: root.hasViewModel && !(isOCR && !root.viewModel.ocrAvailable)
                    visible: active

                    sourceComponent: Item {
                        implicitWidth: separatorItem.width + toolbarButton.width
                        implicitHeight: root.barHeight
                        width: implicitWidth
                        height: implicitHeight

                        // Separator before (if configured)
                        Item {
                            id: separatorItem
                            width: delegateLoader.isSeparatorBefore
                                ? root.separatorWidth + (delegateLoader.isGroupStart ? root.groupGap : 0)
                                : 0
                            height: root.barHeight
                            visible: delegateLoader.isSeparatorBefore

                            // Vertical separator line
                            Rectangle {
                                anchors.centerIn: parent
                                width: 1
                                height: root.separatorLineHeight
                                color: ComponentTokens.annotationDivider
                            }
                        }

                        ToolbarButton {
                            id: toolbarButton
                            readonly property bool hasSuggestions: ButtonState.hasSuggestions(buttonId, root.viewModel)
                            x: separatorItem.width
                            anchors.verticalCenter: parent.verticalCenter
                            buttonId: delegateLoader.buttonId
                            iconSource: delegateLoader.buttonData.iconSource
                            tooltipText: delegateLoader.buttonData.tooltip
                            isAction: delegateLoader.buttonData.isAction || false
                            underlineSelection: root.capture && iconKey !== "beautify"
                            annotationStyle: true
                            iconKey: delegateLoader.buttonData.iconKey || ""
                            buttonRadius: ComponentTokens.annotationControlRadius
                            isCancel: delegateLoader.buttonData.isCancel || false
                            isActive: root.hasViewModel && ButtonState.isActive(delegateLoader.buttonData, root.viewModel)
                            accessibleCheckable: delegateLoader.buttonData.isDrawing || delegateLoader.buttonData.isCutout || false
                            keyboardFocused: root.keyboardButton === delegateLoader.buttonId
                            isDisabled: ButtonState.isDisabled(delegateLoader.buttonData, root.viewModel)
                            iconNormalColor: root.iconNormalColor
                            iconActionColor: root.iconActionColor
                            iconCancelColor: root.iconCancelColor
                            iconActiveColor: root.iconActiveColor
                            width: root.buttonWidth
                            height: root.buttonHeight

                            onClicked: function(id) {
                                if (root.hasViewModel)
                                    root.activateTool(id)
                            }

                            onHovered: function(id, globalX, globalY, w, h) {
                                root.buttonHovered(id, globalX, globalY, w, h)
                            }

                            onUnhovered: root.buttonUnhovered()

                            Accessible.description: hasSuggestions
                                ? qsTranslate("SnapTray::QmlFloatingToolbar", "Right-click for actions") + " (Shift+F10)" : ""
                            Keys.onPressed: event => {
                                if (hasSuggestions && event.key === Qt.Key_F10 && event.modifiers === Qt.ShiftModifier
                                        && !event.isAutoRepeat) {
                                    event.accepted = true
                                    root.viewModel.suggestionsRequested()
                                }
                            }
                            SvgIcon {
                                objectName: "suggestionDot_" + toolbarButton.buttonId
                                visible: toolbarButton.hasSuggestions
                                width: 10
                                height: 10
                                iconSize: 10
                                source: "qrc:/icons/icons/chevron-down.svg"
                                anchors.bottom: parent.bottom
                                anchors.rightMargin: -1
                                anchors.right: parent.right
                                color: toolbarButton.filled ? toolbarButton.iconActiveColor : toolbarButton.iconActionColor
                            }
                            TapHandler {
                                enabled: toolbarButton.hasSuggestions
                                acceptedButtons: Qt.RightButton
                                onTapped: {
                                    root.buttonUnhovered()
                                    root.viewModel.suggestionsRequested()
                                }
                            }
                        }

                        // A disabled button gets no hover (#248); keep its
                        // tooltip, for example why Undo is unavailable, from here.
                        MouseArea {
                            objectName: "toolbarDisabledHover_" + delegateLoader.buttonId
                            x: toolbarButton.x
                            y: toolbarButton.y
                            width: toolbarButton.width
                            height: toolbarButton.height
                            enabled: toolbarButton.isDisabled
                            hoverEnabled: true
                            acceptedButtons: Qt.NoButton
                            cursorShape: CursorTokens.toolbarControl
                            onContainsMouseChanged: {
                                if (containsMouse) {
                                    var mapped = toolbarButton.mapToItem(null, 0, 0)
                                    root.buttonHovered(toolbarButton.buttonId, mapped.x, mapped.y,
                                                       toolbarButton.width, toolbarButton.height)
                                } else {
                                    root.buttonUnhovered()
                                }
                            }
                        }
                    }
                }
            }
            ToolbarButton {
                id: moreButton
                annotationStyle: true
                buttonRadius: ComponentTokens.annotationControlRadius
                iconNormalColor: root.iconNormalColor
                iconActionColor: root.iconActionColor
                objectName: "toolbarMoreButton"
                visible: root.overflowButtons.length > 0
                width: root.showDragHandle ? root.buttonWidth
                    : Math.max(1, Math.min(root.buttonWidth, root.width - contentRow.x * 2))
                height: root.buttonHeight
                y: (root.barHeight - height) / 2
                textLabel: "\u22ef"
                buttonId: root.moreKeyboardButton
                tooltipText: root.moreTooltipText
                onHovered: (id, x, y, w, h) => root.buttonHovered(id, x, y, w, h)
                onUnhovered: root.buttonUnhovered()
                keyboardFocused: root.keyboardButton === root.moreKeyboardButton
                isActive: root.hasViewModel && root.overflowButtons.some(function(button) {
                    return ButtonState.isActive(button, root.viewModel)
                })
                onClicked: {
                    var anchor = mapToItem(root, 0, 0)
                    root.overflowRequested(anchor.x, anchor.y, width, height)
                }
            }
        }
    }
}
