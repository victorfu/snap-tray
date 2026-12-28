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
    property int selectedIndex: -1
    property bool listMode: false
    readonly property bool popupVisible: quickPreview.visible || contextMenu.visible
                                         || sortCombo.popup.visible || narrowFilter.popup.visible
    readonly property int listRowHeight: 92
    // The key whose delete waits for confirmation, or "".
    property string confirmKey: ""
    readonly property bool confirming: confirmKey !== ""

    readonly property int currentSource: library ? library.source : sourceAll
    // Rows are read by index; revision re-reads them after every rebuild.
    readonly property int selectedKind: library && selectedIndex >= 0
        ? (library.revision, library.kindAt(selectedIndex)) : -1
    readonly property int selectedSourceRow: library && selectedIndex >= 0
        ? (library.revision, library.sourceRowAt(selectedIndex)) : -1
    readonly property bool resultOnly: selectedKind === kindScreenshot
        && (library.revision, libraryRole(selectedIndex, "resultOnly") === true)
    readonly property bool selectedBusy: selectedKind === kindRecording
        && (library.revision, libraryRole(selectedIndex, "busy") === true)
    readonly property bool selectedSavedExists: selectedKind === kindRecording
        && (library.revision, libraryRole(selectedIndex, "savedFileExists") === true)

    readonly property bool hasAnything: library && library.allCount > 0
    readonly property bool hasVisibleResults: library && library.count > 0
    readonly property bool narrow: width < 820
    readonly property string currentTitle: sectionTitle()
    readonly property int responsiveSidebarWidth: Math.max(180, Math.min(244, Math.floor(mainRow.width * 0.23)))
    readonly property bool showProjectNote: currentSource === sourceRecordings
        || (currentSource === sourceAll && selectedKind === kindRecording)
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
        { id: "open", text: qsTr("Open in Editor"), icon: "qrc:/icons/icons/pencil.svg" },
        { id: "showSaved", text: qsTr("Show Saved File"), icon: "" },
        { id: "showFolder", text: qsTr("Show Project Folder"), icon: "" },
        { id: "deleteProject", text: qsTr("Delete Project..."), icon: "qrc:/icons/icons/trash-2.svg", danger: true }
    ]

    focus: true
    activeFocusOnTab: true

    function libraryRole(row, role) {
        if (!library || row < 0)
            return undefined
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
        if (key !== selectedKey)
            confirmKey = ""
        selectedKey = key
        selectedIndex = library ? library.indexOfKey(key) : -1
    }

    // Both views use the same model and share the selected key.
    readonly property var resultsView: hasVisibleResults ? results.item : null

    function revealSelection() {
        const view = resultsView
        if (view && view.positionViewAtIndex && selectedIndex >= 0)
            view.positionViewAtIndex(selectedIndex, GridView.Contain)
    }

    function navigateResults(key) {
        const view = resultsView
        if (!view || !view.positionViewAtIndex || selectedIndex < 0) return false
        const columns = listMode ? 1 : Math.max(1, Math.floor(view.width / view.cellWidth))
        const rowHeight = listMode ? listRowHeight + view.spacing : view.cellHeight
        const page = Math.max(1, Math.floor(view.height / rowHeight)) * columns
        const last = library.count - 1
        let index = selectedIndex
        switch (key) {
        case Qt.Key_Left:
            if (index % columns > 0) --index
            break
        case Qt.Key_Right:
            if (index % columns < columns - 1) ++index
            break
        case Qt.Key_Up:
            if (index >= columns) index -= columns
            break
        case Qt.Key_Down:
            if (index - index % columns + columns <= last) index += columns
            break
        case Qt.Key_Home: index = 0; break
        case Qt.Key_End: index = last; break
        case Qt.Key_PageUp: index -= page; break
        case Qt.Key_PageDown: index += page; break
        default: return false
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
        const item = view?.currentItem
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
        if (actionId === "edit" && resultOnly)
            return false
        if (actionId === "open" || actionId === "deleteProject")
            return !selectedBusy
        if (actionId === "showSaved")
            return selectedSavedExists
        return true
    }

    function triggerAction(actionId) {
        if (selectedIndex < 0 || !actionEnabled(actionId))
            return
        var row = selectedSourceRow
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
        if (selectedIndex < 0 || (selectedKind === kindRecording && selectedBusy))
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
            openSelected()
            event.accepted = true
        } else if (event.key === Qt.Key_Delete || event.key === Qt.Key_Backspace) {
            askDelete()
            event.accepted = true
        }
    }

    Connections {
        target: root.library

        function onRowsMoved() {
            root.syncSelection()
        }

        function onModelReset() {
            contextMenu.close()
            // A filter or a deletion must not silently preview a different capture.
            if (quickPreview.visible && root.library.indexOfKey(root.selectedKey) < 0)
                quickPreview.close()
            root.syncSelection()
        }
    }

    Component.onCompleted: syncSelection()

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
        property bool enabledButton: true
        enabled: enabledButton

        implicitHeight: 32
        implicitWidth: Math.max(72, label.implicitWidth + (icon.visible ? 44 : 24))
        Accessible.role: Accessible.Button
        Accessible.name: textLabel
        radius: SemanticTokens.radiusMedium
        color: {
            if (!enabledButton)
                return "transparent"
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
                color: actionButton.danger ? ComponentTokens.editorDestructiveText : SemanticTokens.iconColor
            }

            Text {
                id: label
                objectName: "historyActionLabel"
                anchors.verticalCenter: parent.verticalCenter
                text: actionButton.textLabel
                color: actionButton.danger ? ComponentTokens.editorDestructiveText : SemanticTokens.textPrimary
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
            color: sidebarButton.active ? SemanticTokens.textPrimary : SemanticTokens.textSecondary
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
            ? ComponentTokens.editorSelection
            : gridMouse.containsMouse
                ? ComponentTokens.editorControlHover
                : ComponentTokens.editorSurface
        border.width: selected ? 2 : 1
        border.color: selected ? SemanticTokens.accentDefault : ComponentTokens.editorBorder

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
                visible: preview.status === Image.Error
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
                text: gridCard.gridSummary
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
            ? ComponentTokens.editorSelection
            : listMouse.containsMouse
                ? ComponentTokens.editorControlHover
                : ComponentTokens.editorSurface
        border.width: selected ? 2 : 1
        border.color: selected ? SemanticTokens.accentDefault : ComponentTokens.editorBorder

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

    // A group caption in the sidebar, as in Settings.
    component SidebarCaption: Text {
        leftPadding: SemanticTokens.spacing8
        bottomPadding: SemanticTokens.spacing4
        color: SemanticTokens.textTertiary
        font.pixelSize: SemanticTokens.fontSizeCaption
        font.family: SemanticTokens.fontFamily
        font.weight: SemanticTokens.fontWeightSemiBold
        font.letterSpacing: SemanticTokens.letterSpacingWide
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
                text: parent.parent.title
                color: SemanticTokens.textPrimary
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                font.pixelSize: SemanticTokens.fontSizeH1
                font.family: SemanticTokens.fontFamily
                font.weight: SemanticTokens.fontWeightSemiBold
            }

            Text {
                width: parent.width
                text: parent.parent.message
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

    Component {
        id: gridResultsComponent

        GridView {
            id: gridView
            objectName: "libraryGrid"
            anchors.fill: parent
            clip: true
            model: root.library
            currentIndex: root.selectedIndex
            keyNavigationEnabled: false
            onWidthChanged: Qt.callLater(root.revealSelection)
            cellWidth: width > 0 ? Math.max(240, Math.floor(width / Math.max(1, Math.floor(width / 280)))) : 280
            readonly property int cardCaptionAndMargins: 88
            cellHeight: Math.round(cellWidth * 9 / 16) + cardCaptionAndMargins
            boundsBehavior: Flickable.StopAtBounds
            Accessible.role: Accessible.List
            Accessible.name: root.currentTitle
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

            delegate: Item {
                required property string key
                required property string title
                required property string kindLabel
                required property string gridSummary
                required property string metaText
                required property string durationText
                required property string detailText
                required property url thumbnailUrl

                width: gridView.cellWidth
                height: gridView.cellHeight

                HistoryGridCard {
                    anchors.fill: parent
                    anchors.margins: 6
                    entryKey: parent.key
                    thumbnailUrl: parent.thumbnailUrl
                    titleText: parent.title
                    kindText: parent.kindLabel
                    metaText: parent.metaText
                    gridSummary: parent.gridSummary
                    durationText: parent.durationText
                    detailText: parent.detailText
                    selected: root.selectedKey === parent.key

                    onSelectedEntry: function(entryKey) {
                        root.selectKey(entryKey)
                        root.forceActiveFocus(Qt.MouseFocusReason)
                    }
                    onOpenRequested: function(entryKey) {
                        root.selectKey(entryKey)
                        root.openSelected()
                    }
                    onContextMenuRequested: function(globalX, globalY, entryKey) {
                        root.openContextMenu(globalX, globalY, entryKey)
                    }
                }
            }
        }
    }

    Component {
        id: listResultsComponent

        ListView {
            id: listView
            objectName: "libraryListView"
            anchors.fill: parent
            clip: true
            spacing: 8
            model: root.library
            currentIndex: root.selectedIndex
            keyNavigationEnabled: false
            onWidthChanged: Qt.callLater(root.revealSelection)
            boundsBehavior: Flickable.StopAtBounds
            Accessible.role: Accessible.List
            Accessible.name: root.currentTitle
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

            delegate: Item {
                required property string key
                required property string title
                required property string kindLabel
                required property string metaText
                required property string detailText
                required property url thumbnailUrl

                width: listView.width
                height: root.listRowHeight

                HistoryListRow {
                    anchors.fill: parent
                    entryKey: parent.key
                    thumbnailUrl: parent.thumbnailUrl
                    titleText: parent.title
                    kindText: parent.kindLabel
                    metaText: parent.metaText
                    tooltipText: parent.detailText
                    selected: root.selectedKey === parent.key

                    onSelectedEntry: function(entryKey) {
                        root.selectKey(entryKey)
                        root.forceActiveFocus(Qt.MouseFocusReason)
                    }
                    onOpenRequested: function(entryKey) {
                        root.selectKey(entryKey)
                        root.openSelected()
                    }
                    onContextMenuRequested: function(globalX, globalY, entryKey) {
                        root.openContextMenu(globalX, globalY, entryKey)
                    }
                }
            }
        }
    }

    // A solid work surface like the recording editor and Settings (#249):
    // no glass, no inset frame.
    Rectangle {
        anchors.fill: parent
        color: ComponentTokens.editorSurface
    }

    Row {
        id: mainRow
        anchors.fill: parent
        spacing: 0

        Rectangle {
            id: sidebar
            objectName: "librarySidebar"
            visible: !root.narrow
            width: visible ? root.responsiveSidebarWidth : 0
            height: parent.height
            color: ComponentTokens.settingsSidebarBg

            Column {
                anchors.fill: parent
                anchors.topMargin: SemanticTokens.spacing16
                anchors.leftMargin: SemanticTokens.spacing8
                anchors.rightMargin: SemanticTokens.spacing8
                spacing: SemanticTokens.spacing16

                Row {
                    leftPadding: SemanticTokens.spacing8
                    spacing: SemanticTokens.spacing8

                    Image {
                        width: 22
                        height: 22
                        source: "qrc:/icons/icons/snaptray.png"
                        fillMode: Image.PreserveAspectFit
                        smooth: true
                    }

                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: qsTr("SnapTray")
                        color: SemanticTokens.textPrimary
                        font.pixelSize: SemanticTokens.fontSizeH3
                        font.family: SemanticTokens.fontFamily
                        font.weight: SemanticTokens.fontWeightSemiBold
                    }
                }

                Column {
                    width: parent.width
                    spacing: 2

                    SidebarCaption {
                        text: qsTr("Library")
                    }

                    Repeater {
                        model: root.sections

                        delegate: HistorySidebarButton {
                            required property var modelData
                            objectName: "librarySection_" + modelData.key
                            width: parent.width
                            textLabel: modelData.text
                            countLabel: !root.library ? "0"
                                : String(modelData.source === root.sourceAll ? root.library.allCount
                                    : modelData.source === root.sourceScreenshots ? root.library.screenshotCount
                                    : root.library.recordingCount)
                            active: root.currentSource === modelData.source
                                && (modelData.source !== root.sourceScreenshots
                                    || !root.modelObject || root.modelObject.activeFilter === 0)
                            onClicked: root.showSection(modelData.source)
                        }
                    }
                }

                Column {
                    width: parent.width
                    spacing: 2

                    SidebarCaption {
                        text: qsTr("Smart Folders")
                    }

                    Repeater {
                        model: root.smartFolders

                        delegate: HistorySidebarButton {
                            required property var modelData
                            objectName: "librarySmartFolder_" + modelData.filterValue
                            width: parent.width
                            textLabel: modelData.text
                            countLabel: root.modelObject
                                ? (root.modelObject.filterCountsRevision,
                                   String(root.modelObject.countForFilter(modelData.filterValue)))
                                : "0"
                            active: root.currentSource === root.sourceScreenshots && root.modelObject
                                ? root.modelObject.activeFilter === modelData.filterValue : false
                            onClicked: root.showSmartFolder(modelData.filterValue)
                        }
                    }
                }
            }
        }

        Rectangle {
            id: verticalDivider
            visible: !root.narrow
            width: visible ? 1 : 0
            height: parent.height
            color: ComponentTokens.editorBorder
        }

        Item {
            id: contentArea
            width: parent.width - sidebar.width - verticalDivider.width
            height: parent.height

            // Narrow windows: the sidebar's sections as one solid bar.
            Rectangle {
                id: sectionBar
                visible: root.narrow
                width: parent.width
                height: visible ? sectionRow.height + SemanticTokens.spacing8 * 2 + 1 : 0
                color: ComponentTokens.settingsSidebarBg

                Row {
                    id: sectionRow
                    objectName: "librarySectionRow"
                    x: SemanticTokens.spacing12
                    y: SemanticTokens.spacing8
                    width: parent.width - SemanticTokens.spacing12 * 2
                    height: 32
                    spacing: SemanticTokens.spacing4

                    Repeater {
                        model: root.sections

                        delegate: HistoryActionButton {
                            required property var modelData
                            readonly property bool current: root.currentSource === modelData.source
                            objectName: "libraryNarrowSection_" + modelData.key
                            width: (sectionRow.width - sectionRow.spacing * 2) / 3
                            textLabel: modelData.text
                            // Light fill plus an edge, like the sidebar's active item.
                            border.width: activeFocus ? 2 : (current ? 1 : 0)
                            border.color: current && !activeFocus ? ComponentTokens.editorBorder : SemanticTokens.accentDefault
                            color: current ? ComponentTokens.editorSurface : "transparent"
                            Accessible.role: Accessible.PageTab
                            Accessible.checkable: true
                            Accessible.checked: current
                            onClicked: root.showSection(modelData.source)
                        }
                    }
                }

                Rectangle {
                    anchors.bottom: parent.bottom
                    width: parent.width
                    height: 1
                    color: ComponentTokens.editorBorder
                }
            }

            Item {
                id: contentBody
                anchors.fill: parent
                anchors.topMargin: sectionBar.height + SemanticTokens.spacing16
                anchors.leftMargin: root.narrow ? SemanticTokens.spacing12 : SemanticTokens.spacing16
                anchors.rightMargin: root.narrow ? SemanticTokens.spacing12 : SemanticTokens.spacing16

                Column {
                    id: contentColumn
                    anchors.fill: parent
                    spacing: SemanticTokens.spacing12

                    Item {
                        id: headerRow
                        width: parent.width
                        readonly property bool compactLayout: width < 720
                        height: compactLayout ? 80 : 40

                        Column {
                            anchors.left: parent.left
                            anchors.right: headerRow.compactLayout ? parent.right : headerControls.left
                            anchors.rightMargin: headerRow.compactLayout ? 0 : 12
                            y: headerRow.compactLayout ? 0 : Math.max(0, (headerRow.height - height) / 2)
                            spacing: 4

                            Row {
                                spacing: 8

                                Text {
                                    text: qsTr("Library")
                                    color: SemanticTokens.textTertiary
                                    font.pixelSize: SemanticTokens.fontSizeCaption
                                    font.family: SemanticTokens.fontFamily
                                    font.weight: SemanticTokens.fontWeightSemiBold
                                    font.letterSpacing: SemanticTokens.letterSpacingWide
                                }

                                // What the command bar acts on.
                                Text {
                                    id: selectionLabel
                                    objectName: "librarySelectionLabel"
                                    text: root.selectedKind === root.kindRecording ? qsTr("Editable project selected")
                                        : root.selectedKind === root.kindScreenshot ? qsTr("Screenshot selected")
                                        : qsTr("Nothing selected")
                                    color: SemanticTokens.textTertiary
                                    font.pixelSize: SemanticTokens.fontSizeCaption
                                    font.family: SemanticTokens.fontFamily
                                }
                            }

                            Text {
                                objectName: "libraryTitle"
                                width: parent.width
                                text: root.currentTitle
                                color: SemanticTokens.textPrimary
                                // The page title level used by Settings (#249).
                                font.pixelSize: SemanticTokens.fontSizeH3
                                font.family: SemanticTokens.fontFamily
                                font.weight: SemanticTokens.fontWeightSemiBold
                                elide: Text.ElideRight
                            }
                        }

                        Row {
                            id: headerControls
                            anchors.right: parent.right
                            y: headerRow.compactLayout ? headerRow.height - height : Math.max(0, (headerRow.height - height) / 2)
                            spacing: SemanticTokens.spacing8

                            SettingsButton {
                                visible: root.currentSource !== root.sourceRecordings
                                text: qsTr("Open History Folder")
                                onClicked: if (root.backend) root.backend.openHistoryFolder()
                            }

                            // Narrow windows have no sidebar: smart folders live here.
                            ComboBox {
                                id: narrowFilter
                                objectName: "libraryNarrowFilter"
                                visible: root.narrow && root.currentSource === root.sourceScreenshots
                                width: 150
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

                            ComboBox {
                                id: sortCombo
                                objectName: "librarySort"
                                width: headerRow.compactLayout ? 138 : 156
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
                        }
                    }

                    Rectangle {
                        objectName: "libraryCommandBar"
                        width: parent.width
                        height: commands.implicitHeight
                        color: ComponentTokens.editorSurface

                        Flow {
                            id: commands
                            width: parent.width
                            spacing: SemanticTokens.spacing4
                            readonly property var actions: root.selectedKind === root.kindRecording
                                ? root.recordingActions : root.screenshotActions
                            readonly property int primaryCount: root.selectedKind === root.kindRecording ? 2 : 3

                            Repeater {
                                model: commands.actions.slice(0, commands.primaryCount)
                                delegate: HistoryActionButton {
                                    required property var modelData
                                    objectName: "libraryAction_" + modelData.id
                                    textLabel: modelData.text
                                    iconSource: modelData.icon
                                    enabledButton: root.actionEnabled(modelData.id)
                                    onClicked: root.triggerAction(modelData.id)
                                }
                            }
                            HistoryActionButton {
                                id: more
                                objectName: "libraryMore"
                                textLabel: "…  " + qsTranslate("FloatingToolbar", "More")
                                enabledButton: root.selectedIndex >= 0
                                onClicked: {
                                    contextMenu.model = root.menuModel(commands.actions.slice(commands.primaryCount))
                                    contextMenu.anchorPoint = more.mapToItem(root, 0, height)
                                    contextMenu.open()
                                }
                            }
                            HistoryActionButton {
                                objectName: "libraryDetails"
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

                    // Projects keep the unmasked recording; say so where they are.
                    Item {
                        id: projectNote
                        objectName: "libraryProjectNote"
                        visible: root.showProjectNote && !root.confirming
                        width: parent.width
                        height: visible ? projectNoteText.implicitHeight : 0

                        Text {
                            id: projectNoteText
                            objectName: "libraryProjectNoteText"
                            width: parent.width
                            wrapMode: Text.WordWrap
                            text: {
                                var parts = [qsTr("Projects keep the full recording, including anything you blurred or cropped out.")]
                                if (root.cleanupDays > 0)
                                    parts.push(qsTr("Projects not changed for %1 days are removed automatically.").arg(root.cleanupDays))
                                if (root.recordings && !root.recordings.keepProjects)
                                    parts.push(qsTr("Keeping new projects is off."))
                                return parts.join(" ")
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
                        width: parent.width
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
                                ? qsTr("Delete this editable project? Its full recording and edits are removed. The file you saved from it stays.")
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

                    Item {
                        id: resultsArea
                        width: parent.width
                        height: parent.height - y

                        Loader {
                            id: results
                            anchors.fill: parent
                            onLoaded: Qt.callLater(root.revealSelection)
                            sourceComponent: !root.library ? null : !root.hasVisibleResults
                                ? emptyResultsComponent
                                : root.listMode
                                    ? listResultsComponent
                                    : gridResultsComponent
                        }
                    }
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
                text: quickPreview.selectedRole("detailText")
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
