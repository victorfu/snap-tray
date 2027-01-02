pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import SnapTrayQml

// The Library (#226): screenshots (HistoryModel/HistoryBackend) and editable
// recording projects (RecordingLibraryViewModel) in one window. The list is
// libraryModel; each row's sourceRow addresses its own backend.
Item {
    id: root
    property bool recordingSupported: false
    property bool captureBlocked: false
    onCaptureBlockedChanged: if (captureBlocked) captureFeedbackTimer.restart()
    Timer {
        id: captureFeedbackTimer
        interval: ComponentTokens.toastDisplayDuration
        onTriggered: root.captureBlocked = false
    }
    signal captureRequested()
    signal recordingSettingsRequested()

    readonly property var modelObject: typeof historyModel !== "undefined" ? historyModel : null
    readonly property var backend: typeof historyBackend !== "undefined" ? historyBackend : null
    readonly property var library: typeof libraryModel !== "undefined" ? libraryModel : null
    readonly property var recordings: typeof recordingLibrary !== "undefined" ? recordingLibrary : null

    // Library sources (LibraryModel::Source) and kinds (LibraryModel::Kind).
    readonly property int sourceAll: 0
    readonly property int sourceScreenshots: 1
    readonly property int sourceRecordings: 2
    readonly property int kindScreenshot: 0
    readonly property int kindRecording: 1

    property string selectedKey: ""
    onSelectedKeyChanged: if (recordings) recordings.cancelRecovery()
    property int selectedIndex: -1
    property bool listMode: false
    readonly property bool popupVisible: quickPreview.visible || contextMenu.visible || recoveryPopup.visible
                                         || sortCombo.popup.visible || narrowFilter.popup.visible
    readonly property int listRowHeight: 92
    // The key whose delete waits for confirmation, or "".
    property string confirmKey: ""
    readonly property bool confirming: confirmKey !== ""

    readonly property int currentSource: library ? library.source : sourceAll
    // Rows are read by index; revision re-reads them after every rebuild.
    readonly property int selectedKind: library && selectedIndex >= 0
        ? (library.revision, library.kindAt(selectedIndex)) : -1
    readonly property bool resultOnly: selectedKind === kindScreenshot
        && (library.revision, libraryRole(selectedIndex, "resultOnly") === true)
    readonly property bool selectedBusy: selectedKind === kindRecording
        && (library.revision, libraryRole(selectedIndex, "busy") === true)
    readonly property bool selectedSavedExists: selectedKind === kindRecording
        && (library.revision, libraryRole(selectedIndex, "savedFileExists") === true)

    readonly property bool hasAnything: library && library.allCount > 0
    readonly property bool hasVisibleResults: library && library.count > 0
    readonly property bool narrow: width < 1040
    readonly property bool wide: !narrow
    property bool inspectorWanted: true
    property bool overlayOpen: false
    readonly property bool docked: wide && inspectorWanted && hasVisibleResults
    property int layoutEpoch: 0
    property string calendarKey: new Date().toDateString() + new Date().getTimezoneOffset()
    onCalendarKeyChanged: ++layoutEpoch
    onWidthChanged: if (wide || width < 820) overlayOpen = false
    onHasVisibleResultsChanged: if (!hasVisibleResults) overlayOpen = false
    Timer {
        interval: 30000
        repeat: true
        running: root.Window.window?.visible ?? false
        onTriggered: root.calendarKey = new Date().toDateString() + new Date().getTimezoneOffset()
    }
    function closeInspector() {
        if (wide) inspectorWanted = false
        overlayOpen = false
        root.forceActiveFocus()
    }
    function detailFor(index) {
        const status = libraryRole(index, "detailText") || ""
        const saved = libraryRole(index, "exportStatus") || ""
        return saved && status !== saved ? status + " · " + saved : status
    }
    function detailRows() {
        if (!library || selectedIndex < 0) return []
        void layoutEpoch
        const field = key => libraryRole(selectedIndex, key)
        const date = value => value && value.getTime && !isNaN(value.getTime())
            ? value.toLocaleString(Qt.locale(), Locale.ShortFormat) : "—"
        let rows = []
        if (selectedKind === kindRecording) {
            rows.push({label: field("recoveredCopy") ? qsTr("Copy created") : qsTr("Project created"),
                       value: date(field("projectCreated"))})
            if (field("recoveredCopy")) rows.push({label: qsTr("Captured"), value: "—"})
            rows.push({label: qsTr("Last modified"), value: date(field("projectModified"))})
            if (field("recoverable")) rows.push({label: qsTranslate("RecordingSettings", "Source"), value: field("sourceName")})
            if (field("durationText")) rows.push({label: qsTr("Duration"), value: field("durationText")})
            rows.push({label: field("kindLabel"), value: detailFor(selectedIndex)})
            rows.push({label: qsTr("Retention"), value: field("cleanupStatus")})
        } else {
            rows.push({label: qsTr("Captured"), value: date(field("captureTime"))})
            rows.push({label: qsTr("Screenshot"), value: field("resolution")})
            rows.push({label: qsTr("Details"), value: field("gridSummary")})
        }
        return rows
    }
    readonly property string currentTitle: sectionTitle()
    readonly property bool showProjectNote: currentSource === sourceRecordings
        || (currentSource === sourceAll && library && library.recordingCount > 0)
    readonly property int cleanupDays: recordings ? recordings.cleanupDays : 0

    property var sections: [
        { key: "all", text: qsTr("All Captures"), source: 0 },
        { key: "screenshots", text: qsTr("Screenshots"), source: 1 },
        { key: "recordings", text: qsTr("Recordings"), source: 2 }
    ]

    property var smartFolders: [
        { text: qsTr("Last 7 Days"), filterValue: 1 },
        { text: qsTr("Large Files"), filterValue: 2 },
        { text: qsTr("Replayable"), filterValue: 3 }
    ]

    property var sortOptions: [
        { text: qsTr("Newest First"), value: 0 },
        { text: qsTr("Oldest First"), value: 1 },
        { text: qsTr("Largest First"), value: 2 }
    ]

    // The command bar and context menu for each kind; Return opens the first.
    readonly property var screenshotActions: [
        { id: "edit", text: qsTr("Edit"), icon: "qrc:/icons/icons/pencil.svg" },
        { id: "pin", text: qsTr("Pin"), icon: "qrc:/icons/icons/pin.svg" },
        { id: "copy", text: qsTr("Copy"), icon: "qrc:/icons/icons/copy.svg" },
        { id: "save", text: qsTr("Save As..."), icon: "qrc:/icons/icons/save.svg" },
        { id: "export", text: qsTr("Export..."), icon: "" },
        { id: "delete", text: qsTr("Delete..."), icon: "qrc:/icons/icons/trash-2.svg", danger: true }
    ]
    readonly property var recordingActions: [
        { id: "open", text: libraryRole(selectedIndex, "recoverable")
                ? qsTranslate("RecordingRecoveryDialog", "Recover") : qsTr("Open in Editor"),
            icon: "qrc:/icons/icons/pencil.svg" },
        { id: "showSaved", text: qsTr("Show Saved File"), icon: "" },
        { id: "showFolder", text: qsTr("Show Project Folder"), icon: "" },
        { id: "deleteProject", text: qsTr("Delete Project..."), icon: "qrc:/icons/icons/trash-2.svg", danger: true }
    ]

    focus: true
    activeFocusOnTab: true

    function libraryRole(row, role) {
        if (!library || row < 0 || row >= library.count)
            return undefined
        void library.revision
        return library.roleAt(row, role)
    }

    function sectionTitle() {
        if (currentSource === sourceRecordings)
            return qsTr("Recordings")
        if (currentSource === sourceAll)
            return qsTr("All Captures")
        switch (modelObject ? modelObject.activeFilter : 0) {
        case 1:
            return qsTr("Last 7 Days")
        case 2:
            return qsTr("Large Files")
        case 3:
            return qsTr("Replayable")
        default:
            return qsTr("Screenshots")
        }
    }

    function showSection(source) {
        overlayOpen = false
        confirmKey = ""
        if (modelObject && source !== sourceRecordings)
            modelObject.activeFilter = 0
        if (library)
            library.source = source
    }

    function showSmartFolder(filterValue) {
        confirmKey = ""
        if (modelObject)
            modelObject.activeFilter = filterValue
        if (library)
            library.source = sourceScreenshots
    }

    function selectKey(key) {
        if (!key || !library || library.indexOfKey(key) < 0) return
        if (resultsView) resultsView.scrollKey = ""
        if (key !== selectedKey) {
            confirmKey = ""
            contextMenu.close()
        }
        selectedKey = key
        selectedIndex = library ? library.indexOfKey(key) : -1
    }

    // Both views use the same model and share the selected key.
    readonly property var resultsView: hasVisibleResults ? results.item : null

    function revealSelection() {
        const view = resultsView
        if (!view || selectedIndex < 0) return
        const line = view.lineFor(selectedIndex)
        if (line >= 0) view.positionViewAtIndex(line, ListView.Contain)
    }

    function navigateResults(key) {
        const view = resultsView
        if (!view || selectedIndex < 0) return false
        const line = view.lineFor(selectedIndex)
        if (line < 0) return false
        const column = selectedIndex - view.model[line].first
        const page = Math.max(1, Math.floor(view.height / (view.cellHeight + view.spacing)))
        const last = library.count - 1
        let index = selectedIndex
        let offset = 0
        switch (key) {
        case Qt.Key_Left: if (!listMode) --index; break
        case Qt.Key_Right: if (!listMode) ++index; break
        case Qt.Key_Up: offset = -1; break
        case Qt.Key_Down: offset = 1; break
        case Qt.Key_Home: index = 0; break
        case Qt.Key_End: index = last; break
        case Qt.Key_PageUp: offset = -page; break
        case Qt.Key_PageDown: offset = page; break
        default: return false
        }
        if (offset !== 0) {
            const target = view.model[Math.max(0, Math.min(view.count - 1, line + offset))]
            index = target.first + Math.min(column, target.length - 1)
        }
        const next = Math.max(0, Math.min(last, index))
        if (next !== selectedIndex) {
            selectKey(library.keyAt(next))
            root.Accessible.announce(libraryRole(next, "title") + ", " + libraryRole(next, "kindLabel"))
        }
        Qt.callLater(root.revealSelection)
        return true
    }

    function syncSelection() {
        if (!library || library.count === 0) {
            selectedKey = ""
            selectedIndex = -1
            confirmKey = ""
            return
        }
        var next = selectedKey !== "" ? library.indexOfKey(selectedKey) : -1
        if (next < 0) {
            next = 0
            selectedKey = library.keyAt(0)
        }
        selectedIndex = next
        if (confirmKey !== "" && library.indexOfKey(confirmKey) < 0)
            confirmKey = ""
    }

    function closePopups() {
        if (recoveryPopup.visible) {
            recordings.cancelRecovery()
            recoveryPopup.close()
        }
        quickPreview.close()
        contextMenu.close()
        sortCombo.popup.close()
        narrowFilter.popup.close()
    }

    function openContextMenu(globalX, globalY, key) {
        selectKey(key)
        contextMenu.model = selectedKind === kindRecording ? recordingMenuModel() : screenshotMenuModel()
        var localPoint = root.mapFromGlobal(globalX, globalY)
        contextMenu.anchorPoint = localPoint
        contextMenu.open()
    }

    function openSelectionMenu() {
        revealSelection()
        const view = resultsView
        const item = view?.currentItem?.cardAt(selectedIndex)
        if (!item) return
        const anchor = item.mapToGlobal(item.width / 2, item.height / 2)
        openContextMenu(anchor.x, anchor.y, selectedKey)
    }

    function menuModel(actions) {
        var items = []
        for (var i = 0; i < actions.length; ++i) {
            if (!actionEnabled(actions[i].id)) continue
            if (actions[i].danger && items.length > 0)
                items.push({ separator: true })
            items.push({ id: actions[i].id, text: actions[i].text, icon: actions[i].icon })
        }
        return items
    }
    function screenshotMenuModel() { return menuModel(screenshotActions) }
    function recordingMenuModel() { return menuModel(recordingActions) }

    function actionEnabled(actionId) {
        if (selectedIndex < 0)
            return false
        if (recordings?.checkingSource && (actionId === "open" || actionId === "deleteProject"))
            return false
        if (actionId === "edit" && resultOnly)
            return false
        if (actionId === "open" || actionId === "deleteProject")
            return !selectedBusy && (actionId !== "open" || libraryRole(selectedIndex, "canOpen") === true)
        if (actionId === "showSaved")
            return selectedSavedExists
        return true
    }

    function triggerAction(actionId) {
        if (selectedIndex < 0 || confirming || !actionEnabled(actionId))
            return
        var row = library.sourceRowAt(library.indexOfKey(selectedKey))
        if (row < 0) return
        if (selectedKind === kindScreenshot && backend) {
            if (actionId === "edit")
                backend.edit(row)
            else if (actionId === "pin")
                backend.pin(row)
            else if (actionId === "copy")
                backend.copy(row)
            else if (actionId === "save")
                backend.saveAs(row)
            else if (actionId === "export")
                backend.exportAs(row)
            else if (actionId === "delete")
                askDelete()
        } else if (selectedKind === kindRecording && recordings) {
            if (actionId === "open")
                recordings.open(row)
            else if (actionId === "showSaved")
                recordings.showSavedFile(row)
            else if (actionId === "showFolder")
                recordings.showInFolder(row)
            else if (actionId === "deleteProject")
                askDelete()
        }
    }

    function openSelected() {
        triggerAction(selectedKind === kindRecording ? "open" : resultOnly ? "pin" : "edit")
    }

    function askDelete() {
        if (selectedIndex < 0 || (selectedKind === kindRecording && !actionEnabled("deleteProject")))
            return
        confirmKey = selectedKey
        confirmCancelButton.forceActiveFocus()
    }

    function cancelDelete() {
        confirmKey = ""
        root.forceActiveFocus()
    }

    // Every path that drops the question (a new selection, section or smart
    // folder, a rebuild, a project opened in the preview) only clears
    // confirmKey. Take focus back from the hidden strip so Return opens the
    // selection instead of reaching its Delete button.
    onConfirmingChanged: {
        if (!confirming && (confirmDeleteButton.activeFocus || confirmCancelButton.activeFocus))
            root.forceActiveFocus()
    }

    // A project opened in the preview cannot be deleted: drop the question.
    onSelectedBusyChanged: if (selectedBusy && confirming) confirmKey = ""

    function confirmDelete() {
        if (!confirming)
            return
        if (selectedKind === kindRecording && selectedBusy) {
            cancelDelete()
            return
        }
        var index = library ? library.indexOfKey(confirmKey) : -1
        var kind = index >= 0 ? library.kindAt(index) : -1
        var row = index >= 0 ? library.sourceRowAt(index) : -1
        confirmKey = ""
        root.forceActiveFocus()
        if (row < 0)
            return
        if (kind === kindScreenshot && backend)
            backend.deleteEntry(row)
        else if (kind === kindRecording && recordings)
            recordings.remove(row)
    }

    Keys.onPressed: function(event) {
        if (event.key === Qt.Key_Escape && confirming) {
            cancelDelete()
            event.accepted = true
            return
        }
        if (selectedIndex < 0 || confirming || popupVisible || !root.activeFocus)
            return
        if (event.key === Qt.Key_Menu
                || (event.key === Qt.Key_F10 && event.modifiers === Qt.ShiftModifier)) {
            if (!event.isAutoRepeat) openSelectionMenu()
            event.accepted = true
        } else if (!(event.modifiers & ~Qt.KeypadModifier) && navigateResults(event.key)) {
            event.accepted = true
        } else if (event.key === Qt.Key_Space && !event.modifiers) {
            if (!event.isAutoRepeat) quickPreview.open()
            event.accepted = true
        } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
            if (!event.isAutoRepeat) openSelected()
            event.accepted = true
        } else if (event.key === Qt.Key_Delete || event.key === Qt.Key_Backspace) {
            askDelete()
            event.accepted = true
        }
    }

    Connections {
        target: root.library

        function onRowsMoved() {
            ++root.layoutEpoch
            root.syncSelection()
        }

        function onModelReset() {
            ++root.layoutEpoch
            contextMenu.close()
            // A filter or a deletion must not silently preview a different capture.
            if (quickPreview.visible && root.library.indexOfKey(root.selectedKey) < 0)
                quickPreview.close()
            root.syncSelection()
        }
    }

    Connections {
        target: root.recordings
        function onConfirmationRequested() { recoveryPopup.open() }
        function onRecoveryChanged() {
            if (!root.recordings.recoveryDescription) recoveryPopup.close()
        }
    }

    Component.onCompleted: {
        syncSelection()
        forceActiveFocus()
    }

    component GridGlyph: Canvas {
        property color strokeColor: SemanticTokens.textSecondary
        implicitWidth: 16
        implicitHeight: 16
        width: implicitWidth
        height: implicitHeight
        antialiasing: true
        renderTarget: Canvas.Image

        onStrokeColorChanged: requestPaint()
        onWidthChanged: requestPaint()
        onHeightChanged: requestPaint()

        onPaint: {
            var ctx = getContext("2d")
            ctx.reset()
            ctx.fillStyle = strokeColor
            var size = Math.min(width, height) * 0.32
            var gap = Math.min(width, height) * 0.14
            var startX = (width - (size * 2 + gap)) / 2
            var startY = (height - (size * 2 + gap)) / 2
            for (var row = 0; row < 2; ++row) {
                for (var col = 0; col < 2; ++col) {
                    ctx.fillRect(startX + col * (size + gap),
                                 startY + row * (size + gap),
                                 size,
                                 size)
                }
            }
        }

        Component.onCompleted: requestPaint()
    }

    component ListGlyph: Canvas {
        property color strokeColor: SemanticTokens.textSecondary
        implicitWidth: 16
        implicitHeight: 16
        width: implicitWidth
        height: implicitHeight
        antialiasing: true
        renderTarget: Canvas.Image

        onStrokeColorChanged: requestPaint()
        onWidthChanged: requestPaint()
        onHeightChanged: requestPaint()

        onPaint: {
            var ctx = getContext("2d")
            ctx.reset()
            ctx.fillStyle = strokeColor
            var barHeight = Math.max(2, Math.floor(height * 0.14))
            var gap = Math.floor(height * 0.16)
            var startX = Math.floor(width * 0.12)
            var barWidth = Math.floor(width * 0.76)
            for (var i = 0; i < 3; ++i) {
                ctx.fillRect(startX,
                             Math.floor(height * 0.16) + i * (barHeight + gap),
                             barWidth,
                             barHeight)
            }
        }

        Component.onCompleted: requestPaint()
    }

    // Custom Library controls share pointer, keyboard and screen-reader activation.
    component LibraryButton: Rectangle {
        signal clicked()
        activeFocusOnTab: enabled
        Keys.onPressed: function(event) {
            if (![Qt.Key_Return, Qt.Key_Enter, Qt.Key_Space].includes(event.key)) return
            event.accepted = true
            if (!event.isAutoRepeat && enabled) clicked()
        }
        Accessible.onPressAction: if (enabled) clicked()
    }

    component HistoryActionButton: LibraryButton {
        id: actionButton

        property string textLabel: ""
        property url iconSource: ""
        property bool danger: false
        property bool iconOnly: false
        property bool compact: false
        property bool primary: false
        ToolTip.visible: (iconOnly || compact) && actionMouse.containsMouse
        ToolTip.text: textLabel
        property bool enabledButton: true
        enabled: enabledButton

        implicitHeight: 32
        implicitWidth: iconOnly || compact ? 32 : Math.max(64, label.implicitWidth + (icon.visible ? 40 : 20))
        Accessible.role: Accessible.Button
        Accessible.name: textLabel
        radius: SemanticTokens.radiusMedium
        color: {
            if (!enabledButton)
                return "transparent"
            if (primary) return actionMouse.pressed ? SemanticTokens.accentPressed : actionMouse.containsMouse ? SemanticTokens.accentHover : SemanticTokens.accentDefault
            if (actionMouse.pressed)
                return danger ? ComponentTokens.thumbnailCardErrorBackground : ComponentTokens.editorControl
            if (actionMouse.containsMouse)
                return danger ? ComponentTokens.thumbnailCardErrorBackground : ComponentTokens.editorControlHover
            return "transparent"
        }
        border.width: activeFocus ? 2 : 0
        border.color: danger ? ComponentTokens.editorDestructiveText : SemanticTokens.accentDefault
        opacity: enabledButton ? 1.0 : 0.42

        Behavior on color {
            ColorAnimation { duration: SemanticTokens.durationFast; easing.type: Easing.InOutCubic }
        }

        Row {
            anchors.centerIn: parent
            spacing: 8

            SvgIcon {
                id: icon
                visible: actionButton.iconSource.toString().length > 0
                source: actionButton.iconSource
                iconSize: ComponentTokens.iconSizeMenu
                color: actionButton.primary && actionButton.enabled ? SemanticTokens.textOnAccent : actionButton.danger ? ComponentTokens.editorDestructiveText : SemanticTokens.iconColor
            }

            Text {
                id: label
                objectName: "historyActionLabel"
                anchors.verticalCenter: parent.verticalCenter
                visible: !actionButton.iconOnly
                text: actionButton.compact ? "…" : actionButton.textLabel
                color: actionButton.primary && actionButton.enabled ? SemanticTokens.textOnAccent : actionButton.danger ? ComponentTokens.editorDestructiveText : SemanticTokens.textPrimary
                font.pixelSize: SemanticTokens.fontSizeBody
                font.family: SemanticTokens.fontFamily
                font.weight: SemanticTokens.fontWeightMedium
                elide: Text.ElideRight
            }
        }

        MouseArea {
            id: actionMouse
            anchors.fill: parent
            enabled: actionButton.enabledButton
            hoverEnabled: true
            cursorShape: actionButton.enabledButton ? CursorTokens.clickable : CursorTokens.defaultCursor
            onClicked: actionButton.clicked()
        }
    }

    component HistorySidebarButton: LibraryButton {
        id: sidebarButton

        property string textLabel: ""
        property string countLabel: ""
        property bool active: false

        border.width: activeFocus ? 2 : 0
        border.color: ComponentTokens.focusRingColor
        height: 34
        radius: SemanticTokens.radiusMedium
        // A tab (#248): read as "selected" instead of a 0/1 value.
        Accessible.role: Accessible.PageTab
        Accessible.name: countLabel !== "" ? textLabel + ", " + countLabel : textLabel
        Accessible.checkable: true
        Accessible.checked: active
        color: {
            if (sidebarMouse.pressed)
                return ComponentTokens.settingsSidebarActiveItem
            if (active)
                return ComponentTokens.settingsSidebarActiveItem
            if (sidebarMouse.containsMouse)
                return ComponentTokens.settingsSidebarHoverItem
            return "transparent"
        }

        Behavior on color {
            ColorAnimation { duration: SemanticTokens.durationFast; easing.type: Easing.InOutCubic }
        }

        Rectangle {
            anchors.left: parent.left
            anchors.leftMargin: 8
            anchors.verticalCenter: parent.verticalCenter
            width: 3
            height: 16
            radius: 1.5
            color: SemanticTokens.accentDefault
            opacity: sidebarButton.active ? 1.0 : 0.0

            Behavior on opacity {
                NumberAnimation { duration: SemanticTokens.durationFast; easing.type: Easing.InOutCubic }
            }
        }

        Text {
            id: countText
            anchors.right: parent.right
            anchors.rightMargin: SemanticTokens.spacing12
            anchors.verticalCenter: parent.verticalCenter
            text: sidebarButton.countLabel
            color: SemanticTokens.textTertiary
            font.pixelSize: SemanticTokens.fontSizeBody
            font.family: SemanticTokens.fontFamily
        }

        Text {
            anchors.left: parent.left
            anchors.leftMargin: 20
            anchors.right: countText.left
            anchors.rightMargin: 12
            anchors.verticalCenter: parent.verticalCenter
            text: sidebarButton.textLabel
            color: sidebarButton.active ? ComponentTokens.settingsSelectionInk : SemanticTokens.textSecondary
            font.pixelSize: SemanticTokens.fontSizeBody
            font.family: SemanticTokens.fontFamily
            font.weight: sidebarButton.active ? SemanticTokens.fontWeightMedium : SemanticTokens.fontWeightRegular
            elide: Text.ElideRight
        }

        MouseArea {
            id: sidebarMouse
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: CursorTokens.clickable
            onClicked: sidebarButton.clicked()
        }
    }

    component HistoryToggleButton: LibraryButton {
        id: toggleButton

        default property alias contentData: contentHolder.data

        property bool selected: false
        property bool enabledButton: true
        enabled: enabledButton

        implicitWidth: 38
        implicitHeight: 28
        radius: SemanticTokens.radiusSmall
        color: {
            if (!enabledButton)
                return "transparent"
            if (toggleMouse.pressed || selected)
                return ComponentTokens.editorSurface
            if (toggleMouse.containsMouse)
                return ComponentTokens.editorControlHover
            return "transparent"
        }
        border.width: activeFocus ? 2 : selected ? 1 : 0
        border.color: activeFocus ? ComponentTokens.focusRingColor : ComponentTokens.editorBorder
        opacity: enabledButton ? 1.0 : 0.42

        Behavior on color {
            ColorAnimation { duration: SemanticTokens.durationFast; easing.type: Easing.InOutCubic }
        }

        Item {
            id: contentHolder
            anchors.centerIn: parent
            width: 16
            height: 16
        }

        MouseArea {
            id: toggleMouse
            anchors.fill: parent
            enabled: toggleButton.enabledButton
            hoverEnabled: true
            cursorShape: toggleButton.enabledButton ? CursorTokens.clickable : CursorTokens.defaultCursor
            onClicked: toggleButton.clicked()
        }
    }

    component HistoryGridCard: Rectangle {
        id: gridCard

        property string entryKey: ""
        property url thumbnailUrl
        property string titleText: ""
        property string kindText: ""
        property string metaText: ""
        property string gridSummary: ""
        property string detailText: ""
        property string durationText: ""
        property bool selected: false

        signal selectedEntry(string entryKey)
        signal openRequested(string entryKey)
        signal contextMenuRequested(real globalX, real globalY, string entryKey)

        // One selected item at a time (#248): Qt exposes a ListItem on macOS
        // as static text without its selected state, so read it as a radio
        // button; press selects it like a click.
        Accessible.role: Accessible.RadioButton
        Accessible.name: titleText + ", " + kindText
        // Screenshot details already include time, resolution and size.
        readonly property string fullDetails: durationText.length > 0
            ? metaText + "\n" + detailText : detailText
        Accessible.description: fullDetails
        ToolTip.visible: gridMouse.containsMouse && fullDetails.length > 0
        ToolTip.text: fullDetails
        Accessible.checkable: true
        Accessible.checked: selected
        Accessible.onPressAction: gridCard.selectedEntry(gridCard.entryKey)

        objectName: "libraryCard_" + entryKey
        radius: SemanticTokens.radiusMedium
        // Selection is a light fill plus a heavier accent edge (#249), so it
        // does not rest on color alone.
        color: selected || gridMouse.pressed
            ? ComponentTokens.settingsSidebarActiveItem
            : gridMouse.containsMouse
                ? ComponentTokens.editorControlHover
                : ComponentTokens.settingsCard
        border.width: selected ? 2 : 1
        border.color: selected ? ComponentTokens.settingsSelectionInk : ComponentTokens.settingsDivider

        Behavior on color {
            ColorAnimation { duration: SemanticTokens.durationFast; easing.type: Easing.InOutCubic }
        }

        Behavior on border.color {
            ColorAnimation { duration: SemanticTokens.durationFast; easing.type: Easing.InOutCubic }
        }

        Rectangle {
            id: imageFrame
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: 10
            height: cardDetails.y - y - SemanticTokens.spacing12
            radius: SemanticTokens.radiusSmall
            color: ComponentTokens.editorCanvas
            clip: true

            Image {
                id: preview
                anchors.fill: parent
                anchors.margins: 1
                source: gridCard.thumbnailUrl
                fillMode: Image.PreserveAspectFit
                asynchronous: true
                cache: false
                smooth: true
            }

            Text {
                visible: preview.status === Image.Error || preview.status === Image.Null
                anchors.centerIn: parent
                width: parent.width - 24
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                text: qsTr("Preview unavailable")
                color: SemanticTokens.textSecondary
                font.pixelSize: SemanticTokens.fontSizeBody
                font.family: SemanticTokens.fontFamily
            }

            Rectangle {
                visible: gridCard.durationText.length > 0
                anchors.left: parent.left
                anchors.bottom: parent.bottom
                anchors.margins: SemanticTokens.spacing8
                color: Qt.rgba(0, 0, 0, 0.75)
                radius: SemanticTokens.radiusSmall
                width: durationLabel.width + SemanticTokens.spacing12
                height: durationLabel.height + SemanticTokens.spacing4
                Text {
                    id: durationLabel
                    anchors.centerIn: parent
                    text: gridCard.durationText
                    font.family: SemanticTokens.fontFamily
                    font.pixelSize: SemanticTokens.fontSizeCaption
                    color: "white"
                }
            }
        }

        Column {
            id: cardDetails
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.margins: 12
            spacing: 4

            Text {
                width: parent.width
                text: gridCard.titleText
                color: SemanticTokens.textPrimary
                font.pixelSize: SemanticTokens.fontSizeH3
                font.family: SemanticTokens.fontFamily
                font.weight: SemanticTokens.fontWeightSemiBold
                elide: Text.ElideRight
            }

            Text {
                width: parent.width
                text: gridCard.durationText && gridCard.detailText ? gridCard.detailText : gridCard.gridSummary
                textFormat: Text.PlainText
                color: SemanticTokens.textSecondary
                font.pixelSize: SemanticTokens.fontSizeBody
                font.family: SemanticTokens.fontFamily
                elide: Text.ElideRight
            }
        }

        MouseArea {
            id: gridMouse
            anchors.fill: parent
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            hoverEnabled: true
            cursorShape: CursorTokens.clickable

            onClicked: function(mouse) {
                gridCard.selectedEntry(gridCard.entryKey)
                if (mouse.button === Qt.RightButton) {
                    var point = gridCard.mapToGlobal(mouse.x, mouse.y)
                    gridCard.contextMenuRequested(point.x, point.y, gridCard.entryKey)
                }
            }

            onDoubleClicked: function(mouse) {
                if (mouse.button === Qt.LeftButton)
                    gridCard.openRequested(gridCard.entryKey)
            }
        }
    }

    component HistoryListRow: Rectangle {
        id: listRow

        property string entryKey: ""
        property url thumbnailUrl
        property string titleText: ""
        property string kindText: ""
        property string metaText: ""
        property string tooltipText: ""
        property bool selected: false

        signal selectedEntry(string entryKey)
        signal openRequested(string entryKey)
        signal contextMenuRequested(real globalX, real globalY, string entryKey)

        // One selected item at a time (#248): Qt exposes a ListItem on macOS
        // as static text without its selected state, so read it as a radio
        // button; press selects it like a click.
        Accessible.role: Accessible.RadioButton
        Accessible.name: titleText + ", " + kindText
        Accessible.description: metaText
        Accessible.checkable: true
        Accessible.checked: selected
        Accessible.onPressAction: listRow.selectedEntry(listRow.entryKey)

        objectName: "libraryRow_" + entryKey
        radius: SemanticTokens.radiusMedium
        color: selected || listMouse.pressed
            ? ComponentTokens.settingsSidebarActiveItem
            : listMouse.containsMouse
                ? ComponentTokens.editorControlHover
                : ComponentTokens.settingsCard
        border.width: selected ? 2 : 1
        border.color: selected ? ComponentTokens.settingsSelectionInk : ComponentTokens.settingsDivider

        ToolTip.visible: listMouse.containsMouse && tooltipText !== ""
        ToolTip.text: tooltipText

        Behavior on color {
            ColorAnimation { duration: SemanticTokens.durationFast; easing.type: Easing.InOutCubic }
        }

        Behavior on border.color {
            ColorAnimation { duration: SemanticTokens.durationFast; easing.type: Easing.InOutCubic }
        }

        Row {
            anchors.fill: parent
            anchors.margins: 10
            spacing: 14

            Rectangle {
                width: 128
                height: parent.height
                radius: SemanticTokens.radiusSmall
                color: ComponentTokens.editorCanvas
                clip: true

                Image {
                    id: listPreview
                    anchors.fill: parent
                    anchors.margins: 1
                    source: listRow.thumbnailUrl
                    fillMode: Image.PreserveAspectFit
                    asynchronous: true
                    cache: false
                    smooth: true
                }
            }

            Column {
                anchors.verticalCenter: parent.verticalCenter
                width: parent.width - 142
                spacing: 6

                Row {
                    width: parent.width
                    spacing: 8

                    Text {
                        width: Math.min(implicitWidth, parent.width - listKind.width - parent.spacing)
                        anchors.verticalCenter: parent.verticalCenter
                        text: listRow.titleText
                        color: SemanticTokens.textPrimary
                        font.pixelSize: SemanticTokens.fontSizeH3
                        font.family: SemanticTokens.fontFamily
                        font.weight: SemanticTokens.fontWeightSemiBold
                        elide: Text.ElideRight
                    }

                    KindChip {
                        id: listKind
                        anchors.verticalCenter: parent.verticalCenter
                        text: listRow.kindText
                    }
                }

                Text {
                    width: parent.width
                    text: listRow.metaText
                    color: SemanticTokens.textSecondary
                    font.pixelSize: SemanticTokens.fontSizeBody
                    font.family: SemanticTokens.fontFamily
                    elide: Text.ElideRight
                }

                Text {
                    width: parent.width
                    visible: text !== ""
                    text: listRow.tooltipText.split("\n")[0]
                    color: SemanticTokens.textTertiary
                    font.pixelSize: SemanticTokens.fontSizeCaption
                    font.family: SemanticTokens.fontFamily
                    elide: Text.ElideRight
                }
            }
        }

        MouseArea {
            id: listMouse
            anchors.fill: parent
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            hoverEnabled: true
            cursorShape: CursorTokens.clickable

            onClicked: function(mouse) {
                listRow.selectedEntry(listRow.entryKey)
                if (mouse.button === Qt.RightButton) {
                    var point = listRow.mapToGlobal(mouse.x, mouse.y)
                    listRow.contextMenuRequested(point.x, point.y, listRow.entryKey)
                }
            }

            onDoubleClicked: function(mouse) {
                if (mouse.button === Qt.LeftButton)
                    listRow.openRequested(listRow.entryKey)
            }
        }
    }

    // "Screenshot" or "Editable project": what the row is, in words.
    component KindChip: Rectangle {
        property alias text: chipText.text
        implicitWidth: chipText.implicitWidth + 12
        implicitHeight: chipText.implicitHeight + 4
        width: implicitWidth
        height: implicitHeight
        radius: SemanticTokens.radiusSmall
        color: ComponentTokens.editorControl
        border.width: 1
        border.color: ComponentTokens.editorBorder

        Text {
            id: chipText
            anchors.centerIn: parent
            color: SemanticTokens.textSecondary
            font.pixelSize: SemanticTokens.fontSizeCaption
            font.family: SemanticTokens.fontFamily
            font.weight: SemanticTokens.fontWeightMedium
        }
    }

    component EmptyState: Item {
        id: empty
        property string actionText: ""
        signal triggered()
        property string title: ""
        property string message: ""

        Column {
            anchors.centerIn: parent
            width: Math.min(parent.width - 48, 380)
            spacing: 10

            Text {
                width: parent.width
                text: empty.title
                color: SemanticTokens.textPrimary
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                font.pixelSize: SemanticTokens.fontSizeH1
                font.family: SemanticTokens.fontFamily
                font.weight: SemanticTokens.fontWeightSemiBold
            }

            Text {
                width: parent.width
                text: empty.message
                color: SemanticTokens.textSecondary
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                font.pixelSize: SemanticTokens.fontSizeBody
                font.family: SemanticTokens.fontFamily
            }
            DialogButton {
                objectName: "libraryEmptyAction"
                anchors.horizontalCenter: parent.horizontalCenter
                visible: empty.actionText.length > 0
                text: empty.actionText
                style: "primary"
                width: Math.min(parent.width, implicitWidth)
                onClicked: empty.triggered()
            }
        }
    }

    Component {
        id: emptyResultsComponent

        EmptyState {
            objectName: "libraryEmpty"
            readonly property bool projects: root.currentSource === root.sourceRecordings
            readonly property bool filtered: root.hasAnything || (root.modelObject && root.modelObject.activeFilter !== 0)
            actionText: projects && root.recordingSupported
                ? qsTranslate("MainApplication", "Settings") + " › " + qsTranslate("MainApplication", "Recording")
                : filtered || projects ? qsTr("All Captures") : qsTranslate("MainApplication", "Region Capture")
            onTriggered: {
                if (projects && root.recordingSupported)
                    root.recordingSettingsRequested()
                else if (filtered || projects) {
                    root.forceActiveFocus()
                    root.showSection(root.sourceAll)
                } else {
                    root.captureBlocked = false
                    root.captureRequested()
                }
            }
            anchors.fill: parent
            title: root.currentSource === root.sourceRecordings
                ? qsTr("No editable projects")
                : !root.hasAnything
                    ? qsTr("Nothing here yet")
                    : qsTr("No results")
            message: root.captureBlocked && !projects && !filtered
                ? qsTr("Could not start capture. Try again.")
                : projects && (!root.recordingSupported || (root.recordings && root.recordings.keepProjects))
                ? qsTr("Try a different section or smart folder.")
                : projects ? qsTr("Turn on Keep editable projects in Settings > Recording to edit recordings again after saving.")
                : !root.hasAnything
                    ? qsTr("Screenshots you capture in SnapTray, and recordings you keep as editable projects, will appear here.")
                    : qsTr("Try a different section or smart folder.")
        }
    }

    // Group only the presentation. Source rows, commands and selection keep
    // using the LibraryModel key, independent of the visible column count.
    Component {
        id: groupedResults
        ListView {
            id: resultsList
            objectName: root.listMode ? "libraryListView" : "libraryGrid"
            anchors.fill: parent
            clip: true
            keyNavigationEnabled: false
            boundsBehavior: Flickable.StopAtBounds
            Accessible.role: Accessible.List
            Accessible.name: root.currentTitle
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

            readonly property int gap: 16
            readonly property real usableWidth: Math.max(0, width - SemanticTokens.spacing12)
            readonly property int columns: root.listMode ? 1 : Math.max(1, Math.floor((usableWidth + gap) / 236))
            readonly property real cellWidth: (usableWidth + gap) / columns - gap
            readonly property real cellHeight: root.listMode ? root.listRowHeight : Math.round(cellWidth * 10 / 16) + 66
            spacing: root.listMode ? SemanticTokens.spacing8 : 20
            model: {
                void root.layoutEpoch
                return root.library ? root.library.layoutRows(columns) : []
            }
            function lineFor(index) {
                let lo = 0, hi = count - 1
                while (lo <= hi) {
                    const mid = Math.floor((lo + hi) / 2)
                    const line = model[mid]
                    if (!line) return -1
                    if (index < line.first) hi = mid - 1
                    else if (index >= line.first + line.length) lo = mid + 1
                    else return mid
                }
                return -1
            }
            currentIndex: lineFor(root.selectedIndex)
            // Once the user scrolls away from the selection, reflow the same
            // first visible item. Keyboard navigation takes precedence again.
            property string scrollKey: ""
            property real scrollOffset: 0
            onMovementEnded: {
                let line = indexAt(1, contentY)
                if (line < 0) line = indexAt(1, contentY + spacing)
                const visibleRow = itemAtIndex(line)
                if (!visibleRow) return
                scrollKey = root.library.keyAt(model[line].first)
                scrollOffset = visibleRow.y - contentY
            }
            function restorePosition() {
                if (!root.library || !count) return
                const line = lineFor(root.library.indexOfKey(scrollKey))
                if (line < 0) {
                    root.revealSelection()
                    return
                }
                positionViewAtIndex(line, ListView.Beginning)
                const visibleRow = itemAtIndex(line)
                if (visibleRow)
                    contentY = Math.max(originY, Math.min(originY + contentHeight - height,
                                                          visibleRow.y - scrollOffset))
            }
            onModelChanged: Qt.callLater(restorePosition)
            onWidthChanged: Qt.callLater(restorePosition)
            delegate: Column {
                id: visualRow
                required property var modelData
                width: resultsList.usableWidth
                spacing: SemanticTokens.spacing8
                function cardAt(index) { return cells.itemAt(index - modelData.first) }
                Text {
                    visible: text.length > 0
                    text: visualRow.modelData.heading
                    width: parent.width
                    color: SemanticTokens.textPrimary
                    font.pixelSize: SemanticTokens.fontSizeH3
                    font.weight: Font.DemiBold
                    font.family: SemanticTokens.fontFamily
                    Accessible.role: Accessible.Heading
                    wrapMode: Text.Wrap
                }
                Row {
                    spacing: resultsList.gap
                    Repeater {
                        id: cells
                        model: visualRow.modelData.length
                        delegate: Item {
                            id: cell
                            required property int index
                            readonly property int sourceIndex: visualRow.modelData.first + index
                            width: resultsList.cellWidth
                            height: resultsList.cellHeight
                            function field(name) {
                                return root.libraryRole(sourceIndex, name) ?? ""
                            }
                            readonly property string key: field("key")
                            readonly property string detail: root.detailFor(sourceIndex)
                            function select() {
                                root.selectKey(key)
                                root.forceActiveFocus(Qt.MouseFocusReason)
                            }
                            Loader {
                                anchors.fill: parent
                                sourceComponent: root.listMode ? lineComponent : cardComponent
                            }
                            Component {
                                id: cardComponent
                                HistoryGridCard {
                                    entryKey: cell.key
                                    thumbnailUrl: cell.field("thumbnailUrl")
                                    titleText: cell.field("title")
                                    kindText: cell.field("kindLabel")
                                    metaText: cell.field("metaText")
                                    gridSummary: cell.field("gridSummary")
                                    durationText: cell.field("durationText")
                                    detailText: cell.detail
                                    selected: root.selectedKey === cell.key
                                    onSelectedEntry: cell.select()
                                    onOpenRequested: { cell.select(); root.openSelected() }
                                    onContextMenuRequested: (x, y, key) => root.openContextMenu(x, y, key)
                                }
                            }
                            Component {
                                id: lineComponent
                                HistoryListRow {
                                    entryKey: cell.key
                                    thumbnailUrl: cell.field("thumbnailUrl")
                                    titleText: cell.field("title")
                                    kindText: cell.field("kindLabel")
                                    metaText: cell.field("metaText")
                                    tooltipText: cell.detail
                                    selected: root.selectedKey === cell.key
                                    onSelectedEntry: cell.select()
                                    onOpenRequested: { cell.select(); root.openSelected() }
                                    onContextMenuRequested: (x, y, key) => root.openContextMenu(x, y, key)
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    Rectangle {
        anchors.fill: parent
        color: ComponentTokens.settingsWorkspace
    }

    Rectangle {
        id: topBar
        objectName: "libraryHeader"
        width: parent.width
        height: root.narrow ? 104 : 60
        color: ComponentTokens.settingsCard

        Row {
            x: SemanticTokens.spacing16
            y: SemanticTokens.spacing12
            spacing: SemanticTokens.spacing8
            Text {
                objectName: "libraryTitle"
                width: Math.min(implicitWidth, 160)
                elide: Text.ElideRight
                text: root.currentSource === root.sourceAll ? qsTr("Library") : root.currentTitle
                font.family: SemanticTokens.fontFamily
                font.pixelSize: SemanticTokens.fontSizeH2
                font.weight: Font.Bold
                color: SemanticTokens.textPrimary
                anchors.verticalCenter: parent.verticalCenter
            }
            HistoryActionButton {
                objectName: "libraryCapture"
                textLabel: qsTranslate("MainApplication", "Region Capture")
                iconSource: "qrc:/icons/icons/plus.svg"
                iconOnly: true
                onClicked: { root.captureBlocked = false; root.captureRequested() }
            }
            HistoryActionButton {
                visible: root.currentSource !== root.sourceRecordings
                iconOnly: true
                iconSource: "qrc:/icons/icons/image.svg"
                textLabel: qsTr("Open History Folder")
                onClicked: if (root.backend) root.backend.openHistoryFolder()
            }
        }
        Rectangle {
            id: tabSurface
            anchors.horizontalCenter: parent.horizontalCenter
            y: root.narrow ? 56 : 10
            width: Math.min(root.width - 32, 456)
            height: 40
            radius: SemanticTokens.radiusMedium
            color: ComponentTokens.settingsSidebarBg
            visible: root.recordingSupported || (root.library && root.library.recordingCount > 0)
            Row {
                id: sectionRow
                objectName: "librarySectionRow"
                anchors.fill: parent
                anchors.margins: 3
                spacing: SemanticTokens.spacing4
                Accessible.role: Accessible.PageTabList
                Repeater {
                    model: root.sections
                    delegate: HistorySidebarButton {
                        required property var modelData
                        objectName: "librarySection_" + modelData.key
                        width: (sectionRow.width - sectionRow.spacing * 2) / 3
                        textLabel: modelData.text
                        countLabel: !root.library ? "0"
                            : String(modelData.source === root.sourceAll ? root.library.allCount
                                : modelData.source === root.sourceScreenshots ? root.library.screenshotCount
                                : root.library.recordingCount)
                        active: root.currentSource === modelData.source
                        onClicked: root.showSection(modelData.source)
                    }
                }
            }
        }
        Row {
            id: headerControls
            anchors.right: parent.right
            anchors.rightMargin: SemanticTokens.spacing16
            y: SemanticTokens.spacing12
            spacing: SemanticTokens.spacing8
            ComboBox {
                id: sortCombo
                objectName: "librarySort"
                width: root.narrow ? 136 : 148
                height: 32
                model: root.sortOptions
                currentIndex: root.modelObject ? root.modelObject.sortOrder : 0
                textRole: "text"
                Accessible.name: qsTr("Sort") + ", " + displayText

                onActivated: function(index) {
                    if (root.modelObject)
                        root.modelObject.sortOrder = root.sortOptions[index].value
                }

                background: Rectangle {
                    radius: SemanticTokens.radiusMedium
                    color: ComponentTokens.editorControl
                    border.width: sortCombo.activeFocus ? 2 : 1
                    border.color: sortCombo.activeFocus ? ComponentTokens.inputBorderFocus : ComponentTokens.editorBorder
                }

                contentItem: Text {
                    leftPadding: 12
                    rightPadding: 26
                    text: sortCombo.displayText
                    color: SemanticTokens.textPrimary
                    font.pixelSize: SemanticTokens.fontSizeBody
                    font.family: SemanticTokens.fontFamily
                    font.weight: SemanticTokens.fontWeightMedium
                    verticalAlignment: Text.AlignVCenter
                    elide: Text.ElideRight
                }

                indicator: ToolbarChevron {
                    x: sortCombo.width - width - 10
                    anchors.verticalCenter: parent.verticalCenter
                    strokeColor: SemanticTokens.textSecondary
                }

                popup: Popup {
                    y: sortCombo.height + 6
                    width: sortCombo.width
                    padding: 6

                    background: Rectangle {
                        radius: SemanticTokens.radiusMedium
                        color: ComponentTokens.editorSurface
                        border.width: 1
                        border.color: ComponentTokens.editorBorder
                    }

                    contentItem: ListView {
                        implicitHeight: contentHeight
                        model: sortCombo.popup.visible ? sortCombo.delegateModel : null
                        clip: true
                    }
                }

                delegate: ItemDelegate {
                    id: sortOption
                    required property var modelData
                    required property int index
                    width: ListView.view ? ListView.view.width : sortCombo.width
                    height: 36
                    highlighted: sortCombo.highlightedIndex === index

                    contentItem: Text {
                        text: sortOption.modelData.text
                        color: SemanticTokens.textPrimary
                        font.pixelSize: SemanticTokens.fontSizeBody
                        font.family: SemanticTokens.fontFamily
                        verticalAlignment: Text.AlignVCenter
                        leftPadding: 10
                    }

                    background: Rectangle {
                        radius: SemanticTokens.radiusSmall
                        color: sortOption.highlighted ? ComponentTokens.editorControlHover : "transparent"
                    }
                }
            }

            Rectangle {
                width: 76
                height: 32
                radius: SemanticTokens.radiusMedium
                color: ComponentTokens.editorControl
                border.width: 1
                border.color: ComponentTokens.editorBorder

                Row {
                    anchors.fill: parent
                    anchors.margins: 2
                    spacing: 0

                    HistoryToggleButton {
                        width: parent.width / 2
                        height: parent.height
                        selected: !root.listMode
                        Accessible.role: Accessible.RadioButton
                        Accessible.name: qsTr("Grid view")
                        Accessible.checkable: true
                        Accessible.checked: !root.listMode
                        onClicked: root.listMode = false

                        GridGlyph {
                            anchors.centerIn: parent
                            strokeColor: root.listMode ? SemanticTokens.textSecondary : SemanticTokens.textPrimary
                        }
                    }

                    HistoryToggleButton {
                        width: parent.width / 2
                        height: parent.height
                        selected: root.listMode
                        Accessible.role: Accessible.RadioButton
                        Accessible.name: qsTr("List view")
                        Accessible.checkable: true
                        Accessible.checked: root.listMode
                        onClicked: root.listMode = true

                        ListGlyph {
                            anchors.centerIn: parent
                            strokeColor: root.listMode ? SemanticTokens.textPrimary : SemanticTokens.textSecondary
                        }
                    }
                }
            }
            HistoryToggleButton {
                id: panelButton
                objectName: "libraryInspectorToggle"
                width: 32
                height: 32
                visible: root.hasVisibleResults
                selected: inspector.visible
                Accessible.name: qsTr("Details")
                Accessible.role: Accessible.CheckBox
                Accessible.checked: selected
                Accessible.checkable: true
                onClicked: {
                    if (root.width < 820) quickPreview.open()
                    else if (root.wide) root.inspectorWanted = !root.inspectorWanted
                    else root.overlayOpen = !root.overlayOpen
                }
                SvgIcon {
                    anchors.centerIn: parent
                    source: "qrc:/icons/icons/panel-right.svg"
                    iconSize: 17
                    color: panelButton.selected ? ComponentTokens.settingsSelectionInk : SemanticTokens.iconColor
                }
            }
        }
        Rectangle { width: parent.width; height: 1; anchors.bottom: parent.bottom; color: ComponentTokens.settingsDivider }
    }

    Column {
        id: notices
        anchors.top: topBar.bottom
        width: parent.width
        spacing: 0
        Text {
            objectName: "libraryRecoveryStatus"
            width: parent.width
            visible: text.length > 0
            padding: SemanticTokens.spacing8
            text: root.recordings?.checkingSource
                ? qsTranslate("SnapTray::RecordingRecoveryViewModel", "Checking recording…")
                : root.recordings?.recoveryError ?? ""
            color: root.recordings?.checkingSource ? SemanticTokens.textPrimary : SemanticTokens.textError
            wrapMode: Text.Wrap
            Accessible.role: Accessible.AlertMessage
        }
        Item {
            visible: root.currentSource === root.sourceScreenshots || !tabSurface.visible
            width: parent.width
            height: 44
            ComboBox {
                id: narrowFilter
                objectName: "libraryNarrowFilter"
                x: SemanticTokens.spacing16
                anchors.verticalCenter: parent.verticalCenter
                width: 192
                height: 32
                model: [{ text: qsTr("All Screenshots"), filterValue: 0 }].concat(root.smartFolders)
                textRole: "text"
                currentIndex: root.modelObject ? root.modelObject.activeFilter : 0
                // Label and current choice (#238); the shown text is a custom contentItem.
                Accessible.name: qsTr("Smart Folders") + ", " + displayText

                onActivated: function(index) {
                    var value = model[index].filterValue
                    if (value === 0)
                        root.showSection(root.sourceScreenshots)
                    else
                        root.showSmartFolder(value)
                }

                background: Rectangle {
                    radius: SemanticTokens.radiusMedium
                    color: ComponentTokens.editorControl
                    border.width: narrowFilter.activeFocus ? 2 : 1
                    border.color: narrowFilter.activeFocus ? ComponentTokens.inputBorderFocus : ComponentTokens.editorBorder
                }

                contentItem: Text {
                    leftPadding: 12
                    rightPadding: 26
                    text: narrowFilter.displayText
                    color: SemanticTokens.textPrimary
                    font.pixelSize: SemanticTokens.fontSizeBody
                    font.family: SemanticTokens.fontFamily
                    font.weight: SemanticTokens.fontWeightMedium
                    verticalAlignment: Text.AlignVCenter
                    elide: Text.ElideRight
                }

                indicator: ToolbarChevron {
                    x: narrowFilter.width - width - 10
                    anchors.verticalCenter: parent.verticalCenter
                    strokeColor: SemanticTokens.textSecondary
                }
            }
        }
        Text {
            visible: root.captureBlocked
            width: parent.width
            padding: SemanticTokens.spacing8
            text: qsTr("Could not start capture. Try again.")
            color: SemanticTokens.textError
            wrapMode: Text.Wrap
        }
        // Projects keep the unmasked recording; say so where they are.
        Item {
            id: projectNote
            objectName: "libraryProjectNote"
            visible: root.showProjectNote && !root.confirming
            width: parent.width - 32
            x: 16
            height: projectNoteText.implicitHeight + 12

            Text {
                id: projectNoteText
                anchors.verticalCenter: parent.verticalCenter
                objectName: "libraryProjectNoteText"
                width: parent.width
                wrapMode: Text.WordWrap
                text: {
                    var parts = [qsTr("Projects keep the full recording, including anything you blurred or cropped out.")]
                    if (root.cleanupDays > 0)
                        parts.push(qsTr("Cleanup threshold: %1 days").arg(root.cleanupDays))
                    if (root.recordings && !root.recordings.keepProjects)
                        parts.push(qsTr("Keeping new projects is off."))
                    return parts.join("  ·  ")
                }
                color: SemanticTokens.textSecondary
                font.pixelSize: SemanticTokens.fontSizeCaption
                font.family: SemanticTokens.fontFamily
            }
        }
        // Delete asks first and says what goes and what stays.
        Rectangle {
            id: confirmStrip
            objectName: "libraryConfirmStrip"
            readonly property int confirmKind: root.confirming && root.library
                ? root.library.kindAt(root.library.indexOfKey(root.confirmKey)) : -1
            visible: root.confirming
            width: parent.width - 32
            x: 16
            height: visible ? Math.max(confirmText.implicitHeight, 34) + 20 : 0
            radius: SemanticTokens.radiusMedium
            color: ComponentTokens.thumbnailCardErrorBackground
            border.width: 1
            border.color: ComponentTokens.editorDestructiveText
            Accessible.role: Accessible.AlertMessage
            Accessible.name: confirmText.text

            Text {
                id: confirmText
                objectName: "libraryConfirmText"
                anchors.left: parent.left
                anchors.right: confirmButtons.left
                anchors.margins: 10
                anchors.verticalCenter: parent.verticalCenter
                wrapMode: Text.WordWrap
                text: confirmStrip.confirmKind === root.kindRecording
                    ? (root.selectedSavedExists
                            ? qsTr("Delete this editable project? Its full recording and edits are removed. The file you saved from it stays.")
                            : qsTr("Delete this editable project? Its full recording and edits are removed."))
                    : qsTr("Delete this screenshot from the Library? Files you saved from it stay.")
                color: SemanticTokens.textPrimary
                font.pixelSize: SemanticTokens.fontSizeBody
                font.family: SemanticTokens.fontFamily
            }

            Row {
                id: confirmButtons
                anchors.right: parent.right
                anchors.rightMargin: 10
                anchors.verticalCenter: parent.verticalCenter
                spacing: 8

                HistoryActionButton {
                    id: confirmDeleteButton
                    objectName: "libraryConfirmDelete"
                    textLabel: qsTr("Delete")
                    danger: true
                    Keys.onTabPressed: event => {
                        event.accepted = event.modifiers === Qt.NoModifier
                        if (event.accepted) confirmCancelButton.forceActiveFocus(Qt.TabFocusReason)
                    }
                    Keys.onEscapePressed: root.cancelDelete()
                    onClicked: root.confirmDelete()
                }

                HistoryActionButton {
                    id: confirmCancelButton
                    objectName: "libraryConfirmCancel"
                    textLabel: qsTr("Cancel")
                    // macOS can restrict the native Tab chain to text fields.
                    // Accept both forms of reverse traversal within this pair.
                    Keys.onTabPressed: event => {
                        event.accepted = event.modifiers === Qt.ShiftModifier
                        if (event.accepted) confirmDeleteButton.forceActiveFocus(Qt.BacktabFocusReason)
                    }
                    Keys.onBacktabPressed: event => {
                        event.accepted = !(event.modifiers & ~Qt.ShiftModifier)
                        if (event.accepted) confirmDeleteButton.forceActiveFocus(Qt.BacktabFocusReason)
                    }
                    Keys.onEscapePressed: root.cancelDelete()
                    onClicked: root.cancelDelete()
                }
            }
        }
    }

    Item {
        id: workspace
        anchors.top: notices.bottom
        anchors.bottom: parent.bottom
        width: parent.width

        Loader {
            id: results
            x: SemanticTokens.spacing16
            y: SemanticTokens.spacing12
            width: Math.max(0, parent.width - 2 * x - (root.docked ? inspector.width : 0))
            height: Math.max(0, parent.height - y - (root.docked ? 0 : commandBar.height))
            sourceComponent: !root.library ? null : !root.hasVisibleResults ? emptyResultsComponent : groupedResults
            onLoaded: Qt.callLater(root.revealSelection)
        }

        Rectangle {
            visible: root.overlayOpen
            anchors.fill: parent
            color: "#33000000"
            MouseArea { anchors.fill: parent; onClicked: root.closeInspector() }
        }

        Rectangle {
            id: inspector
            objectName: "libraryInspector"
            onVisibleChanged: if (!visible && activeFocus) root.forceActiveFocus()
            anchors.right: parent.right
            width: Math.max(300, Math.min(380, Math.round(root.width * 0.30)))
            height: parent.height
            visible: root.hasVisibleResults && (root.docked || root.overlayOpen)
            color: ComponentTokens.settingsSidebarBg
            MouseArea { anchors.fill: parent }
            Rectangle { width: 1; height: parent.height; color: ComponentTokens.settingsDivider }
            Flickable {
                anchors.fill: parent
                anchors.bottomMargin: commandBar.height
                clip: true
                contentHeight: inspectorBody.implicitHeight
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar {}
                Column {
                    id: inspectorBody
                    padding: 20
                    width: parent.width
                    spacing: SemanticTokens.spacing12
                    Row {
                        spacing: SemanticTokens.spacing8
                        Text {
                            width: inspectorBody.width - 80
                            anchors.verticalCenter: parent.verticalCenter
                            text: root.libraryRole(root.selectedIndex, "kindLabel") || ""
                            color: SemanticTokens.textPrimary
                            font.pixelSize: SemanticTokens.fontSizeH2
                            font.weight: Font.DemiBold
                            font.family: SemanticTokens.fontFamily
                        }
                        HistoryActionButton {
                            iconOnly: true
                            textLabel: qsTr("Close")
                            iconSource: "qrc:/icons/icons/close.svg"
                            onClicked: root.closeInspector()
                        }
                    }
                    Rectangle {
                        width: parent.width - 40
                        height: width * 10 / 16
                        radius: SemanticTokens.radiusMedium
                        color: ComponentTokens.settingsWorkspace
                        Image {
                            id: detailImage
                            objectName: "libraryInspectorImage"
                            anchors.fill: parent
                            source: root.libraryRole(root.selectedIndex, "thumbnailUrl") || ""
                            asynchronous: true
                            cache: false
                            fillMode: Image.PreserveAspectFit
                        }
                        Text {
                            anchors.centerIn: parent
                            visible: detailImage.status === Image.Null || detailImage.status === Image.Error
                            text: qsTr("Preview unavailable")
                            color: SemanticTokens.textSecondary
                        }
                    }
                    Text {
                        width: parent.width - 40
                        text: root.libraryRole(root.selectedIndex, "title") || ""
                        textFormat: Text.PlainText
                        color: SemanticTokens.textPrimary
                        font.pixelSize: SemanticTokens.fontSizeH3
                        font.weight: Font.DemiBold
                        font.family: SemanticTokens.fontFamily
                        wrapMode: Text.Wrap
                    }
                    Repeater {
                        model: root.detailRows()
                        delegate: Column {
                            id: detailRow
                            required property var modelData
                            width: inspectorBody.width - 40
                            spacing: SemanticTokens.spacing4
                            Rectangle { width: parent.width; height: 1; color: ComponentTokens.settingsDivider }
                            Text {
                                text: detailRow.modelData.label
                                color: SemanticTokens.textSecondary
                                font.family: SemanticTokens.fontFamily
                                font.pixelSize: SemanticTokens.fontSizeCaption
                            }
                            Text {
                                width: parent.width
                                text: detailRow.modelData.value || "—"
                                textFormat: Text.PlainText
                                color: SemanticTokens.textPrimary
                                font.family: SemanticTokens.fontFamily
                                font.pixelSize: SemanticTokens.fontSizeBody
                                wrapMode: Text.Wrap
                            }
                        }
                    }
                }
            }
        }

        Rectangle {
            id: commandBar
            objectName: "libraryCommandBar"
            visible: root.hasVisibleResults && !root.confirming
            anchors.bottom: parent.bottom
            anchors.right: parent.right
            width: inspector.visible ? inspector.width : parent.width
            height: visible ? commands.implicitHeight + 24 : 0
            color: inspector.visible ? ComponentTokens.settingsSidebarBg : ComponentTokens.settingsCard
            Rectangle { width: parent.width; height: 1; color: ComponentTokens.settingsDivider }

            Flow {
                id: commands
                x: SemanticTokens.spacing8
                y: SemanticTokens.spacing12
                width: parent.width - 2 * x
                spacing: SemanticTokens.spacing4
                readonly property var actions: root.selectedKind === root.kindRecording
                    ? root.recordingActions : root.screenshotActions
                readonly property int primaryCount: root.selectedKind === root.kindRecording ? 2 : 3

                Text {
                    objectName: "librarySelectionLabel"
                    visible: !inspector.visible && root.width > 820
                    height: 32
                    verticalAlignment: Text.AlignVCenter
                    text: root.selectedKind === root.kindRecording ? qsTr("Editable project selected")
                        : root.selectedKind === root.kindScreenshot ? qsTr("Screenshot selected") : qsTr("Nothing selected")
                    color: SemanticTokens.textSecondary
                }
                Repeater {
                    model: commands.actions.slice(0, commands.primaryCount)
                    delegate: HistoryActionButton {
                        required property var modelData
                        objectName: "libraryAction_" + modelData.id
                        primary: modelData.id === "edit" || modelData.id === "open"
                        textLabel: modelData.text
                        iconSource: modelData.icon
                        enabledButton: root.actionEnabled(modelData.id)
                        onClicked: root.triggerAction(modelData.id)
                    }
                }
                HistoryActionButton {
                    id: more
                    objectName: "libraryMore"
                    textLabel: qsTranslate("FloatingToolbar", "More")
                    compact: inspector.visible
                    visible: root.selectedIndex >= 0
                    enabledButton: root.selectedIndex >= 0
                    onClicked: {
                        contextMenu.model = root.menuModel(commands.actions.slice(commands.primaryCount))
                        contextMenu.anchorPoint = more.mapToItem(root, 0, height)
                        contextMenu.open()
                    }
                }
                HistoryActionButton {
                    objectName: "libraryDetails"
                    iconOnly: inspector.visible
                    iconSource: inspector.visible ? "qrc:/icons/icons/zoom-in.svg" : ""
                    textLabel: qsTranslate("SnapTray::DeviceSyncController", "Preview")
                    enabledButton: root.selectedIndex >= 0
                    onClicked: quickPreview.open()
                }
                Text {
                    visible: root.resultOnly
                    width: commands.width
                    text: qsTr("Screenshots with the background removed cannot be edited.")
                    color: SemanticTokens.textSecondary
                    font.family: SemanticTokens.fontFamily
                    font.pixelSize: SemanticTokens.fontSizeCaption
                    wrapMode: Text.WordWrap
                }
            }
        }
    }


    // Use the existing local thumbnail. Opening a preview never launches the
    // editor, touches a saved export, or starts video playback.
    Popup {
        id: quickPreview
        objectName: "libraryQuickPreview"
        anchors.centerIn: parent
        width: parent.width - 2 * SemanticTokens.spacing16
        height: parent.height - 2 * SemanticTokens.spacing16
        padding: SemanticTokens.spacing16
        focus: true
        modal: true
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        function selectedRole(role) {
            if (!visible || !root.library) return ""
            // The row may change data without a change of selection.
            void root.library.revision
            return root.libraryRole(root.selectedIndex, role) || ""
        }
        onOpened: previewContent.forceActiveFocus()
        onClosed: root.forceActiveFocus()
        background: Rectangle {
            radius: SemanticTokens.radiusMedium
            color: ComponentTokens.editorSurface
            border.color: ComponentTokens.editorBorder
        }
        contentItem: Item {
            id: previewContent
            focus: true
            Keys.onPressed: function(event) {
                if (event.modifiers & ~Qt.KeypadModifier) return
                if (event.key === Qt.Key_Space) {
                    if (!event.isAutoRepeat) quickPreview.close()
                    event.accepted = true
                } else if (root.navigateResults(event.key)) {
                    event.accepted = true
                }
            }
            Text {
                id: previewTitle
                anchors.left: parent.left
                anchors.right: closePreview.left
                anchors.rightMargin: SemanticTokens.spacing8
                anchors.top: parent.top
                text: quickPreview.selectedRole("title")
                textFormat: Text.PlainText
                elide: Text.ElideMiddle
                color: SemanticTokens.textPrimary
                font.pixelSize: SemanticTokens.fontSizeBody
                font.weight: Font.Medium
            }
            Text {
                anchors.left: previewTitle.left
                anchors.right: previewTitle.right
                anchors.top: previewTitle.bottom
                anchors.topMargin: SemanticTokens.spacing4
                text: quickPreview.selectedRole("kindLabel") + " · " + quickPreview.selectedRole("metaText")
                textFormat: Text.PlainText
                elide: Text.ElideRight
                color: SemanticTokens.textSecondary
                font.pixelSize: SemanticTokens.fontSizeCaption
                font.family: SemanticTokens.fontFamily
            }
            DialogButton {
                id: closePreview
                anchors.right: parent.right
                text: qsTr("Close")
                onClicked: quickPreview.close()
            }
            Image {
                id: previewImage
                objectName: "libraryPreviewImage"
                anchors.top: closePreview.bottom
                anchors.topMargin: SemanticTokens.spacing8
                anchors.bottom: previewDetails.top
                anchors.bottomMargin: SemanticTokens.spacing8
                width: parent.width
                source: quickPreview.selectedRole("thumbnailUrl")
                sourceSize: Qt.size(Math.ceil(width * Screen.devicePixelRatio),
                                    Math.ceil(height * Screen.devicePixelRatio))
                fillMode: Image.PreserveAspectFit
                asynchronous: true
                cache: false
                Accessible.role: Accessible.Graphic
                Accessible.name: previewTitle.text
            }
            Text {
                id: previewDetails
                objectName: "libraryPreviewDetails"
                anchors.bottom: parent.bottom
                width: parent.width
                text: root.detailFor(root.selectedIndex)
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
                color: SemanticTokens.textSecondary
                font.family: SemanticTokens.fontFamily
                font.pixelSize: SemanticTokens.fontSizeBody
            }
            Text {
                anchors.centerIn: previewImage
                visible: previewImage.status === Image.Error || previewImage.status === Image.Null
                text: qsTr("Preview unavailable")
                color: SemanticTokens.textSecondary
            }
        }
    }

    Popup {
        id: recoveryPopup
        objectName: "libraryRecoveryConfirmation"
        anchors.centerIn: parent
        width: Math.min(510, root.width - 32)
        modal: true
        focus: true
        padding: 20
        closePolicy: Popup.NoAutoClose
        onOpened: recoveryCancel.forceActiveFocus()
        onClosed: root.forceActiveFocus()
        background: Rectangle {
            color: ComponentTokens.settingsCard
            border.color: ComponentTokens.settingsControlEdge
            radius: ComponentTokens.settingsCardRadius
        }
        contentItem: Column {
            spacing: SemanticTokens.spacing16
            Text {
                text: qsTranslate("RecordingRecoveryDialog", "Recover")
                font.pixelSize: SemanticTokens.fontSizeH2
                font.weight: Font.DemiBold
                color: SemanticTokens.textPrimary
            }
            Text {
                width: parent.width
                text: root.recordings?.recoveryDescription ?? ""
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
                color: SemanticTokens.textPrimary
                font.pixelSize: SemanticTokens.fontSizeBody
                lineHeight: 1.4
            }
            Flow {
                width: parent.width
                spacing: SemanticTokens.spacing8
                layoutDirection: Qt.RightToLeft
                SettingsButton {
                    objectName: "libraryRecover"
                    text: qsTranslate("RecordingRecoveryDialog", "Recover")
                    primary: true
                    onClicked: {
                        recoveryPopup.close()
                        root.recordings.confirmRecovery()
                    }
                }
                SettingsButton {
                    id: recoveryCancel
                    objectName: "libraryRecoveryCancel"
                    text: qsTr("Cancel")
                    onClicked: root.closePopups()
                }
            }
        }
    }

    ContextActionMenu {
        id: contextMenu
        objectName: "libraryContextMenu"
        menuName: root.currentTitle
        onOpened: contentItem.forceActiveFocus(Qt.PopupFocusReason)
        onClosed: if (!root.confirming && !quickPreview.visible) root.forceActiveFocus()
        property point anchorPoint
        readonly property int edgeGap: 8
        x: Math.max(0, Math.min(anchorPoint.x, root.width - width - edgeGap))
        y: Math.max(0, Math.min(anchorPoint.y, root.height - height - edgeGap))
        model: []

        onActionTriggered: function(actionId) {
            root.triggerAction(actionId)
        }
    }
}
