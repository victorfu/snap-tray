pragma ComponentBehavior: Bound

import QtQuick
import SnapTrayQml

// Fixed slots. Only the screen budget, locale and font metrics affect geometry.
Item {
    id: root

    property string duration: "00:00:00"
    property bool reducedMotion: SemanticTokens.reducedMotion
    property string regionSize: ""
    property string fpsText: ""
    property bool isPaused: false
    property bool isPreparing: false
    property string preparingStatus: ""
    property bool stopOpensPreview: false
    property int maximumWidth: 560
    property int preferredWidth: 560
    property var audio: null
    readonly property string kind: audio ? audio.kind : "unknown"
    readonly property string audioLabel: audio ? audio.label : qsTr("Checking audio…")
    readonly property string audioDescription: (isPaused ? pausedText + " · " : "")
        + (audio ? audio.details : audioLabel)
    readonly property string captureDescription: qsTr("Recording area (logical) · %1 · Target %2").arg(regionSize).arg(fpsText)
    readonly property string recordingText: qsTranslate("RecordingAudioStatus", "Recording")
    readonly property string pausedText: qsTranslate("PinHoverBar", "Paused")
    readonly property string statusText: isPaused ? pausedText : recordingText
    readonly property string pauseButtonName: qsTr("Pause Recording")
    readonly property string resumeButtonName: qsTr("Resume Recording")
    readonly property string stopButtonName: stopOpensPreview ? qsTr("Stop and Review") : qsTr("Stop Recording")
    readonly property int preparingLabelId: 2
    readonly property int audioLabelId: 3
    readonly property int captureLabelId: 4
    readonly property color accent: ComponentTokens.recordingControlBarIconNormal
    readonly property color red: ComponentTokens.recordingControlBarIconRecord
    readonly property color amber: ComponentTokens.recordingPauseInk
    readonly property color ink: ComponentTokens.recordingControlBarText
    readonly property int barHeight: ComponentTokens.recordingControlBarHeight
    readonly property int buttonSize: ComponentTokens.recordingControlBarButtonSize
    readonly property int buttonSpacing: ComponentTokens.recordingControlBarButtonSpacing
    readonly property int contentMarginH: ComponentTokens.recordingControlBarMarginH
    readonly property bool narrow: width < 460
    readonly property int itemSpacing: narrow ? 6 : ComponentTokens.recordingControlBarItemSpacing
    readonly property int labelSize: narrow ? 12 : ComponentTokens.recordingControlBarFontSize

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

    width: Math.min(maximumWidth, preferredWidth)
    height: barHeight
    onWidthChanged: contentWidthChanged()

    GlassSurface {
        anchors.fill: parent
        glassBg: ComponentTokens.recordingControlBarBg
        glassBgTop: ComponentTokens.recordingControlBarBgTop
        glassBorder: ComponentTokens.recordingControlBarBorder
        glassHighlight: ComponentTokens.recordingControlBarHighlight
        glassRadius: ComponentTokens.recordingControlBarRadius
    }

    MouseArea {
        id: dragArea
        objectName: "recordingDragArea"
        width: buttonArea.x
        height: root.height
        cursorShape: pressed ? CursorTokens.panelDragActive : CursorTokens.panelDragIdle
        property point pressStart
        onPressed: mouse => {
            pressStart = Qt.point(mouse.x, mouse.y)
            root.dragStarted()
        }
        onPositionChanged: mouse => {
            if (pressed) root.dragMoved(mouse.x - pressStart.x, mouse.y - pressStart.y)
        }
        onReleased: root.dragFinished()
        onCanceled: root.dragFinished()
    }

    component Hint: HoverHandler {
        id: hint
        required property int code
        required property string description
        function refresh() {
            if (hovered && enabled && !dragArea.pressed) {
                const point = parent.mapToItem(root, 0, 0)
                root.enterButton(code, point.x, point.y, parent.width, parent.height)
            } else root.leaveButton(code)
        }
        onHoveredChanged: refresh()
        onDescriptionChanged: if (hovered) refresh()
        onEnabledChanged: if (!enabled) root.leaveButton(code)
    }
    component Divider: Rectangle {
        anchors.verticalCenter: parent.verticalCenter
        width: 1
        height: 18
        color: ComponentTokens.recordingControlBarSeparator
    }
    component Label: Text {
        anchors.verticalCenter: parent.verticalCenter
        font.family: SemanticTokens.fontFamily
        font.pixelSize: root.labelSize
        font.weight: Font.DemiBold
        textFormat: Text.PlainText
        elide: Text.ElideRight
        color: root.ink
    }

    Grid {
        id: grip
        x: root.contentMarginH
        anchors.verticalCenter: parent.verticalCenter
        columns: 2
        spacing: 2
        Repeater {
            model: 6
            Rectangle { width: 2; height: 2; radius: 1; color: SemanticTokens.textSecondary }
        }
    }
    Rectangle {
        id: indicator
        objectName: "recordingIndicator"
        x: grip.x + grip.width + root.itemSpacing
        anchors.verticalCenter: parent.verticalCenter
        width: ComponentTokens.recordingControlBarIndicatorSize
        height: width
        radius: width / 2
        color: root.isPreparing ? SemanticTokens.textSecondary : root.isPaused ? root.amber : root.red
        property real gradientAngle: 0
        readonly property real recordingStep: 0.125
        opacity: root.reducedMotion || root.isPaused ? 1
            : root.isPreparing ? 0.75 + 0.25 * Math.sin(gradientAngle * 2 * Math.PI)
            : 0.95 + 0.05 * Math.cos(gradientAngle * 2 * Math.PI)
        // Continuous updates during capture defeat sparse-frame encoding.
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
                if (!root.isPreparing && !root.isPaused && !root.reducedMotion)
                    indicator.gradientAngle = (indicator.gradientAngle + indicator.recordingStep) % 1
            }
        }
    }
    FontMetrics { id: stateMetrics; font: stateLabel.font }
    FontMetrics {
        id: timeMetrics
        font.family: Qt.platform.os === "osx" ? "Menlo" : Qt.platform.os === "windows" ? "Consolas" : "monospace"
        font.pixelSize: root.labelSize
        font.weight: Font.DemiBold
    }
    readonly property int stateStart: indicator.x + indicator.width + itemSpacing
    readonly property int timerSlot: Math.ceil(timeMetrics.advanceWidth("888:88:88")) + 2
    readonly property int statusBudget: Math.max(0, buttonArea.x - stateStart - timerSlot - 5 * itemSpacing - 48)
    readonly property string recordingLabel: stateMetrics.advanceWidth(recordingText) + 2 <= statusBudget
        ? recordingText : "REC"
    readonly property string pausedLabel: stateMetrics.advanceWidth(pausedText) + 2 <= statusBudget
        ? pausedText : "Ⅱ"
    readonly property int statusSlot: Math.min(statusBudget, Math.ceil(Math.max(
        stateMetrics.advanceWidth(recordingLabel), stateMetrics.advanceWidth(pausedLabel))) + 2)
    Label {
        id: stateLabel
        objectName: "recordingState"
        x: root.stateStart
        width: root.statusSlot
        visible: !root.isPreparing && width > 0
        text: root.isPaused ? root.pausedLabel : root.recordingLabel
        color: root.isPaused ? root.amber : root.red
        Accessible.role: Accessible.StaticText
        Accessible.name: root.statusText
    }
    Label {
        id: durationLabel
        objectName: "durationLabel"
        x: root.stateStart + (root.isPreparing ? 0 : root.statusSlot + root.itemSpacing)
        width: firstLine.x - x - root.itemSpacing
        font.family: root.isPreparing ? SemanticTokens.fontFamily : timeMetrics.font.family
        text: root.isPreparing ? (root.preparingStatus || qsTr("Preparing...")) : root.duration
        Accessible.role: Accessible.StaticText
        Accessible.name: root.isPreparing ? text : root.statusText + " " + text
        Hint {
            code: root.preparingLabelId
            enabled: root.isPreparing && durationLabel.truncated
            description: durationLabel.text
        }
    }
    Divider {
        id: firstLine
        objectName: "recordingFirstDivider"
        x: root.stateStart + root.statusSlot + root.timerSlot + 2 * root.itemSpacing
    }
    Divider {
        id: lastLine
        objectName: "recordingLastDivider"
        x: buttonArea.x - root.itemSpacing - width
    }
    Item {
        id: summary
        objectName: "recordingSummary"
        anchors.verticalCenter: parent.verticalCenter
        x: firstLine.x + root.itemSpacing + 1
        width: Math.max(0, lastLine.x - x - root.itemSpacing)
        height: root.height
        clip: true
        readonly property bool showCapture: !root.narrow && root.regionSize !== "" && root.fpsText !== ""
            && details.implicitWidth + 2 * root.itemSpacing + 22 + audioMetrics.advanceWidth(root.audioLabel) <= width

        Item {
            id: audioItem
            objectName: "recordingAudio"
            x: summary.showCapture ? details.width + 2 * root.itemSpacing : 0
            width: parent.width - x
            height: parent.height
            readonly property color tone: root.kind === "active" ? root.accent
                : root.kind === "partial" ? root.amber : root.kind === "failed" ? root.red : SemanticTokens.textSecondary
            Accessible.role: Accessible.StaticText
            Accessible.name: root.audioDescription
            Hint { code: root.audioLabelId; description: root.audioDescription }
            SvgIcon {
                id: audioIcon
                objectName: "recordingAudioIcon"
                anchors.verticalCenter: parent.verticalCenter
                iconSize: ComponentTokens.recordingControlBarIconSize
                visible: root.kind !== "partial"
                color: audioItem.tone
                source: {
                    switch (root.kind) {
                    case "off": return "qrc:/icons/icons/volume-x.svg"
                    case "active": return root.audio.systemOnly ? "qrc:/icons/icons/volume-2.svg" : "qrc:/icons/icons/mic.svg"
                    case "format": return "qrc:/icons/icons/film.svg"
                    case "failed": return "qrc:/icons/icons/close.svg"
                    default: return "qrc:/icons/icons/timer.svg"
                    }
                }
            }
            Label {
                visible: root.kind === "partial"
                text: "⚠"
                color: root.amber
                font.pixelSize: 16
            }
            FontMetrics { id: audioMetrics; font: audioText.font }
            SvgIcon {
                anchors.verticalCenter: parent.verticalCenter
                x: 22
                visible: !audioText.visible && audioItem.width >= x + iconSize
                    && (root.kind === "partial" || (root.kind === "active" && root.audio.both))
                iconSize: ComponentTokens.recordingControlBarIconSize
                source: root.audio && root.audio.pending ? "qrc:/icons/icons/timer.svg"
                    : root.audio && root.audio.micOnly ? "qrc:/icons/icons/mic.svg" : "qrc:/icons/icons/volume-2.svg"
                color: audioItem.tone
            }
            Label {
                id: audioText
                objectName: "recordingAudioText"
                x: 22
                width: Math.max(0, parent.width - x)
                color: audioItem.tone
                text: {
                    if (audioMetrics.advanceWidth(root.audioLabel) <= width) return root.audioLabel
                    if (root.kind === "partial") return qsTr("Partial loss")
                    if (root.kind === "active" && root.audio.both) return qsTranslate("RecordingSettings", "Audio")
                    if (root.kind === "starting") return qsTranslate("RecordingAudioStatus", "Starting")
                    return root.audioLabel
                }
                visible: audioMetrics.advanceWidth(text) <= width
            }
        }
        Label {
            id: details
            objectName: "recordingCaptureDetails"
            visible: summary.showCapture
            text: root.regionSize + " · " + root.fpsText
            color: SemanticTokens.textSecondary
            font.pixelSize: DesignSystem.fontSizeSmallBody
            font.weight: Font.Medium
            Accessible.name: root.captureDescription
            Hint { code: root.captureLabelId; description: root.captureDescription }
        }
    }

    component ControlButton: Item {
        id: control
        property int buttonId: 0
        property url iconSource
        property color iconColor: root.accent
        readonly property bool stop: buttonId === 0
        property string accessibleName
        signal activated()

        width: root.buttonSize
        height: root.buttonSize
        enabled: !root.isPreparing
        opacity: enabled ? 1 : 0.5
        activeFocusOnTab: true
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
            radius: ComponentTokens.recordingControlBarButtonRadius
            color: control.stop
                ? (controlMouseArea.containsMouse ? ComponentTokens.recordingStopHover : ComponentTokens.recordingStopFill)
                : root.isPaused ? ComponentTokens.buttonPrimaryBackground
                : controlMouseArea.containsMouse ? ComponentTokens.recordingControlBarHoverBg
                : ComponentTokens.settingsSidebarActiveItem
            scale: controlMouseArea.pressed && !root.reducedMotion ? 0.92 : 1
            Rectangle {
                visible: control.stop
                anchors.centerIn: parent
                width: 13
                height: 13
                radius: 3
                color: root.red
            }
            SvgIcon {
                visible: !control.stop
                anchors.centerIn: parent
                source: control.iconSource
                iconSize: ComponentTokens.recordingControlBarIconSize
                color: root.isPaused ? ComponentTokens.recordingControlBarIconActive : control.iconColor
            }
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
            accessibleName: root.isPaused ? root.resumeButtonName : root.pauseButtonName
            onActivated: root.isPaused ? root.resumeRequested() : root.pauseRequested()
        }

        // ── Stop button (buttonId 0) ──
        ControlButton {
            objectName: "stopButton"
            buttonId: 0
            accessibleName: root.stopButtonName
            onActivated: root.stopRequested()
        }
    }
}
