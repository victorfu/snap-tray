pragma ComponentBehavior: Bound
import QtQuick
import SnapTrayQml

Item {
    id: root

    required property RegionControlViewModel viewModel
    Connections {
        target: root.viewModel
        function onKeyboardFocusChanged() {
            if (radiusToggle.keyboardFocus) radiusToggle.Accessible.announce(radiusToggle.Accessible.name)
            if (ratioButton.keyboardFocus) ratioButton.Accessible.announce(ratioButton.Accessible.name)
        }
        function onCurrentRadiusChanged() {
            if (radiusToggle.keyboardFocus) radiusToggle.Accessible.announce(String(root.viewModel.currentRadius))
        }
    }
    readonly property int mainY: viewModel.popupBelow ? 0 : popupHeight + gapHeight
    readonly property int popupY: viewModel.popupBelow ? mainHeight + gapHeight : 0
    readonly property int gapY: viewModel.popupBelow ? mainHeight : popupHeight
    property var windowMaskRects: sliderPopup.visible
        ? [
            Qt.rect(0, root.popupY, root.popupWidth, root.popupHeight),
            Qt.rect(0, root.gapY, radiusToggle.width, root.gapHeight),
            root.attachmentAnchorRect
        ]
        : [root.attachmentAnchorRect]

    readonly property int popupHeight: 28
    readonly property int gapHeight: 4
    readonly property int mainHeight: 28
    readonly property int popupWidth: 200
    readonly property rect attachmentAnchorRect: Qt.rect(
        0,
        root.mainY,
        mainRow.width,
        root.mainHeight)

    implicitWidth: Math.max(mainRow.implicitWidth, popupWidth)
    implicitHeight: popupHeight + gapHeight + mainHeight

    // Theme-adaptive colors (follows toolbar style)
    readonly property color iconColor: ComponentTokens.toolbarIcon
    readonly property color textColor: SemanticTokens.textPrimary
    readonly property color hoverBg: ComponentTokens.toolbarControlBackgroundHover
    readonly property color activeIconColor: SemanticTokens.textOnAccent

    // --- Main panel ---
    GlassSurface {
        id: mainPanel
        x: 0; y: root.mainY
        width: mainRow.implicitWidth; height: root.mainHeight
        glassRadius: PrimitiveTokens.radiusSmall
    }

    Row {
        id: mainRow
        y: root.mainY
        height: root.mainHeight

        // Radius toggle button
        Item {
            id: radiusToggle
            objectName: "regionRadiusToggle"
            readonly property bool keyboardFocus: root.viewModel.radiusFocused
            FocusFrame { showFocus: radiusToggle.keyboardFocus; anchors.margins: 0; z: 1 }
            width: 36; height: root.mainHeight
            Accessible.role: Accessible.CheckBox
            Accessible.name: qsTr("Rounded corners")
            Accessible.checkable: true
            readonly property bool checked: root.viewModel.radiusEnabled
            Accessible.checked: checked
            Accessible.onToggleAction: root.viewModel.toggleRadius()
            Accessible.onPressAction: root.viewModel.toggleRadius()

            Rectangle {
                anchors.fill: parent
                anchors.margins: 2
                radius: PrimitiveTokens.radiusSmall
                color: ComponentTokens.toolOptionState(radiusHover.hovered, radiusTap.pressed,
                                                       radiusToggle.checked, "transparent")
                Behavior on color { ColorAnimation { duration: SemanticTokens.durationInteractionHover } }
            }

            SvgIcon {
                anchors.centerIn: parent
                source: "qrc:/icons/icons/radius.svg"
                color: root.viewModel.radiusEnabled ? root.activeIconColor : root.iconColor
                opacity: root.viewModel.radiusEnabled ? 1.0 : 0.4
                Behavior on opacity { NumberAnimation { duration: SemanticTokens.durationFast } }
                Behavior on color { ColorAnimation { duration: SemanticTokens.durationInteractionHover } }
            }

            HoverHandler { id: radiusHover }
            TapHandler { id: radiusTap; onTapped: root.viewModel.toggleRadius() }
        }

        // Ratio button
        Item {
            id: ratioButton
            width: root.viewModel.ratioLocked ? 95 : 36
            height: root.mainHeight
            objectName: "regionRatioButton"
            readonly property bool keyboardFocus: root.viewModel.ratioFocused
            FocusFrame { showFocus: ratioButton.keyboardFocus; anchors.margins: 0; z: 1 }
            Accessible.role: Accessible.CheckBox
            Accessible.name: qsTr("Lock aspect ratio")
            Accessible.description: root.viewModel.ratioLocked ? root.viewModel.ratioText : ""
            Accessible.checkable: true
            readonly property bool checked: root.viewModel.ratioLocked
            Accessible.checked: checked
            Accessible.onToggleAction: root.viewModel.toggleLock()
            Accessible.onPressAction: root.viewModel.toggleLock()
            Behavior on width { enabled: !SemanticTokens.reducedMotion; NumberAnimation { duration: SemanticTokens.durationFast; easing.type: Easing.OutCubic } }

            Rectangle {
                anchors.fill: parent
                anchors.margins: 2
                radius: PrimitiveTokens.radiusSmall
                color: ComponentTokens.toolOptionState(ratioHover.hovered, ratioTap.pressed,
                                                       ratioButton.checked, "transparent")
                Behavior on color { ColorAnimation { duration: SemanticTokens.durationInteractionHover } }
            }

            Row {
                anchors.centerIn: parent
                spacing: 4

                SvgIcon {
                    source: root.viewModel.ratioLocked
                        ? "qrc:/icons/icons/ratio-lock.svg"
                        : "qrc:/icons/icons/ratio-free.svg"
                    color: root.viewModel.ratioLocked ? root.activeIconColor : root.iconColor
                    anchors.verticalCenter: parent.verticalCenter
                    Behavior on color { ColorAnimation { duration: SemanticTokens.durationInteractionHover } }
                }

                Text {
                    visible: root.viewModel.ratioLocked
                    text: root.viewModel.ratioText
                    color: root.activeIconColor
                    font.pixelSize: PrimitiveTokens.fontSizeSmallBody
                    font.family: SemanticTokens.fontFamily
                    anchors.verticalCenter: parent.verticalCenter
                }
            }

            HoverHandler { id: ratioHover }
            TapHandler { id: ratioTap; onTapped: root.viewModel.toggleLock() }
        }
    }

    component RadiusStep: Rectangle {
        required property string symbol
        signal step()
        width: ComponentTokens.toolOptionTarget
        height: width
        anchors.verticalCenter: parent.verticalCenter
        radius: PrimitiveTokens.radiusSmall
        color: tap.pressed ? ComponentTokens.toolbarControlBackgroundPressed
             : hover.hovered ? root.hoverBg : "transparent"
        Accessible.role: Accessible.Button
        Accessible.name: qsTr("Rounded corners") + " " + symbol
        Accessible.onPressAction: step()
        Text { anchors.centerIn: parent; text: parent.symbol; color: root.textColor; font.pixelSize: 14 }
        HoverHandler { id: hover }
        TapHandler { id: tap; onTapped: parent.step() }
    }

    // --- Slider popup (overlapping gap + toggle for hover bridge) ---
    Item {
        id: sliderPopupArea
        x: 0
        y: 0
        width: root.popupWidth
        height: root.popupHeight + root.gapHeight + radiusToggle.height

        property bool anyHovered: radiusHover.hovered || areaHover.hovered || sliderDrag.active
        HoverHandler { id: areaHover }

        Item {
            id: sliderPopup
            visible: root.viewModel.radiusEnabled && (sliderPopupArea.anyHovered || radiusToggle.keyboardFocus)
            opacity: visible ? 1.0 : 0.0
            Behavior on opacity { NumberAnimation { duration: SemanticTokens.durationFast; easing.type: Easing.OutCubic } }

            width: root.popupWidth; height: root.popupHeight
            y: root.popupY

            GlassSurface {
                anchors.fill: parent
                glassRadius: PrimitiveTokens.radiusSmall
            }

            Row {
                anchors.fill: parent
                anchors.leftMargin: 8
                anchors.rightMargin: 8
                spacing: 4

                RadiusStep {
                    id: minusButton
                    objectName: "regionRadiusMinus"
                    symbol: "−"
                    onStep: root.viewModel.decrementRadius()
                }

                // Slider track
                Item {
                    id: sliderTrack
                    objectName: "regionRadiusSlider"
                    readonly property real minimumValue: 0
                    readonly property real maximumValue: root.viewModel.maxRadius
                    Accessible.role: Accessible.Slider
                    Accessible.name: qsTr("Rounded corners") + ", " + root.viewModel.currentRadius
                    Accessible.onIncreaseAction: root.viewModel.incrementRadius()
                    Accessible.onDecreaseAction: root.viewModel.decrementRadius()
                    width: parent.width - minusButton.width - plusButton.width - radiusValue.width - 3 * parent.spacing
                    height: parent.height

                    Rectangle {
                        id: trackBg
                        anchors.verticalCenter: parent.verticalCenter
                        width: parent.width
                        height: 6
                        radius: 3
                        color: ComponentTokens.sliderTrack
                    }

                    Rectangle {
                        anchors.verticalCenter: parent.verticalCenter
                        width: trackBg.width * (root.viewModel.currentRadius / root.viewModel.maxRadius)
                        height: 6
                        radius: 3
                        color: ComponentTokens.sliderFill
                    }

                    Rectangle {
                        id: sliderKnob
                        anchors.verticalCenter: parent.verticalCenter
                        x: trackBg.width * (root.viewModel.currentRadius / root.viewModel.maxRadius) - width / 2
                        width: 10; height: 10
                        radius: 5
                        color: ComponentTokens.sliderKnob
                        border.width: 2
                        border.color: ComponentTokens.sliderFill
                    }

                    DragHandler {
                        id: sliderDrag
                        target: null
                        yAxis.enabled: false
                        xAxis.enabled: true
                        onActiveChanged: {
                            if (active) updateFromMouse()
                        }
                        onCentroidChanged: {
                            if (active) updateFromMouse()
                        }
                        function updateFromMouse() {
                            let ratio = Math.max(0, Math.min(1, centroid.position.x / trackBg.width))
                            let newRadius = Math.round(ratio * root.viewModel.maxRadius)
                            if (newRadius !== root.viewModel.currentRadius) {
                                root.viewModel.currentRadius = newRadius
                            }
                        }
                    }

                    TapHandler {
                        onTapped: function(eventPoint) {
                            let localX = eventPoint.position.x
                            let ratio = Math.max(0, Math.min(1, localX / trackBg.width))
                            let newRadius = Math.round(ratio * root.viewModel.maxRadius)
                            root.viewModel.currentRadius = newRadius
                        }
                    }
                }

                RadiusStep {
                    id: plusButton
                    objectName: "regionRadiusPlus"
                    symbol: "+"
                    onStep: root.viewModel.incrementRadius()
                }

                // Value display
                Text {
                    id: radiusValue
                    width: 28; height: parent.height
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    text: root.viewModel.currentRadius
                    color: root.textColor
                    font.pixelSize: PrimitiveTokens.fontSizeSmall
                    font.family: SemanticTokens.fontFamily
                }
            }
        }
    }
}
