pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import SnapTrayQml

/**
 * RecordingAreaSelector.qml (#194)
 *
 * Chooses an area of one screen before recording. Recording-only: the
 * screenshot Region Selector is not involved. The capture stays full screen
 * in edit mode (the area is the preview's initial crop) and records the area
 * in quick mode. Drag to draw, drag inside to move; Enter records, Esc
 * cancels. Coordinates are logical, relative to the screen.
 */
Item {
    id: root

    // Set from C++.
    property real devicePixelRatio: 1.0
    property int minSide: 32 // logical; 64 video pixels at devicePixelRatio

    property bool editMode: false
    property bool keepProject: false
    property int keyMode: 0
    property bool needsPermission: false
    property string sourceName: ""
    property string prompterName: ""
    property bool confirmingFull: false
    property bool confirmingArea: false
    property bool returnedFromSetup: false
    readonly property bool reviewing: confirmingFull || confirmingArea
    readonly property bool compact: toolbar.compact
    property bool adjusted: false
    property size effectiveSize: Qt.size(0, 0)
    readonly property string selectionSize: effectiveSize.width > 0
        ? effectiveSize.width + " × " + effectiveSize.height
        : Math.round(selW * devicePixelRatio) + " × " + Math.round(selH * devicePixelRatio)
    function resetMeasurement() {
        adjusted = false
        effectiveSize = Qt.size(0, 0)
    }
    onSelXChanged: resetMeasurement()
    onSelYChanged: resetMeasurement()
    onSelWChanged: resetMeasurement()
    onSelHChanged: resetMeasurement()
    readonly property string scopeText: confirmingFull ? qsTr("Switch to recording the entire screen?")
        : editMode ? qsTranslate("ScreenPickerDialog", "The whole screen is still recorded; the preview opens cropped to the area.")
                   : qsTranslate("ScreenPickerDialog", "Only the area is recorded.")
    readonly property string disclosure: {
        let keys = qsTranslate("ScreenPickerDialog", "Keys off for this recording")
        if (editMode && keyMode !== 0) {
            keys = (needsPermission ? qsTranslate("ScreenPickerDialog", "Permission required at start") + " · " : "")
                + (keyMode === 2 ? qsTranslate("ScreenPickerDialog", "Every key, including what you type. Do not use while entering passwords.")
                                 : qsTranslate("RecordingSettings", "Shortcuts only"))
        }
        if (editMode) keys += " · " + (keepProject
            ? qsTranslate("RecordingPrivacy", "Editable projects keep the original recording and any recorded keys.")
            : qsTranslate("RecordingPrivacy", "Without an editable project, saving deletes the temporary recording and its key data."))
        return keys
    }

    property real selX: 0
    property real selY: 0
    property real selW: 0
    property real selH: 0
    readonly property bool hasSelection: selW >= minSide && selH >= minSide

    // Index-aligned with ratioLabels; {0, 0} = free.
    property int ratioIndex: 0
    readonly property var ratios: [[0, 0], [16, 9], [4, 3], [1, 1], [9, 16]]
    readonly property var ratioLabels: [qsTr("Free"), "16:9", "4:3", "1:1", "9:16"]
    readonly property real ratio: ratios[ratioIndex][0] > 0 ? ratios[ratioIndex][0] / ratios[ratioIndex][1] : 0

    readonly property color dimColor: Qt.rgba(0, 0, 0, 0.45)
    readonly property int toolbarMargin: 24

    signal accepted(real x, real y, real width, real height)
    signal fullScreenChosen()
    signal cancelled()
    signal setupRequested()
    signal selectionSettled()

    focus: true
    Keys.onEscapePressed: {
        if (reviewing) backToArea()
        else cancelled()
    }
    Keys.onPressed: function(event) {
        if (reviewing && noticeScroll.contentHeight > noticeScroll.height
                && (event.key === Qt.Key_PageDown || event.key === Qt.Key_PageUp)) {
            const step = noticeScroll.height * (event.key === Qt.Key_PageDown ? 1 : -1)
            noticeScroll.contentY = Math.max(0, Math.min(noticeScroll.contentHeight - noticeScroll.height,
                                                        noticeScroll.contentY + step))
            event.accepted = true
            return
        }
        if (event.key === Qt.Key_F6) {
            toolbar.atTop = !toolbar.atTop
            event.accepted = true
            return
        }
        if (!root.activeFocus || reviewing || !hasSelection) return
        const dx = Number(event.key === Qt.Key_Right) - Number(event.key === Qt.Key_Left)
        const dy = Number(event.key === Qt.Key_Down) - Number(event.key === Qt.Key_Up)
        if (!dx && !dy) return
        event.accepted = true
        const step = 1 / devicePixelRatio
        if (event.modifiers & Qt.ShiftModifier) {
            selW += (dx || dy * ratio) * step
            if (!ratio) selH += dy * step
        } else {
            selX += dx * step
            selY += dy * step
        }
        clampSelection()
    }
    Keys.onReturnPressed: event => { if (!event.isAutoRepeat) root.confirm() }
    Keys.onEnterPressed: event => { if (!event.isAutoRepeat) root.confirm() }

    function confirm() {
        if (!hasSelection || reviewing) return
        if (compact) review(false)
        else accepted(selX, selY, selW, selH)
    }

    function chooseFullScreen() {
        if (reviewing) return
        if (compact || (!editMode && hasSelection)) review(true)
        else fullScreenChosen()
    }

    function review(full) {
        confirmingFull = full
        confirmingArea = !full
        noticeScroll.contentY = 0
        backButton.forceActiveFocus()
    }

    function backToArea() {
        confirmingFull = false
        confirmingArea = false
        root.forceActiveFocus()
    }

    function clampSelection() {
        if (ratio > 0) {
            const minimumWidth = Math.max(minSide, minSide * ratio)
            selW = Math.min(width, height * ratio, Math.max(minimumWidth, selW))
            selH = selW / ratio
        } else {
            selW = Math.min(width, Math.max(minSide, selW))
            selH = Math.min(height, Math.max(minSide, selH))
        }
        selX = Math.max(0, Math.min(selX, width - selW))
        selY = Math.max(0, Math.min(selY, height - selH))
    }

    // The largest rect of the ratio inside the current one (or the screen).
    function applyRatio(index) {
        ratioIndex = index
        if (ratio <= 0) return
        const bounds = hasSelection ? Qt.rect(selX, selY, selW, selH) : Qt.rect(0, 0, width, height)
        let w = bounds.width
        let h = w / ratio
        if (h > bounds.height) {
            h = bounds.height
            w = h * ratio
        }
        selX = bounds.x + (bounds.width - w) / 2
        selY = bounds.y + (bounds.height - h) / 2
        selW = w
        selH = h
        clampSelection()
    }

    // Drawing from a point to another, kept to the ratio and on the screen.
    function drawTo(ax, ay, bx, by) {
        bx = Math.max(0, Math.min(bx, width))
        by = Math.max(0, Math.min(by, height))
        let w = Math.abs(bx - ax)
        let h = Math.abs(by - ay)
        if (ratio > 0) {
            if (w / Math.max(h, 1) > ratio) h = w / ratio
            else w = h * ratio
            const maxW = bx >= ax ? width - ax : ax
            const maxH = by >= ay ? height - ay : ay
            if (w > maxW) { w = maxW; h = w / ratio }
            if (h > maxH) { h = maxH; w = h * ratio }
        }
        selX = bx >= ax ? ax : ax - w
        selY = by >= ay ? ay : ay - h
        selW = w
        selH = h
    }

    // Dimmed outside the area (the whole screen before one is drawn).
    Rectangle { x: 0; y: 0; width: root.width; height: root.hasSelection || root.selW > 0 ? root.selY : root.height; color: root.dimColor }
    Rectangle { visible: root.selW > 0; x: 0; y: root.selY; width: root.selX; height: root.selH; color: root.dimColor }
    Rectangle { visible: root.selW > 0; x: root.selX + root.selW; y: root.selY; width: root.width - root.selX - root.selW; height: root.selH; color: root.dimColor }
    Rectangle { visible: root.selW > 0; x: 0; y: root.selY + root.selH; width: root.width; height: root.height - root.selY - root.selH; color: root.dimColor }

    Rectangle {
        objectName: "areaSelectionFrame"
        visible: root.selW > 0
        x: root.selX
        y: root.selY
        width: root.selW
        height: root.selH
        color: "transparent"
        border.width: 2
        border.color: DesignSystem.accentDefault
        Rectangle {
            anchors.fill: parent
            anchors.margins: 2
            color: "transparent"
            border.width: 1
            border.color: "white"
        }
    }

    // The size the recording's crop will have, in video pixels.
    Rectangle {
        objectName: "areaSizeLabel"
        visible: root.selW > 0
        x: Math.min(root.selX, root.width - width)
        y: root.selY >= height + 6 ? root.selY - height - 6 : root.selY + 6
        width: sizeText.implicitWidth + 12
        height: sizeText.implicitHeight + 6
        radius: SemanticTokens.radiusSmall
        color: Qt.rgba(0, 0, 0, 0.7)
        Text {
            id: sizeText
            anchors.centerIn: parent
            text: (root.editMode ? qsTr("Initial crop") : qsTr("Recording area")) + "  "
                + root.selectionSize + (root.adjusted ? "  ·  X " + root.selX + "  Y " + root.selY : "")
            color: "white"
            font.pixelSize: SemanticTokens.fontSizeCaption
            font.family: SemanticTokens.fontFamily
        }
    }

    MouseArea {
        id: drawArea
        enabled: !root.reviewing
        objectName: "areaDrawArea"
        anchors.fill: parent
        cursorShape: CursorTokens.captureSelection
        property real anchorX: 0
        property real anchorY: 0
        property bool moving: false
        property bool dragging: false
        onCanceled: dragging = false
        property real grabX: 0
        property real grabY: 0
        onPressed: function(mouse) {
            toolbar.dragY = toolbar.y
            dragging = true
            root.forceActiveFocus()
            moving = root.hasSelection && mouse.x >= root.selX && mouse.x <= root.selX + root.selW
                && mouse.y >= root.selY && mouse.y <= root.selY + root.selH
            if (moving) {
                grabX = mouse.x - root.selX
                grabY = mouse.y - root.selY
            } else {
                anchorX = mouse.x
                anchorY = mouse.y
                root.selX = mouse.x
                root.selY = mouse.y
                root.selW = 0
                root.selH = 0
            }
        }
        onPositionChanged: function(mouse) {
            if (moving) {
                root.selX = Math.max(0, Math.min(mouse.x - grabX, root.width - root.selW))
                root.selY = Math.max(0, Math.min(mouse.y - grabY, root.height - root.selH))
            } else {
                root.drawTo(anchorX, anchorY, mouse.x, mouse.y)
            }
        }
        onReleased: {
            dragging = false
            // A click (or a tiny drag) keeps no area.
            if (!moving && (root.selW < root.minSide || root.selH < root.minSide)) {
                if (root.selW < 4 && root.selH < 4) {
                    root.selW = 0
                    root.selH = 0
                } else {
                    root.clampSelection()
                }
            }
            if (root.hasSelection) root.selectionSettled()
        }
        onDoubleClicked: root.confirm()
    }

    // The toolbar: ratio, full screen, cancel, record.
    Item {
        id: toolbar
        property bool atTop: false
        property real dragY: 0
        function preferredY() {
            const bottom = root.height - height - root.toolbarMargin
            if (atTop) return root.toolbarMargin
            if (!root.hasSelection) return bottom
            const below = root.selY + root.selH + root.toolbarMargin
            const above = root.selY - root.toolbarMargin - height
            if (below <= bottom) return below
            return above >= root.toolbarMargin ? above : bottom
        }
        objectName: "areaToolbar"
        readonly property real available: root.height - 2 * root.toolbarMargin
        readonly property bool compact: root.height < 300 || width < 420
            || details.implicitHeight + toolbarRow.implicitHeight + 32 > available
        readonly property bool reviewFits: details.implicitHeight + actions.implicitHeight + 32 <= available && width >= 240
        readonly property real reviewSpace: available - actions.implicitHeight - 32
        readonly property bool canScroll: root.returnedFromSetup && reviewSpace >= 40 && width >= 240
        // Wrapping can change either implicit height after the first layout.
        // Coalesce those changes and recheck before leaving the selector.
        readonly property bool needsSetup: root.reviewing && !reviewFits && !canScroll
        onNeedsSetupChanged: if (needsSetup) Qt.callLater(returnIfNeeded)
        function returnIfNeeded() {
            if (needsSetup) root.setupRequested()
        }
        readonly property bool showNotice: root.reviewing || !compact
        // One line where it fits; on a narrow screen (a portrait display at
        // 200%) the buttons wrap, so Record is always on screen (PR #205 review).
        readonly property real naturalWidth: {
            let total = 0
            let count = 0
            for (let i = 0; i < toolbarRow.children.length; ++i) {
                const child = toolbarRow.children[i]
                if (child.implicitWidth > 0) {
                    total += child.implicitWidth
                    ++count
                }
            }
            return total + Math.max(0, count - 1) * toolbarRow.spacing
        }
        width: Math.max(1, Math.min(Math.max(540, naturalWidth + 24), root.width - 2 * root.toolbarMargin))
        height: (showNotice ? noticeScroll.height + 8 : 0)
                + (root.reviewing ? actions.implicitHeight : toolbarRow.implicitHeight) + 24
        anchors.horizontalCenter: parent.horizontalCenter
        y: drawArea.dragging ? dragY : Math.max(0, preferredY())

        GlassSurface {
            anchors.fill: parent
            glassBg: ComponentTokens.annotationGlass
            glassBgTop: ComponentTokens.annotationGlassTop
            glassHighlight: ComponentTokens.annotationHighlight
            glassBorder: ComponentTokens.annotationEdge
            glassRadius: ComponentTokens.settingsCardRadius
        }

        // Catch presses on the hint and padding behind the toolbar controls.
        MouseArea {
            anchors.fill: parent
            cursorShape: CursorTokens.defaultCursor
        }

        Flickable {
            id: noticeScroll
            objectName: "areaNoticeScroll"
            x: 12
            y: 12
            width: parent.width - 24
            height: root.reviewing && toolbar.canScroll
                ? Math.min(contentHeight, toolbar.reviewSpace) : contentHeight
            visible: toolbar.showNotice
            contentHeight: details.implicitHeight
            contentWidth: width
            interactive: contentHeight > height
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: noticeScroll.interactive ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff }

            Column {
                id: details
                width: noticeScroll.width - (noticeScroll.interactive ? 12 : 0)
                spacing: 4
                Text {
                    id: mode
                    width: parent.width
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                    text: (root.editMode ? qsTranslate("ScreenPickerDialog", "Edit in the preview")
                                         : qsTranslate("ScreenPickerDialog", "Save right away"))
                        + (root.sourceName ? " · " + root.sourceName : "")
                        + (root.prompterName ? " · " + qsTranslate("ScreenPickerDialog", "Teleprompter display") + " " + root.prompterName : "")
                    color: ComponentTokens.annotationAccent
                    font.pixelSize: SemanticTokens.fontSizeCaption
                    font.weight: Font.DemiBold
                    font.family: SemanticTokens.fontFamily
                }
                Text {
                    id: notice
                    objectName: "areaScopeNotice"
                    width: parent.width
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                    text: root.scopeText + (root.confirmingArea ? "  " + root.selectionSize : "")
                    color: SemanticTokens.textPrimary
                    font.pixelSize: SemanticTokens.fontSizeBody
                    font.weight: Font.DemiBold
                    font.family: SemanticTokens.fontFamily
                    Accessible.role: Accessible.StaticText
                    Accessible.name: text
                }
                Text {
                    width: parent.width
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                    text: root.disclosure
                    color: ComponentTokens.annotationInk
                    font.pixelSize: SemanticTokens.fontSizeCaption
                    font.family: SemanticTokens.fontFamily
                }
            }
        }

        Flow {
            id: actions
            x: 12
            y: toolbar.showNotice ? noticeScroll.y + noticeScroll.height + 8 : 12
            width: parent.width - 24
            spacing: 6
            visible: root.reviewing
            DialogButton {
                id: backButton
                objectName: "areaBackButton"
                text: qsTr("Cancel")
                onClicked: root.backToArea()
            }
            DialogButton {
                objectName: "areaChangeButton"
                visible: root.compact
                text: qsTranslate("ScreenPickerDialog", "Change")
                onClicked: root.setupRequested()
            }
            DialogButton {
                objectName: root.confirmingFull ? "areaConfirmFullButton" : "areaConfirmSelectionButton"
                text: root.confirmingFull ? qsTr("Full Screen") : qsTranslate("ScreenPickerDialog", "Start Recording")
                style: "primary"
                enabled: root.reviewing && (toolbar.reviewFits || (toolbar.canScroll && noticeScroll.atYEnd))
                    && (root.confirmingFull || root.hasSelection)
                Accessible.description: notice.text + " · " + root.disclosure
                onClicked: {
                    if (!enabled) return
                    if (root.confirmingFull) root.fullScreenChosen()
                    else root.accepted(root.selX, root.selY, root.selW, root.selH)
                }
            }
        }

        Flow {
            id: toolbarRow
            x: actions.x
            y: actions.y
            visible: !root.reviewing
            width: parent.width - 24
            spacing: 6

            Text {
                height: Math.max(28, implicitHeight)
                width: Math.min(implicitWidth, toolbarRow.width)
                wrapMode: Text.Wrap
                verticalAlignment: Text.AlignVCenter
                text: root.hasSelection ? qsTr("Drag to move or redraw")
                    : root.editMode ? qsTr("Drag to set the initial crop") : qsTr("Drag to choose the area to record")
                color: SemanticTokens.textPrimary
                font.pixelSize: SemanticTokens.fontSizeCaption
                font.family: SemanticTokens.fontFamily
                rightPadding: 6
            }

            Repeater {
                model: root.ratioLabels
                DialogButton {
                    required property int index
                    required property string modelData
                    objectName: "areaRatio" + index
                    height: 28
                    text: modelData
                    style: root.ratioIndex === index ? "primary" : "secondary"
                    Accessible.role: Accessible.Button
                    Accessible.name: qsTr("Ratio %1").arg(modelData)
                    onClicked: {
                        root.applyRatio(index)
                        if (root.hasSelection) root.selectionSettled()
                    }
                }
            }

            DialogButton {
                objectName: "areaFullScreenButton"
                height: 28
                text: qsTr("Full Screen")
                style: "secondary"
                onClicked: root.chooseFullScreen()
            }
            DialogButton {
                objectName: "areaCancelButton"
                height: 28
                text: qsTr("Cancel")
                style: "secondary"
                onClicked: root.cancelled()
            }
            DialogButton {
                objectName: "areaRecordButton"
                height: 28
                enabled: root.hasSelection
                text: root.editMode ? qsTranslate("ScreenPickerDialog", "Start Recording") : qsTr("Record this area")
                style: "primary"
                Accessible.role: Accessible.Button
                Accessible.name: text + " · " + root.scopeText
                Accessible.description: mode.text + " · " + root.disclosure
                onClicked: root.confirm()
            }
        }
    }
}
