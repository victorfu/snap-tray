import QtQuick
import QtQuick.Layouts
import SnapTrayQml

/**
 * RecordingControlBar: Floating control bar shown during screen recording.
 *
 * Features:
 *   - Glass-effect background (gradient + border + highlight)
 *   - Animated recording indicator (conical gradient / paused / preparing)
 *   - Duration label ("Paused" while paused; the time stays frozen)
 *   - Pause/Resume and Stop buttons with hover state and accessible names
 *   - Draggable window repositioning
 *
 * Properties set from C++ (QmlRecordingControlBar):
 *   duration, regionSize, fpsText, isPaused, isPreparing,
 *   preparingStatus, audioEnabled
 *
 * Theme colors set from C++ via context properties:
 *   themeGlassBg, themeGlassBgTop, themeHighlight, themeBorder,
 *   themeText, themeSeparator, themeHoverBg,
 *   themeIconNormal, themeIconActive, themeIconRecord, themeIconCancel,
 *   themeCornerRadius
 */
Item {
    id: root

    // ── Properties from C++ backend ──
    property string duration: "00:00:00"
    property bool reducedMotion: SemanticTokens.reducedMotion
    property string regionSize: "--"
    property string fpsText: qsTr("-- fps")
    property bool isPaused: false
    property bool isPreparing: false
    property string preparingStatus: ""
    readonly property int preparingLabelId: 2 // QmlRecordingControlBar::kPreparingLabel
    property bool audioEnabled: false
    // Accessible names; the same strings label the tray actions and tooltips.
    property string pauseButtonName: qsTr("Pause Recording")
    property string resumeButtonName: qsTr("Resume Recording")
    property string stopButtonName: qsTr("Stop Recording")

    // ── Theme colors from ComponentTokens (Overlay — always dark) ──
    readonly property color themeGlassBg: ComponentTokens.recordingControlBarBg
    readonly property color themeGlassBgTop: ComponentTokens.recordingControlBarBgTop
    readonly property color themeHighlight: ComponentTokens.recordingControlBarHighlight
    readonly property color themeBorder: ComponentTokens.recordingControlBarBorder
    readonly property color themeText: ComponentTokens.recordingControlBarText
    readonly property color themeSeparator: ComponentTokens.recordingControlBarSeparator
    readonly property color themeHoverBg: ComponentTokens.recordingControlBarHoverBg
    readonly property color themeIconNormal: ComponentTokens.recordingControlBarIconNormal
    readonly property color themeIconActive: ComponentTokens.recordingControlBarIconActive
    readonly property color themeIconRecord: ComponentTokens.recordingControlBarIconRecord
    readonly property color themeIconCancel: ComponentTokens.recordingControlBarIconCancel
    readonly property int themeCornerRadius: ComponentTokens.recordingControlBarRadius

    // ── Signals to C++ backend ──
    signal stopRequested()
    signal cancelRequested()
    signal pauseRequested()
    signal resumeRequested()
    signal buttonHovered(int buttonId, real anchorX, real anchorY,
                         real anchorW, real anchorH)
    signal buttonUnhovered()
    signal dragStarted()
    signal dragFinished()
    signal dragMoved(real deltaX, real deltaY)
    signal contentWidthChanged()

    // Qt enters the next button before it leaves the previous one, so only the
    // button that owns the tooltip may close it.
    property int hoveredButtonId: -1
    function enterButton(buttonId, x, y, w, h) {
        hoveredButtonId = buttonId
        buttonHovered(buttonId, x, y, w, h)
    }
    function leaveButton(buttonId) {
        if (hoveredButtonId !== buttonId) return
        hoveredButtonId = -1
        buttonUnhovered()
    }

    // ── Layout constants from ComponentTokens ──
    readonly property int barHeight: ComponentTokens.recordingControlBarHeight
    readonly property int buttonSize: ComponentTokens.recordingControlBarButtonSize
    readonly property int buttonSpacing: ComponentTokens.recordingControlBarButtonSpacing
    readonly property int contentMarginH: ComponentTokens.recordingControlBarMarginH
    readonly property int contentMarginV: ComponentTokens.recordingControlBarMarginV
    readonly property int itemSpacing: ComponentTokens.recordingControlBarItemSpacing

    // ── Monospace font ──
    readonly property string monoFont: Qt.platform.os === "osx"
        ? "SF Mono,Menlo,Monaco,monospace" : "Consolas,Courier New,monospace"

    width: contentRow.implicitWidth + contentMarginH * 2
           + buttonArea.width + itemSpacing
    height: barHeight

    onWidthChanged: contentWidthChanged()

    // ========================================================================
    // Glass background layer 1: Gradient background
    // ========================================================================
    Rectangle {
        id: glassBg
        anchors.fill: parent
        radius: root.themeCornerRadius

        gradient: Gradient {
            GradientStop { position: 0.0; color: root.themeGlassBgTop }
            GradientStop { position: 1.0; color: root.themeGlassBg }
        }
    }

    // ========================================================================
    // Glass background layer 2: Top highlight
    // ========================================================================
    Item {
        anchors.fill: parent
        clip: true

        Rectangle {
            width: parent.width
            height: parent.height / 2
            radius: root.themeCornerRadius

            gradient: Gradient {
                GradientStop { position: 0.0; color: root.themeHighlight }
                GradientStop { position: 1.0; color: "transparent" }
            }
        }
    }

    // ========================================================================
    // Glass background layer 3: Hairline border
    // ========================================================================
    Rectangle {
        anchors.fill: parent
        radius: root.themeCornerRadius
        color: "transparent"
        border.width: 1
        border.color: root.themeBorder
    }

    // ========================================================================
    // Drag area (background, below buttons)
    // ========================================================================
    MouseArea {
        id: dragArea
        anchors.fill: parent
        z: 0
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
    }

    // ========================================================================
    // Content row (left side: indicator + labels)
    // ========================================================================
    RowLayout {
        id: contentRow
        anchors {
            left: parent.left
            leftMargin: root.contentMarginH
            verticalCenter: parent.verticalCenter
        }
        spacing: root.itemSpacing
        z: 1

        // ── Recording indicator (animated circle) ──
        Item {
            id: indicator
            objectName: "recordingIndicator"
            Layout.preferredWidth: ComponentTokens.recordingControlBarIndicatorSize
            Layout.preferredHeight: ComponentTokens.recordingControlBarIndicatorSize

            property real gradientAngle: 0.0
            // One turn every eight seconds while recording.
            readonly property real recordingStep: 0.125

            // Smooth only while preparing. The bar sits on the recorded screen:
            // an animation there makes the compositor present every refresh,
            // so a still screen never looks still to the capture and every
            // frame is encoded (#417). While recording, the gradient advances
            // with the duration, once a second.
            NumberAnimation on gradientAngle {
                from: 0
                to: 1
                duration: ComponentTokens.recordingIndicatorDuration
                loops: Animation.Infinite
                running: root.isPreparing && !root.reducedMotion
            }

            Connections {
                target: root
                function onDurationChanged() {
                    if (root.isPreparing || root.isPaused || root.reducedMotion) return
                    indicator.gradientAngle =
                        (indicator.gradientAngle + indicator.recordingStep) % 1
                }
            }

            Rectangle {
                anchors.fill: parent
                radius: width / 2
                visible: root.isPreparing || root.isPaused
                color: root.isPreparing ? Qt.rgba(180/255, 180/255, 180/255, 1)
                                        : ComponentTokens.recordingBoundaryPaused
                opacity: root.isPreparing && !root.reducedMotion ? (128 + 64 * Math.sin(indicator.gradientAngle * 2 * Math.PI)) / 255 : 1
            }

            Canvas {
                anchors.fill: parent
                visible: !root.isPreparing && !root.isPaused
                rotation: indicator.gradientAngle * 360
                renderStrategy: Canvas.Immediate

                readonly property color gradColor0: ComponentTokens.recordingBoundaryGradientStart
                readonly property color gradColor1: ComponentTokens.recordingBoundaryGradientMid1
                readonly property color gradColor2: ComponentTokens.recordingBoundaryGradientMid2
                onGradColor0Changed: requestPaint()
                onGradColor1Changed: requestPaint()
                onGradColor2Changed: requestPaint()

                onPaint: {
                    var ctx = getContext("2d")
                    ctx.reset()
                    ctx.clearRect(0, 0, width, height)
                    var cx = width / 2
                    var cy = height / 2
                    var rad = Math.min(cx, cy)
                    var c0r = gradColor0.r, c0g = gradColor0.g, c0b = gradColor0.b
                    var c1r = gradColor1.r, c1g = gradColor1.g, c1b = gradColor1.b
                    var c2r = gradColor2.r, c2g = gradColor2.g, c2b = gradColor2.b
                    var segments = 48
                    for (var i = 0; i < segments; i++) {
                        var t = i / segments
                        var r, g, b
                        if (t < 0.33) {
                            var p = t / 0.33
                            r = c0r + (c1r - c0r) * p
                            g = c0g + (c1g - c0g) * p
                            b = c0b + (c1b - c0b) * p
                        } else if (t < 0.66) {
                            var p2 = (t - 0.33) / 0.33
                            r = c1r + (c2r - c1r) * p2
                            g = c1g + (c2g - c1g) * p2
                            b = c1b + (c2b - c1b) * p2
                        } else {
                            var p3 = (t - 0.66) / 0.34
                            r = c2r + (c0r - c2r) * p3
                            g = c2g + (c0g - c2g) * p3
                            b = c2b + (c0b - c2b) * p3
                        }

                        var startAngle = (i / segments) * 2 * Math.PI
                        var endAngle = ((i + 1) / segments) * 2 * Math.PI

                        ctx.fillStyle = Qt.rgba(r, g, b, 1.0)
                        ctx.beginPath()
                        ctx.moveTo(cx, cy)
                        ctx.arc(cx, cy, rad, startAngle, endAngle)
                        ctx.closePath()
                        ctx.fill()
                    }
                }
            }
        }

        // ── Duration label ──
        Text {
            id: durationLabel
            objectName: "durationLabel"
            text: root.isPreparing
                ? (root.preparingStatus || qsTr("Preparing..."))
                : (root.isPaused ? qsTr("Paused %1").arg(root.duration) : root.duration)
            Accessible.role: Accessible.StaticText
            Accessible.name: text
            font.family: root.monoFont
            font.pixelSize: ComponentTokens.recordingControlBarFontSize
            font.weight: Font.DemiBold
            color: root.isPreparing
                ? Qt.rgba(root.themeText.r, root.themeText.g,
                          root.themeText.b, 180/255)
                : root.themeText
            // Reserve the longest state up front. Device-specific progress
            // strings may be longer, but must never push Stop sideways.
            FontMetrics { id: durationMetrics; font: durationLabel.font }
            readonly property int reservedWidth: Math.ceil(Math.max(
                durationMetrics.advanceWidth(qsTr("Preparing...")),
                durationMetrics.advanceWidth(qsTr("Paused %1").arg("888:88:88")),
                durationMetrics.advanceWidth("888:88:88"))) + 2
            Layout.minimumWidth: reservedWidth
            Layout.maximumWidth: reservedWidth
            Layout.preferredWidth: reservedWidth
            elide: root.isPreparing ? Text.ElideRight : Text.ElideLeft
            verticalAlignment: Text.AlignVCenter
            onTextChanged: if (statusHover.hovered) statusHover.updateTooltip()
            HoverHandler {
                id: statusHover
                enabled: root.isPreparing && durationLabel.truncated
                onHoveredChanged: updateTooltip()
                function updateTooltip() {
                    if (hovered) {
                        const p = durationLabel.mapToItem(root, 0, 0)
                        root.enterButton(root.preparingLabelId, p.x, p.y, durationLabel.width, durationLabel.height)
                    } else {
                        root.leaveButton(root.preparingLabelId)
                    }
                }
            }
        }

    }

    // ========================================================================
    // Button area (right side: pause/resume, stop)
    // ========================================================================
    component ControlButton: Item {
        id: control
        property int buttonId: 0
        property url iconSource
        property color iconColor: root.themeIconNormal
        property color hoverIconColor: iconColor
        property string accessibleName
        signal activated()

        width: root.buttonSize
        height: root.buttonSize
        enabled: !root.isPreparing
        opacity: enabled ? 1 : 0.5
        activeFocusOnTab: enabled
        Keys.onPressed: event => {
            if ([Qt.Key_Space, Qt.Key_Return, Qt.Key_Enter].includes(event.key)) {
                event.accepted = true
                if (enabled && !event.isAutoRepeat) control.activated()
            }
        }
        FocusFrame { showFocus: control.activeFocus }

        Accessible.role: Accessible.Button
        Accessible.name: accessibleName
        Accessible.onPressAction: if (!root.isPreparing) control.activated()

        Rectangle {
            anchors.fill: parent
            anchors.margins: 2
            radius: ComponentTokens.recordingControlBarButtonRadius
            color: root.themeHoverBg
            visible: controlMouseArea.containsMouse && !root.isPreparing
        }

        SvgIcon {
            anchors.centerIn: parent
            source: control.iconSource
            iconSize: ComponentTokens.recordingControlBarIconSize
            color: controlMouseArea.containsMouse && !root.isPreparing
                ? control.hoverIconColor : control.iconColor
        }

        MouseArea {
            id: controlMouseArea
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: CursorTokens.toolbarControl
            enabled: !root.isPreparing

            onClicked: control.activated()

            onContainsMouseChanged: control.updateTooltip()
        }

        // Pausing or resuming renames the button under the pointer.
        onAccessibleNameChanged: if (controlMouseArea.containsMouse) updateTooltip()

        function updateTooltip() {
            if (controlMouseArea.containsMouse) {
                const mapped = control.mapToItem(root, 0, 0)
                root.enterButton(control.buttonId, mapped.x, mapped.y,
                                 control.width, control.height)
            } else {
                root.leaveButton(control.buttonId)
            }
        }
    }

    Row {
        id: buttonArea
        anchors {
            right: parent.right
            rightMargin: root.contentMarginH
            verticalCenter: parent.verticalCenter
        }
        spacing: root.buttonSpacing
        z: 2

        // ── Pause/Resume button (buttonId 1) ──
        ControlButton {
            objectName: "pauseResumeButton"
            buttonId: 1
            iconSource: root.isPaused ? "qrc:/icons/icons/play.svg" : "qrc:/icons/icons/pause.svg"
            iconColor: root.themeIconNormal
            hoverIconColor: root.themeIconActive
            accessibleName: root.isPaused ? root.resumeButtonName : root.pauseButtonName
            onActivated: root.isPaused ? root.resumeRequested() : root.pauseRequested()
        }

        // ── Stop button (buttonId 0) ──
        ControlButton {
            objectName: "stopButton"
            buttonId: 0
            iconSource: "qrc:/icons/icons/stop.svg"
            iconColor: root.themeIconRecord
            accessibleName: root.stopButtonName
            onActivated: root.stopRequested()
        }
    }
}
