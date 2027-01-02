import QtQuick
import QtQuick.Layouts
import SnapTrayQml

/**
 * SettingsWindow: Root layout for the QML settings dialog.
 *
 * Three-column layout: sidebar navigation | 1px separator | content stack.
 */
Item {
    id: root

    // One Loader per page, in this order (#227). The sidebar decides which
    // pages are offered; unsupported ones are never loaded.
    readonly property var pageKeys: ["general", "capture", "pins", "recording", "saving", "ocr", "devicesync", "hotkeys", "updates", "about"]

    function stackIndexForKey(key) {
        var index = pageKeys.indexOf(key)
        return index >= 0 ? index : 0
    }

    // Opens a page by key, if the sidebar offers it.
    function selectPage(key) {
        for (var i = 0; i < sidebar.pages.length; i++) {
            if (sidebar.pages[i].key === key) {
                sidebar.currentIndex = i
                return true
            }
        }
        return false
    }

    // ── Search results (#227) ────────────────────────────────
    property var pendingReveal: null
    property var highlightedRow: null

    function findRow(node, target) {
        if (!node)
            return null
        if (node.objectName === target || (node.resetKey !== undefined && node.resetKey === target))
            return node
        var kids = node.children
        for (var i = 0; kids && i < kids.length; i++) {
            var found = findRow(kids[i], target)
            if (found)
                return found
        }
        return null
    }

    function searchControl(node) {
        if (!node || !node.visible || !node.enabled) return null
        if (node.searchContent) return searchControl(node.searchContent)
        if (node.selectedControl) {
            const selected = node.selectedControl()
            if (selected?.enabled && selected.visible) return selected
        }
        if (node.activeFocusOnTab) return node
        for (const child of node.children) {
            const control = searchControl(child)
            if (control) return control
        }
        return null
    }

    // Opens a page and scrolls so the row named target (objectName or
    // resetKey) is visible, with a short highlight. Returns false if the page
    // is not offered.
    function revealSetting(page, target) {
        if (!selectPage(page))
            return false
        // A page result for Device Sync leads to its always-present switch.
        const destination = target || (page === "devicesync" ? "deviceSyncEnabledToggle" : "")
        pendingReveal = { page: page, target: destination, origin: root.Window.window?.activeFocusItem }
        return true
    }

    function finishReveal() {
        if (!pendingReveal)
            return
        var loader = pageLoader(pendingReveal.page)
        var flick = loader ? loader.item : null
        if (!flick)
            return
        const request = pendingReveal
        const target = request.target
        if (flick.expandForSearch && flick.expandForSearch(target))
            return
        pendingReveal = null
        // Audio discovery may finish well after the user has moved elsewhere.
        const mayFocus = !request.origin || request.origin === root.Window.window?.activeFocusItem
        if (target.length === 0) {
            flick.contentY = 0
            return
        }
        var row = findRow(flick, target)
        if (!row?.visible || !flick.contentItem)
            return
        const control = searchControl(row)
        if (control && mayFocus) control.forceActiveFocus(Qt.TabFocusReason)
        var y = row.mapToItem(flick.contentItem, 0, 0).y
        var maxY = Math.max(0, flick.contentHeight - flick.height)
        flick.contentY = Math.max(0, Math.min(maxY, y - ComponentTokens.settingsContentPadding))
        if (highlightedRow && highlightedRow.searchHighlight !== undefined)
            highlightedRow.searchHighlight = false
        highlightedRow = row
        if (row.searchHighlight !== undefined) {
            row.searchHighlight = true
            highlightTimer.restart()
        }
    }

    function pageLoader(key) {
        for (var i = 0; i < contentStack.children.length; i++) {
            if (contentStack.children[i].pageKey === key)
                return contentStack.children[i]
        }
        return null
    }

    Timer {
        // Recording starts device discovery on first visit. Wait until the
        // input row replaces the loading panel before measuring its position.
        running: root.pendingReveal !== null
            && (root.pendingReveal.target !== "settingsInputDevice" || settingsBackend.recordingAudioDevicesLoaded)
        repeat: true
        interval: 16
        onTriggered: root.finishReveal()
    }

    Timer {
        id: highlightTimer
        interval: 1600
        onTriggered: {
            if (root.highlightedRow && root.highlightedRow.searchHighlight !== undefined)
                root.highlightedRow.searchHighlight = false
            root.highlightedRow = null
        }
    }

    Shortcut {
        sequences: [StandardKey.Find]
        onActivated: {
            root.pendingReveal = null
            sidebar.focusSearch()
        }
    }

    Keys.onEscapePressed: function(event) {
        if (!sidebar.searching || sidebar.composing) {
            event.accepted = false
            return
        }
        sidebar.clearSearch()
        sidebar.focusSearch()
    }

    Connections {
        target: sidebar
        function onCurrentKeyChanged() { root.pendingReveal = null }
        function onQueryChanged() { root.pendingReveal = null }
        function onSettingRequested(page, target) { root.revealSetting(page, target) }
    }

    function pageSupported(key) {
        if (key === "recording")
            return settingsBackend.recordingSupported
        if (key === "ocr")
            return settingsBackend.ocrSettingsVisible
        if (key === "devicesync")
            return settingsBackend.deviceSync !== null
        return true
    }

    // Background fill
    Rectangle {
        anchors.fill: parent
        color: ComponentTokens.settingsWorkspace
    }

    RowLayout {
        anchors.fill: parent
        spacing: 0

        SettingsSidebar {
            id: sidebar
            Layout.fillHeight: true
            Layout.preferredWidth: Math.min(
                ComponentTokens.settingsSidebarMaxWidth,
                Math.max(ComponentTokens.settingsSidebarMinWidth, root.width * 0.25)
            )
        }

        // Vertical separator
        Rectangle {
            Layout.fillHeight: true
            Layout.preferredWidth: 1
            color: ComponentTokens.settingsDivider
        }

        // Content area
        StackLayout {
            id: contentStack
            Layout.fillWidth: true
            Layout.fillHeight: true
            currentIndex: root.stackIndexForKey(sidebar.currentKey)

            // Load pages on first selection so opening Settings stays responsive.
            // Order must match pageKeys.
            PageLoader { pageKey: "general"; sourceComponent: generalSettingsPage }
            PageLoader { pageKey: "capture"; sourceComponent: captureSettingsPage }
            PageLoader { pageKey: "pins"; sourceComponent: pinWindowSettingsPage }
            PageLoader { pageKey: "recording"; sourceComponent: recordingSettingsPage }
            PageLoader { pageKey: "saving"; sourceComponent: savingSettingsPage }
            PageLoader { pageKey: "ocr"; sourceComponent: ocrSettingsPage }
            PageLoader { pageKey: "devicesync"; sourceComponent: deviceSyncSettingsPage }
            PageLoader { pageKey: "hotkeys"; sourceComponent: hotkeySettingsPage }
            PageLoader { pageKey: "updates"; sourceComponent: updatesSettingsPage }
            PageLoader { pageKey: "about"; sourceComponent: aboutSettingsPage }
        }
    }

    component PageLoader: Loader {
        property string pageKey
        objectName: "settingsPageLoader_" + pageKey
        Layout.fillWidth: true
        Layout.fillHeight: true
        active: root.pageSupported(pageKey)
            && (sidebar.currentKey === pageKey
            || status === Loader.Ready
            || status === Loader.Loading)
    }

    Component { id: generalSettingsPage; GeneralSettings {} }
    Component { id: captureSettingsPage; CaptureSettings {} }
    Component { id: pinWindowSettingsPage; PinWindowSettings {} }
    Component { id: recordingSettingsPage; RecordingSettings {} }
    Component { id: savingSettingsPage; SavingSettings {} }
    Component { id: ocrSettingsPage; OCRSettings {} }
    Component { id: deviceSyncSettingsPage; DeviceSyncSettings {} }
    Component { id: hotkeySettingsPage; HotkeySettings {} }
    Component { id: updatesSettingsPage; UpdatesSettings {} }
    Component { id: aboutSettingsPage; AboutSettings {} }
}
