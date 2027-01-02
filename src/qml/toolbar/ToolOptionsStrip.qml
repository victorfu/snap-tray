pragma ComponentBehavior: Bound
import QtQuick
import SnapTrayQml

/**
 * ToolOptionsStrip: Floating sub-toolbar showing tool-specific options.
 *
 * Wraps multiple option sections in a GlassSurface panel.
 * Sections are shown/hidden based on viewModel.show*Section properties.
 */
Item {
    id: root
    // The host constrains this to the available screen, not the selection.
    property real maximumWidth: Number.POSITIVE_INFINITY
    property var viewModel: typeof pinToolOptionsViewModel !== "undefined"
        ? pinToolOptionsViewModel
        : null
    readonly property bool hasViewModel: root.viewModel !== null && root.viewModel !== undefined
    readonly property int panelRightMargin: 6
    readonly property int targetLabelInset: 8
    readonly property int targetLabelPixelSize: 11
    Accessible.role: Accessible.ToolBar
    Accessible.name: root.hasViewModel ? root.viewModel.targetLabel : ""
    // The host widget owns keyboard focus. Use the same controls and actions
    // as assistive technology, without activating a floating native window.
    property Item keyboardOption: null
    readonly property bool keyboardActive: !!keyboardOption && keyboardOption.visible && keyboardOption.enabled

    function optionStops(parentItem, stops) {
        for (const child of parentItem.children) {
            if (!child.visible || !child.enabled) continue
            if (child.activeFocusOnTab) stops.push(child)
            else optionStops(child, stops)
        }
    }

    function navigateOption(key, backwards) {
        const stops = []
        optionStops(sectionRow, stops)
        if (!stops.length) return false
        const index = stops.indexOf(keyboardOption)
        if (key === Qt.Key_Tab || key === Qt.Key_Backtab) {
            const preset = colorPaletteSection.visible ? colorPaletteSection.swatchAt(0) : null
            keyboardOption = backwards ? stops[stops.length - 1] : (preset || stops[0])
        } else if (key === Qt.Key_Home || key === Qt.Key_End) {
            keyboardOption = key === Qt.Key_Home ? stops[0] : stops[stops.length - 1]
        } else if ((key === Qt.Key_Up || key === Qt.Key_Down)
                   && keyboardActive && keyboardOption.Accessible.role === Accessible.Slider) {
            if (key === Qt.Key_Up) keyboardOption.Accessible.increaseAction()
            else keyboardOption.Accessible.decreaseAction()
            keyboardOption.Accessible.announce(keyboardOption.Accessible.name)
        } else if ([Qt.Key_Left, Qt.Key_Right, Qt.Key_Up, Qt.Key_Down].includes(key)) {
            const previous = key === Qt.Key_Left || key === Qt.Key_Up
            keyboardOption = stops[(index + (previous ? -1 : 1) + stops.length) % stops.length]
        } else {
            return false
        }
        return true
    }

    function activateOption() {
        if (keyboardActive) keyboardOption.Accessible.pressAction()
    }

    onKeyboardOptionChanged: {
        if (!keyboardOption) return
        viewport.reveal(keyboardOption)
        keyboardOption.Accessible.announce(keyboardOption.Accessible.name)
    }
    Connections {
        target: root.keyboardOption
        function onVisibleChanged() { if (!root.keyboardActive) root.keyboardOption = null }
        function onEnabledChanged() { if (!root.keyboardActive) root.keyboardOption = null }
    }
    FocusFrame {
        parent: root.keyboardOption || root
        border.color: ComponentTokens.annotationFocus
        showFocus: root.keyboardActive
        visible: root.keyboardActive
        z: 2
    }

    // A control asks for a tooltip (the eyedropper #305, Snap to text #304).
    // QmlFloatingSubToolbar draws it outside this window, anchored to the
    // control it finds by controlName (its objectName).
    signal controlTooltipRequested(string controlName, string text)
    signal controlTooltipDismissed(string controlName)
    signal viewportScrolled()

    // Reserve both gutters throughout a scroll so the buttons never move the targets.
    // The native window has an integer width even when the translated label doesn't.
    readonly property int naturalWidth: Math.ceil(contentWidth + panelRightMargin)
    readonly property bool overflow: naturalWidth > width
    readonly property int scrollGutter: overflow && width >= 4 * ComponentTokens.toolOptionTarget
                                        ? ComponentTokens.toolOptionTarget : 0

    // The Snap to text toggle sits 2px after the eyedropper, the spacing of
    // adjacent icon buttons (Shape's), so the two read as one group (#304).
    readonly property int markerTextSnapGap: ComponentTokens.toolOptionGap

    // Content sizing: expand to fit the row of sections
    implicitWidth: Math.min(maximumWidth, naturalWidth)
    implicitHeight: Math.max(glassBg.height, contentHeight + 8)
    width: implicitWidth
    height: implicitHeight

    // Computed content width from visible sections
    property real contentWidth: {
        var w = 0
        var visibleCount = 0
        for (var i = 0; i < sectionRow.children.length; i++) {
            var child = sectionRow.children[i]
            if (!child.visible)
                continue

            var childWidth = Math.max(child.width, child.implicitWidth)
            if (childWidth <= 0)
                continue

            w += childWidth
            visibleCount += 1
        }
        if (visibleCount > 1)
            w += (visibleCount - 1) * sectionRow.spacing
        return w
    }

    property real contentHeight: {
        var h = 28
        for (var i = 0; i < sectionRow.children.length; i++) {
            var child = sectionRow.children[i]
            if (!child.visible)
                continue

            h = Math.max(h, Math.max(child.height, child.implicitHeight))
        }
        return h
    }

    GlassSurface {
        id: glassBg
        width: root.width
        height: 36  // 28px content + 8px padding
        glassRadius: ComponentTokens.annotationSurfaceRadius
        glassBg: ComponentTokens.annotationGlass
        glassBgTop: ComponentTokens.annotationGlassTop
        glassHighlight: ComponentTokens.annotationHighlight
        glassBorder: ComponentTokens.annotationEdge
    }
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.NoButton

        onWheel: function(wheel) {
            if (!root.hasViewModel) {
                wheel.accepted = false
                return
            }
            if (root.viewModel.mosaicActive) {
                wheel.accepted = true
                return
            }
            wheel.accepted = root.viewModel.handleWidthWheelDelta(wheel.angleDelta.y)
        }
    }

    Flickable {
        id: viewport
        objectName: "toolOptionsViewport"
        anchors.fill: parent
        anchors.leftMargin: root.scrollGutter
        anchors.rightMargin: root.scrollGutter
        onContentXChanged: root.viewportScrolled()
        contentWidth: root.naturalWidth
        contentHeight: height
        flickableDirection: Flickable.HorizontalFlick
        interactive: contentWidth > width
        clip: interactive
        boundsBehavior: Flickable.StopAtBounds
        onContentWidthChanged: settle()
        onWidthChanged: settle()
        function settle() {
            if (contentWidth <= width) {
                cancelFlick()
                contentX = 0
            } else {
                returnToBounds()
                // Row layout and the two gutters settle after the width changes.
                Qt.callLater(viewport.revealFocus)
            }
        }
        function scrollPage(direction) {
            cancelFlick()
            const step = Math.max(ComponentTokens.toolOptionTarget, width - ComponentTokens.toolOptionTarget)
            contentX = Math.max(0, Math.min(contentWidth - width, contentX + direction * step))
        }
        function reveal(item) {
            if (!interactive || !item) return
            cancelFlick()
            const x = item.mapToItem(sectionRow, 0, 0).x
            const margin = ComponentTokens.focusRingOffset
            contentX = Math.max(0, Math.min(contentWidth - width,
                Math.min(x - margin, Math.max(contentX, x + item.width + margin - width))))
        }
        function revealFocus() {
            if (!interactive) return
            const item = root.keyboardOption || root.Window.window?.activeFocusItem
            let ancestor = item
            while (ancestor && ancestor !== sectionRow) ancestor = ancestor.parent
            if (ancestor) reveal(item)
        }
        Connections {
            target: root.Window.window
            function onActiveFocusItemChanged() { viewport.revealFocus() }
        }
    }

    component ScrollButton: Rectangle {
        id: scrollButton
        required property bool backwards
        width: root.scrollGutter
        height: ComponentTokens.toolOptionTarget
        anchors.verticalCenter: parent.verticalCenter
        radius: ComponentTokens.annotationControlRadius
        visible: width > 0 && (backwards ? !viewport.atXBeginning : !viewport.atXEnd)
        color: ComponentTokens.toolOptionFill(scrollMouse, false, "transparent")
        Accessible.role: Accessible.Button
        Accessible.name: backwards ? qsTr("Scroll left") : qsTr("Scroll right")
        Accessible.onPressAction: scroll()
        function scroll() { viewport.scrollPage(backwards ? -1 : 1) }

        ToolbarChevron {
            anchors.centerIn: parent
            rotation: scrollButton.backwards ? 90 : -90
        }
        MouseArea {
            id: scrollMouse
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: CursorTokens.toolbarControl
            onClicked: scrollButton.scroll()
        }
    }

    ScrollButton {
        objectName: "toolOptionsPrevious"
        backwards: true
        anchors.left: parent.left
    }
    ScrollButton {
        objectName: "toolOptionsNext"
        backwards: false
        anchors.right: parent.right
    }

    Row {
        id: sectionRow
        parent: viewport.contentItem
        y: 4
        spacing: 8
        height: 28
        z: 1

        Loader {
            objectName: "quickBeautifyLoader"
            active: !!(root.hasViewModel && root.viewModel.quickBeautify)
            visible: active
            sourceComponent: QuickBeautifyStrip {
                look: root.hasViewModel ? root.viewModel.quickBeautify : null
            }
        }

        // Says what the strip edits: the selected annotation or the next new one (#224).
        Item {
            id: targetLabelItem
            objectName: "toolOptionsTargetLabel"
            visible: root.hasViewModel && root.viewModel.hasContent && !root.viewModel.quickBeautify
            // Keep the following hit targets on whole logical pixels even
            // when the font gives this label a fractional advance.
            width: Math.ceil(targetLabelText.implicitWidth) + root.targetLabelInset
            height: 28
            anchors.verticalCenter: parent.verticalCenter

            Text {
                id: targetLabelText
                x: root.targetLabelInset
                anchors.verticalCenter: parent.verticalCenter
                text: root.hasViewModel ? root.viewModel.targetLabel : ""
                // Accent (not the icon-on-accent token) so it reads on light and dark glass.
                color: root.hasViewModel && root.viewModel.editingSelection
                       ? ComponentTokens.annotationAccent
                       : ComponentTokens.annotationInk
                font.pixelSize: root.targetLabelPixelSize
                font.weight: root.hasViewModel && root.viewModel.editingSelection
                             ? Font.DemiBold : Font.Normal
                Accessible.role: Accessible.StaticText
                Accessible.name: text
            }
        }

        Row {
            visible: root.hasViewModel
                     && (root.viewModel.showWidthSection
                         || root.viewModel.showColorSection)
            spacing: {
                if (!root.hasViewModel)
                    return 0
                // Marker shows only colors, so this spacing falls between the
                // eyedropper and the toggle.
                if (markerTextSnapToggle.visible)
                    return root.markerTextSnapGap - colorPaletteSection.sectionPadding
                if (root.viewModel.showWidthSection && root.viewModel.showColorSection)
                    return -2
                return 0
            }
            anchors.verticalCenter: parent.verticalCenter

            WidthSection {
                visible: root.hasViewModel && root.viewModel.showWidthSection
                viewModel: root.viewModel
                anchors.verticalCenter: parent.verticalCenter
            }

            ColorPaletteSection {
                id: colorPaletteSection
                visible: root.hasViewModel && root.viewModel.showColorSection
                viewModel: root.viewModel
                anchors.verticalCenter: parent.verticalCenter
                onTooltipRequested: function(itemName, text) {
                    root.controlTooltipRequested(itemName, text)
                }
                onTooltipDismissed: function(itemName) {
                    root.controlTooltipDismissed(itemName)
                }
            }

            // Smart marker "Snap to text" (#281, #304): a fixed-size icon toggle
            // styled like Shape's Filled toggle, so its width never follows the locale.
            // It sits right after the eyedropper (see markerTextSnapGap).
            Rectangle {
                id: markerTextSnapToggle
                objectName: "markerTextSnapToggle"
                readonly property bool checked: root.hasViewModel && root.viewModel.markerTextSnapEnabled
                readonly property string tooltipText:
                    qsTr("Snap to text: marker strokes align to detected text lines")
                visible: root.hasViewModel && root.viewModel.markerTextSnapAvailable
                         && root.viewModel.markerActive && !root.viewModel.editingSelection
                width: ComponentTokens.toolOptionTarget
                height: width
                radius: ComponentTokens.annotationControlRadius
                anchors.verticalCenter: parent.verticalCenter
                color: ComponentTokens.toolOptionFill(markerTextSnapMouse, checked, "transparent")
                activeFocusOnTab: enabled
                Accessible.role: Accessible.CheckBox
                Accessible.name: qsTr("Snap to text")
                Accessible.description: tooltipText
                Accessible.checkable: true
                Accessible.checked: checked
                Accessible.onToggleAction: markerTextSnapToggle.toggle()
                Accessible.onPressAction: markerTextSnapToggle.toggle()

                function toggle() {
                    if (root.hasViewModel)
                        root.viewModel.markerTextSnapEnabled = !root.viewModel.markerTextSnapEnabled
                }

                SvgIcon {
                    anchors.centerIn: parent
                    source: "qrc:/icons/icons/marker-snap-text.svg"
                    iconSize: 14
                    color: markerTextSnapToggle.checked
                        ? ComponentTokens.toolbarIconActive
                        : ComponentTokens.annotationInk
                }

                MouseArea {
                    id: markerTextSnapMouse
                    anchors.fill: parent
                    cursorShape: CursorTokens.toolbarControl
                    hoverEnabled: true
                    onEntered: root.controlTooltipRequested(markerTextSnapToggle.objectName,
                                                            markerTextSnapToggle.tooltipText)
                    onExited: root.controlTooltipDismissed(markerTextSnapToggle.objectName)
                    onClicked: markerTextSnapToggle.toggle()
                }
            }
        }

        LineStyleSection {
            visible: root.hasViewModel && root.viewModel.showLineStyleSection
            viewModel: root.viewModel
            anchors.verticalCenter: parent.verticalCenter
        }

        Rectangle {
            visible: arrowStyleSection.visible
            width: 1
            height: 16
            anchors.verticalCenter: parent.verticalCenter
            color: ComponentTokens.annotationDivider
        }

        ArrowStyleSection {
            id: arrowStyleSection
            visible: root.hasViewModel && root.viewModel.showArrowStyleSection
            viewModel: root.viewModel
            anchors.verticalCenter: parent.verticalCenter
        }

        Rectangle {
            id: arrowBindingToggle
            objectName: "arrowBindingToggle"
            visible: root.hasViewModel && root.viewModel.showArrowStyleSection && root.viewModel.arrowBindingAvailable
            anchors.verticalCenter: parent.verticalCenter
            width: bindingLabel.implicitWidth + 16
            height: ComponentTokens.toolOptionTarget
            radius: ComponentTokens.annotationControlRadius
            activeFocusOnTab: visible
            readonly property bool checked: root.hasViewModel && root.viewModel.arrowBindingEnabled
            readonly property string tooltipText: qsTr("Link arrow endpoints to shapes or text. Drag onto empty space to unlink.")
            color: ComponentTokens.toolOptionFill(bindingMouse, checked, "transparent")
            border.width: activeFocus ? 1 : 0
            border.color: ComponentTokens.toolbarIconActive
            Accessible.role: Accessible.CheckBox
            Accessible.name: qsTr("Link objects")
            Accessible.description: tooltipText
            Accessible.checkable: true
            Accessible.checked: checked
            Accessible.onToggleAction: toggle()
            Accessible.onPressAction: toggle()
            Keys.onSpacePressed: toggle()
            Keys.onReturnPressed: toggle()
            function toggle() {
                if (root.hasViewModel) root.viewModel.arrowBindingEnabled = !checked
            }
            Text {
                id: bindingLabel
                anchors.centerIn: parent
                text: qsTr("Link objects")
                font.pixelSize: 11
                color: arrowBindingToggle.checked ? ComponentTokens.toolbarIconActive : ComponentTokens.annotationInk
            }
            MouseArea {
                id: bindingMouse
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: CursorTokens.toolbarControl
                onClicked: arrowBindingToggle.toggle()
                onEntered: root.controlTooltipRequested(arrowBindingToggle.objectName, arrowBindingToggle.tooltipText)
                onExited: root.controlTooltipDismissed(arrowBindingToggle.objectName)
            }
        }

        TextFormattingSection {
            visible: root.hasViewModel && root.viewModel.showTextSection
            viewModel: root.viewModel
            anchors.verticalCenter: parent.verticalCenter
        }

        ShapeSection {
            visible: root.hasViewModel && root.viewModel.showShapeSection
            viewModel: root.viewModel
            anchors.verticalCenter: parent.verticalCenter
        }

        SizeSection {
            visible: root.hasViewModel && root.viewModel.showSizeSection
            viewModel: root.viewModel
            anchors.verticalCenter: parent.verticalCenter
        }

        // Crop draft controls (#358).
        CropSection {
            objectName: "toolOptionsCropSection"
            visible: root.hasViewModel && root.viewModel.showCropSection
            viewModel: root.viewModel
            anchors.verticalCenter: parent.verticalCenter
        }

        // Cut-out strip controls (#371).
        CutOutSection {
            objectName: "toolOptionsCutOutSection"
            visible: root.hasViewModel && root.viewModel.showCutOutSection
            viewModel: root.viewModel
            anchors.verticalCenter: parent.verticalCenter
        }

        // Measure mode (#348).
        MeasureSection {
            objectName: "toolOptionsMeasureSection"
            visible: root.hasViewModel && root.viewModel.showMeasureSection
            viewModel: root.viewModel
            anchors.verticalCenter: parent.verticalCenter
            onTooltipRequested: (name, text) => root.controlTooltipRequested(name, text)
            onTooltipDismissed: name => root.controlTooltipDismissed(name)
        }

        // Drawing order of the selected annotation (#268).
        ArrangeSection {
            objectName: "toolOptionsArrangeSection"
            // Drawing order moves one annotation; a group has none (#370).
            visible: root.hasViewModel && root.viewModel.editingSelection
                     && !root.viewModel.multiSelection
            viewModel: root.viewModel
            anchors.verticalCenter: parent.verticalCenter
        }

    }
}
