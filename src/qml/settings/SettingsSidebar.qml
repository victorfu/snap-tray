pragma ComponentBehavior: Bound
import QtQuick
import SnapTrayQml

/**
 * SettingsSidebar: Navigation sidebar for settings pages.
 *
 * Displays a vertical list of navigation items with active state highlighting,
 * a left accent bar on the active item, and hover effects.
 */
Rectangle {
    id: root

    property int currentIndex: 0
    property var pages: buildPages()
    readonly property string currentKey: pages.length > 0
        && currentIndex >= 0
        && currentIndex < pages.length
            ? pages[currentIndex].key
            : "general"

    // Task pages first (#227), then Updates and About after a divider.
    function buildPages() {
        var result = [
            { key: "general", label: qsTr("General"), group: 0 },
            { key: "capture", label: qsTr("Capture"), group: 0 },
            { key: "pins", label: qsTr("Pin Windows"), group: 0 }
        ]
        if (settingsBackend.recordingSupported) {
            result.push({ key: "recording", label: qsTr("Recording"), group: 0 })
        }
        result.push({ key: "saving", label: qsTr("Saving"), group: 0 })
        if (settingsBackend.ocrSettingsVisible) {
            result.push({ key: "ocr", label: qsTr("Text Recognition"), group: 0 })
        }
        if (settingsBackend.deviceSync) {
            result.push({ key: "devicesync", label: qsTr("Device Sync"), group: 0 })
        }
        result.push({ key: "hotkeys", label: qsTr("Hotkeys"), group: 0 })
        result.push({ key: "updates", label: qsTr("Updates"), group: 1 })
        result.push({ key: "about", label: qsTr("About"), group: 1 })
        return result
    }

    readonly property int itemHeight: 40
    readonly property var pageIcons: ({
        general: "panel-right", capture: "square-dashed", pins: "pin",
        recording: "film", saving: "save", ocr: "ocr", devicesync: "arrow-both",
        hotkeys: "keyboard", updates: "reset"
    })
    readonly property int dividerSpace: 17

    // ── Search (#227) ───────────────────────────────────────────
    // Opening a result: the page key and the row to show (its objectName or
    // resetKey; empty for the page top).
    signal settingRequested(string page, string target)

    readonly property string query: searchInput.text.trim()
    readonly property bool searching: query.length > 0
    readonly property bool composing: searchInput.inputMethodComposing
    readonly property var deviceSync: typeof settingsBackend !== "undefined" ? settingsBackend?.deviceSync : null
    property var searchResults: []

    function focusSearch() {
        searchInput.forceActiveFocus()
        searchInput.selectAll()
    }

    function clearSearch() {
        searchInput.text = ""
    }

    function pageLabel(key) {
        for (var i = 0; i < pages.length; i++) {
            if (pages[i].key === key)
                return pages[i].label
        }
        return ""
    }

    // Labels are kept as source text with their page's translation context, so
    // the index reuses the pages' own translations.
    function searchIndex() {
        var e = function(page, context, source, target, section) {
            return { page: page, context: context, source: source, target: target || "", section: section || "" }
        }
        var entries = [
            e("general", "GeneralSettings", QT_TRANSLATE_NOOP("GeneralSettings", "Start on login"), "startOnLoginToggle"),
            e("general", "GeneralSettings", QT_TRANSLATE_NOOP("GeneralSettings", "Display language"), "languageCombo", QT_TRANSLATE_NOOP("GeneralSettings", "Language")),
            e("general", "GeneralSettings", QT_TRANSLATE_NOOP("GeneralSettings", "App theme"), "appThemeCombo", QT_TRANSLATE_NOOP("GeneralSettings", "Appearance")),
            e("general", "GeneralSettings", QT_TRANSLATE_NOOP("GeneralSettings", "CLI Status"), "cliInstallationRow", QT_TRANSLATE_NOOP("GeneralSettings", "Command Line")),
            e("capture", "ToolbarSettings", QT_TRANSLATE_NOOP("ToolbarSettings", "Toolbar"), "toolbarSettings"),
            e("capture", "CaptureSettings", QT_TRANSLATE_NOOP("CaptureSettings", "Copy screenshots as"), "clipboardImageMode", QT_TRANSLATE_NOOP("CaptureSettings", "After Capture")),
            e("capture", "CaptureSettings", QT_TRANSLATE_NOOP("CaptureSettings", "After full screen capture"), "fullScreenCaptureAction", QT_TRANSLATE_NOOP("CaptureSettings", "After Capture")),
            e("capture", "CaptureSettings", QT_TRANSLATE_NOOP("CaptureSettings", "Show screenshot action card"), "postCaptureCard", QT_TRANSLATE_NOOP("CaptureSettings", "After Capture")),
            e("capture", "CaptureSettings", QT_TRANSLATE_NOOP("CaptureSettings", "Automatically copy each screenshot"), "postCaptureCopy", QT_TRANSLATE_NOOP("CaptureSettings", "After Capture")),
            e("capture", "CaptureSettings", QT_TRANSLATE_NOOP("CaptureSettings", "Automatically save each screenshot"), "postCaptureSave", QT_TRANSLATE_NOOP("CaptureSettings", "After Capture")),
            e("capture", "CaptureSettings", QT_TRANSLATE_NOOP("CaptureSettings", "Cursor companion"), "cursorCompanionStyle", QT_TRANSLATE_NOOP("CaptureSettings", "Region Selector")),
            e("capture", "CaptureSettings", QT_TRANSLATE_NOOP("CaptureSettings", "Show shortcut hints"), "shortcutHintsEnabled", QT_TRANSLATE_NOOP("CaptureSettings", "Region Selector")),
            e("pins", "ToolbarSettings", QT_TRANSLATE_NOOP("ToolbarSettings", "Toolbar"), "toolbarSettings"),
            e("pins", "PinWindowSettings", QT_TRANSLATE_NOOP("PinWindowSettings", "Default opacity"), "pinDefaultOpacity", QT_TRANSLATE_NOOP("PinWindowSettings", "Appearance")),
            e("pins", "PinWindowSettings", QT_TRANSLATE_NOOP("PinWindowSettings", "Show controls on hover"), "pinShowHoverControls", QT_TRANSLATE_NOOP("PinWindowSettings", "Appearance")),
            e("pins", "PinWindowSettings", QT_TRANSLATE_NOOP("PinWindowSettings", "Confirm before closing edited pins"), "pinProtectUnsavedEdits", QT_TRANSLATE_NOOP("PinWindowSettings", "Appearance")),
            e("pins", "PinWindowSettings", QT_TRANSLATE_NOOP("PinWindowSettings", "Opacity step"), "pinOpacityStep", QT_TRANSLATE_NOOP("PinWindowSettings", "Steps")),
            e("pins", "PinWindowSettings", QT_TRANSLATE_NOOP("PinWindowSettings", "Zoom step"), "pinZoomStep", QT_TRANSLATE_NOOP("PinWindowSettings", "Steps")),
            e("saving", "SavingSettings", QT_TRANSLATE_NOOP("SavingSettings", "Screenshots"), "screenshotPath", QT_TRANSLATE_NOOP("SavingSettings", "Save Locations")),
            e("saving", "SavingSettings", QT_TRANSLATE_NOOP("SavingSettings", "Template"), "filenameTemplate", QT_TRANSLATE_NOOP("SavingSettings", "Filename Format")),
            e("saving", "SavingSettings", QT_TRANSLATE_NOOP("SavingSettings", "Auto-save screenshots"), "autoSaveScreenshots", QT_TRANSLATE_NOOP("SavingSettings", "Save Behavior")),
            e("saving", "SavingSettings", QT_TRANSLATE_NOOP("SavingSettings", "Remember last folder"), "useLastScreenshotSaveLocation", QT_TRANSLATE_NOOP("SavingSettings", "Save Behavior")),
            e("saving", "SavingSettings", QT_TRANSLATE_NOOP("SavingSettings", "Apply to images"), "watermarkEnabled", QT_TRANSLATE_NOOP("SavingSettings", "Watermark")),
            e("saving", "SavingSettings", QT_TRANSLATE_NOOP("SavingSettings", "Image"), "watermarkImage", QT_TRANSLATE_NOOP("SavingSettings", "Watermark")),
            e("saving", "SavingSettings", QT_TRANSLATE_NOOP("SavingSettings", "Scale"), "watermarkScale", QT_TRANSLATE_NOOP("SavingSettings", "Watermark")),
            e("saving", "SavingSettings", QT_TRANSLATE_NOOP("SavingSettings", "Opacity"), "watermarkOpacity", QT_TRANSLATE_NOOP("SavingSettings", "Watermark")),
            e("saving", "SavingSettings", QT_TRANSLATE_NOOP("SavingSettings", "Margin"), "watermarkMargin", QT_TRANSLATE_NOOP("SavingSettings", "Watermark")),
            e("saving", "SavingSettings", QT_TRANSLATE_NOOP("SavingSettings", "Position"), "watermarkPosition", QT_TRANSLATE_NOOP("SavingSettings", "Watermark")),
            e("saving", "SavingSettings", QT_TRANSLATE_NOOP("SavingSettings", "Screenshots kept in Library"), "pinMaxCacheFiles", QT_TRANSLATE_NOOP("SavingSettings", "Library"))
        ]
        if (!settingsBackend.updatesExternallyManaged) {
            entries.push(
                e("updates", "UpdatesSettings", QT_TRANSLATE_NOOP("UpdatesSettings", "Auto-check updates"), "autoCheckUpdates", QT_TRANSLATE_NOOP("UpdatesSettings", "Automatic Updates")),
                e("updates", "UpdatesSettings", QT_TRANSLATE_NOOP("UpdatesSettings", "Check frequency"), "checkFrequencyHours", QT_TRANSLATE_NOOP("UpdatesSettings", "Automatic Updates"))
            )
        }
        if (settingsBackend.isMacOS) {
            entries.push(e("general", "GeneralSettings", QT_TRANSLATE_NOOP("GeneralSettings", "Screen Recording"), "screenRecordingPermissionRow", QT_TRANSLATE_NOOP("GeneralSettings", "Permissions")))
            entries.push(e("general", "GeneralSettings", QT_TRANSLATE_NOOP("GeneralSettings", "Accessibility"), "accessibilityPermissionRow", QT_TRANSLATE_NOOP("GeneralSettings", "Permissions")))
        }
        if (settingsBackend.recordingSupported) {
            entries = entries.concat([
                e("recording", "RecordingSettings", QT_TRANSLATE_NOOP("RecordingSettings", "Frame rate"), "recordingFrameRate"),
                e("recording", "RecordingSettings", QT_TRANSLATE_NOOP("RecordingSettings", "Default output format"), "recordingOutputFormat"),
                e("recording", "RecordingSettings", QT_TRANSLATE_NOOP("RecordingSettings", "Show setup before recording"), "recordingShowSetup"),
                e("recording", "RecordingSettings", QT_TRANSLATE_NOOP("RecordingSettings", "Record keys"), "settingsRecordingKeys"),
                e("recording", "RecordingSettings", QT_TRANSLATE_NOOP("RecordingSettings", "Automatically add zooms to new recordings"), "recordingAutoZoomOnOpen"),
                e("recording", "RecordingSettings", QT_TRANSLATE_NOOP("RecordingSettings", "Choose an area before recording"), "recordingPreselectArea"),
                e("recording", "RecordingSettings", QT_TRANSLATE_NOOP("RecordingSettings", "Show countdown"), "countdownEnabled", QT_TRANSLATE_NOOP("RecordingSettings", "Countdown")),
                e("recording", "RecordingSettings", QT_TRANSLATE_NOOP("RecordingSettings", "Duration"), "countdownSeconds", QT_TRANSLATE_NOOP("RecordingSettings", "Countdown")),
                e("saving", "SavingSettings", QT_TRANSLATE_NOOP("SavingSettings", "Recordings"), "recordingPath", QT_TRANSLATE_NOOP("SavingSettings", "Save Locations")),
                e("saving", "SavingSettings", QT_TRANSLATE_NOOP("SavingSettings", "Auto-save recordings"), "autoSaveRecordings", QT_TRANSLATE_NOOP("SavingSettings", "Save Behavior")),
                e("saving", "SavingSettings", QT_TRANSLATE_NOOP("SavingSettings", "Apply to recordings"), "watermarkApplyToRecording", QT_TRANSLATE_NOOP("SavingSettings", "Watermark"))
            ])
            if (!settingsBackend.recordingDirectMp4Only) {
                entries = entries.concat([
                    e("recording", "RecordingSettings", QT_TRANSLATE_NOOP("RecordingSettings", "Record audio"), "recordingAudioEnabled", QT_TRANSLATE_NOOP("RecordingSettings", "Audio")),
                    e("recording", "RecordingSettings", QT_TRANSLATE_NOOP("RecordingSettings", "Source"), "recordingAudioSource", QT_TRANSLATE_NOOP("RecordingSettings", "Audio")),
                    e("recording", "RecordingSettings", QT_TRANSLATE_NOOP("RecordingSettings", "After recording"), "recordingShowPreview"),
                    e("recording", "RecordingSettings", QT_TRANSLATE_NOOP("RecordingSettings", "Keep editable projects"), "recordingKeepProjects"),
                    e("recording", "RecordingSettings", QT_TRANSLATE_NOOP("RecordingSettings", "Delete projects not changed for"), "recordingProjectCleanupDays")
                ])
            }
            if (!settingsBackend.recordingDirectMp4Only && settingsBackend.recordingAudioSource !== 1
                    && (settingsBackend.recordingShowPreview || settingsBackend.recordingOutputFormat === 0))
                entries.push(e("recording", "RecordingSettings", QT_TRANSLATE_NOOP("RecordingSettings", "Input device"), "settingsInputDevice", QT_TRANSLATE_NOOP("RecordingSettings", "Audio")))
            if (settingsBackend.recordingShowPreview || settingsBackend.recordingOutputFormat === 0)
                entries.push(e("recording", "RecordingSettings", QT_TRANSLATE_NOOP("RecordingSettings", "Recording quality"), "recordingQuality"))
            if (!settingsBackend.recordingShowPreview)
                entries.push(e("recording", "RecordingSettings", QT_TRANSLATE_NOOP("RecordingSettings", "After saving"), "settingsQuickSaveAction"))
        }
        if (root.deviceSync)
            entries.push(e("devicesync", "DeviceSyncSettings", QT_TRANSLATE_NOOP("DeviceSyncSettings", "Turn on Device Sync"), "deviceSyncEnabledToggle"))
        if (root.deviceSync?.running) {
            entries = entries.concat([
                e("devicesync", "DeviceSyncSettings", QT_TRANSLATE_NOOP("DeviceSyncSettings", "My Devices"), "deviceSyncAddButton"),
                e("devicesync", "DeviceSyncSettings", QT_TRANSLATE_NOOP("DeviceSyncSettings", "Receive mode"), "deviceSyncReceiveSection", QT_TRANSLATE_NOOP("DeviceSyncSettings", "Receive from Others"))
            ])
        }
        if (settingsBackend.ocrSettingsVisible) {
            entries.push(e("ocr", "OCRSettings", QT_TRANSLATE_NOOP("OCRSettings", "After OCR Recognition"), "ocrBehaviorGroup"))
        }
        return entries
    }

    function matches(needle, texts) {
        for (var i = 0; i < texts.length; i++) {
            if (texts[i] && texts[i].toLocaleLowerCase().indexOf(needle) >= 0)
                return true
        }
        return false
    }

    function runSearch() {
        // Not `searching`: inside onQueryChanged that binding may still be stale.
        if (query.length === 0) {
            searchResults = []
            return
        }
        var needle = query.toLocaleLowerCase()
        var results = []
        // Pages by name.
        for (var p = 0; p < pages.length; p++) {
            if (matches(needle, [pages[p].label]))
                results.push({ page: pages[p].key, target: "", label: pages[p].label, detail: qsTr("Page") })
        }
        // Settings by label, section or page; English source text matches too.
        var index = searchIndex()
        for (var i = 0; i < index.length; i++) {
            var item = index[i]
            var page = pageLabel(item.page)
            if (page.length === 0)
                continue
            var label = qsTranslate(item.context, item.source)
            var section = item.section.length > 0 ? qsTranslate(item.context, item.section) : ""
            if (matches(needle, [label, item.source, section, item.section, page])) {
                results.push({ page: item.page, target: item.target, label: label,
                               detail: section.length > 0 ? page + " › " + section : page })
            }
        }
        // Hotkeys by action name.
        var hotkeysLabel = pageLabel("hotkeys")
        var categories = settingsBackend.hotkeyCategories()
        for (var c = 0; c < categories.length; c++) {
            var hotkeys = settingsBackend.hotkeysForCategory(categories[c].category)
            for (var h = 0; h < hotkeys.length; h++) {
                if (matches(needle, [hotkeys[h].name])) {
                    results.push({ page: "hotkeys", target: "hotkeyRow_" + hotkeys[h].action,
                                   label: hotkeys[h].name,
                                   detail: hotkeys[h].keySequence.length > 0
                                       ? hotkeysLabel + " · " + hotkeys[h].keySequence : hotkeysLabel })
                }
            }
        }
        searchResults = results
        resultsList.currentIndex = results.length > 0 ? 0 : -1
    }

    function openResult(index) {
        if (index < 0 || index >= searchResults.length)
            return
        resultsList.currentIndex = index
        var result = searchResults[index]
        for (var i = 0; i < pages.length; i++) {
            if (pages[i].key === result.page)
                currentIndex = i
        }
        settingRequested(result.page, result.target)
    }

    onQueryChanged: runSearch()

    Connections {
        target: root.deviceSync ?? null
        function onRunningChanged() { if (root.searching) root.runSearch() }
    }

    color: ComponentTokens.settingsSidebarBg

    Text {
        id: brand
        visible: root.height >= 520
        anchors.left: parent.left
        anchors.leftMargin: SemanticTokens.spacing16
        height: visible ? 56 : 0
        verticalAlignment: Text.AlignVCenter
        text: "SnapTray"
        font.family: SemanticTokens.fontFamily
        font.pixelSize: SemanticTokens.fontSizeH2
        font.weight: Font.Bold
        color: SemanticTokens.textPrimary
    }

    Rectangle {
        id: searchBox
        objectName: "settingsSearchBox"
        anchors.top: brand.bottom
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.topMargin: brand.visible ? 0 : SemanticTokens.spacing12
        anchors.leftMargin: SemanticTokens.spacing12
        anchors.rightMargin: SemanticTokens.spacing12
        height: 32
        radius: SemanticTokens.radiusMedium
        color: ComponentTokens.settingsRaised
        border.width: searchInput.activeFocus ? ComponentTokens.focusRingWidth : 1
        border.color: searchInput.activeFocus ? ComponentTokens.focusRingColor : ComponentTokens.settingsControlEdge

        TextInput {
            id: searchInput
            objectName: "settingsSearchInput"
            anchors.left: parent.left
            anchors.right: clearButton.visible ? clearButton.left : parent.right
            anchors.leftMargin: 10
            anchors.rightMargin: 6
            anchors.verticalCenter: parent.verticalCenter
            color: SemanticTokens.textPrimary
            selectionColor: ComponentTokens.inputSelectionBackground
            selectedTextColor: ComponentTokens.inputSelectionText
            font.pixelSize: SemanticTokens.fontSizeBody
            font.family: SemanticTokens.fontFamily
            clip: true
            selectByMouse: true
            activeFocusOnTab: true

            Accessible.role: Accessible.EditableText
            Accessible.name: qsTr("Search settings")
            Accessible.searchEdit: true

            Keys.onPressed: function(event) {
                // Let the input method navigate candidates and commit or cancel preedit.
                if (inputMethodComposing) return
                if (event.key === Qt.Key_Escape && text.length > 0) {
                    root.clearSearch()
                } else if (resultsList.count === 0) {
                    return
                } else if (event.key === Qt.Key_Down || event.key === Qt.Key_Up) {
                    const delta = event.key === Qt.Key_Down ? 1 : -1
                    resultsList.currentIndex = Math.max(0, Math.min(resultsList.count - 1,
                                                                   resultsList.currentIndex + delta))
                } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                    if (!event.isAutoRepeat) root.openResult(resultsList.currentIndex)
                } else {
                    return
                }
                event.accepted = true
            }

            Text {
                anchors.fill: parent
                verticalAlignment: Text.AlignVCenter
                visible: searchInput.text.length === 0
                text: qsTr("Search settings")
                color: SemanticTokens.textSecondary
                font: searchInput.font
                elide: Text.ElideRight
            }
        }

        Rectangle {
            id: clearButton
            objectName: "settingsSearchClear"
            visible: searchInput.text.length > 0
            anchors.right: parent.right
            anchors.rightMargin: 4
            anchors.verticalCenter: parent.verticalCenter
            width: ComponentTokens.compactButtonTarget
            height: width
            radius: width / 2
            color: clearMouse.pressed ? ComponentTokens.buttonGhostBackgroundPressed
                 : clearMouse.containsMouse ? ComponentTokens.buttonGhostBackgroundHover : "transparent"
            activeFocusOnTab: visible
            function clearAndFocus() {
                root.clearSearch()
                searchInput.forceActiveFocus()
            }
            Keys.onSpacePressed: clearAndFocus()
            Keys.onReturnPressed: clearAndFocus()
            Keys.onEnterPressed: clearAndFocus()
            FocusFrame { showFocus: clearButton.activeFocus }
            Accessible.role: Accessible.Button
            Accessible.name: qsTr("Clear search")
            Accessible.onPressAction: clearAndFocus()

            SvgIcon {
                anchors.centerIn: parent
                source: "qrc:/icons/icons/close.svg"
                iconSize: 12
                color: SemanticTokens.iconColor
            }

            MouseArea {
                id: clearMouse
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: CursorTokens.clickable
                onClicked: clearButton.clearAndFocus()
            }
        }
    }

    ListView {
        id: resultsList
        objectName: "settingsSearchResults"
        anchors.top: searchBox.bottom
        anchors.topMargin: 8
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        visible: root.searching
        clip: true
        model: root.searchResults
        boundsBehavior: Flickable.StopAtBounds
        Accessible.role: Accessible.List
        Accessible.name: qsTr("Search results")

        delegate: Rectangle {
            id: resultItem
            required property int index
            required property var modelData
            width: resultsList.width
            height: resultColumn.implicitHeight + 12
            color: "transparent"

            Rectangle {
                anchors.fill: parent
                anchors.leftMargin: 4
                anchors.rightMargin: 8
                radius: SemanticTokens.radiusSmall
                color: resultsList.currentIndex === resultItem.index
                    ? ComponentTokens.settingsSidebarActiveItem
                    : resultMouse.containsMouse ? ComponentTokens.settingsSidebarHoverItem : "transparent"
            }

            Column {
                id: resultColumn
                x: 16
                anchors.verticalCenter: parent.verticalCenter
                width: parent.width - 28
                spacing: 1
                Text {
                    width: parent.width
                    text: resultItem.modelData.label
                    color: SemanticTokens.textPrimary
                    font.pixelSize: SemanticTokens.fontSizeBody
                    font.family: SemanticTokens.fontFamily
                    wrapMode: Text.Wrap
                }
                Text {
                    width: parent.width
                    text: resultItem.modelData.detail
                    color: SemanticTokens.textSecondary
                    font.pixelSize: SemanticTokens.fontSizeCaption
                    font.family: SemanticTokens.fontFamily
                    elide: Text.ElideRight
                }
            }

            Accessible.role: Accessible.ListItem
            Accessible.name: modelData.label
            Accessible.description: modelData.detail
            Accessible.selected: resultsList.currentIndex === index
            Accessible.onPressAction: root.openResult(index)

            MouseArea {
                id: resultMouse
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: CursorTokens.clickable
                onClicked: root.openResult(resultItem.index)
            }
        }

        Text {
            objectName: "settingsSearchEmpty"
            visible: root.searching && resultsList.count === 0
            x: 16
            y: 8
            width: parent.width - 28
            text: qsTr("No settings match “%1”").arg(root.query)
            color: SemanticTokens.textSecondary
            font.pixelSize: SemanticTokens.fontSizeBody
            font.family: SemanticTokens.fontFamily
            wrapMode: Text.Wrap
        }
    }

    ListView {
        id: navList
        anchors.top: searchBox.bottom
        anchors.topMargin: 8
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        visible: !root.searching
        interactive: contentHeight > height
        clip: true
        currentIndex: root.currentIndex
        Accessible.role: Accessible.PageTabList
        keyNavigationEnabled: true
        activeFocusOnTab: true

        model: root.pages

        delegate: Item {
            id: navItem
            width: navList.width
            height: Math.max(root.itemHeight, pageText.implicitHeight + SemanticTokens.spacing12) + (startsGroup ? root.dividerSpace : 0)

            required property int index
            required property var modelData

            readonly property string label: modelData.label
            readonly property bool isActive: root.currentIndex === index
            // The first item of a later group draws the divider above itself.
            readonly property bool startsGroup: index > 0 && root.pages[index - 1].group !== modelData.group
            property alias focusArea: hoverArea

            Rectangle {
                objectName: "settingsSidebarDivider"
                visible: navItem.startsGroup
                x: 12
                y: Math.floor((root.dividerSpace - height) / 2)
                width: parent.width - 24
                height: 1
                color: SemanticTokens.borderDefault
            }

            Item {
                id: itemBody
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: navItem.height - (navItem.startsGroup ? root.dividerSpace : 0)

                Rectangle {
                    id: highlight
                    anchors.fill: parent
                    anchors.leftMargin: SemanticTokens.spacing12
                    anchors.rightMargin: SemanticTokens.spacing12
                    anchors.topMargin: SemanticTokens.spacing2
                    anchors.bottomMargin: SemanticTokens.spacing2
                    radius: SemanticTokens.radiusMedium
                    color: navItem.isActive ? ComponentTokens.settingsSidebarActiveItem
                        : hoverArea.containsMouse ? ComponentTokens.settingsSidebarHoverItem : "transparent"

                    Rectangle {
                        visible: navItem.isActive
                        anchors.left: parent.left
                        anchors.verticalCenter: parent.verticalCenter
                        width: 3
                        height: parent.height - SemanticTokens.spacing12
                        radius: width / 2
                        color: ComponentTokens.settingsSelectionInk
                    }

                    FocusFrame {
                        showFocus: hoverArea.activeFocus
                        extraRadius: highlight.radius
                    }
                }

                SvgIcon {
                    id: pageIcon
                    anchors.left: highlight.left
                    anchors.leftMargin: SemanticTokens.spacing8
                    anchors.verticalCenter: parent.verticalCenter
                    iconSize: 16
                    visible: navItem.modelData.key !== "about"
                    source: visible ? "qrc:/icons/icons/" + root.pageIcons[navItem.modelData.key] + ".svg" : ""
                    color: pageText.color
                    Accessible.ignored: true
                }

                Text {
                    anchors.centerIn: pageIcon
                    visible: !pageIcon.visible
                    text: "ⓘ"
                    font.pixelSize: 16
                    color: pageText.color
                    Accessible.ignored: true
                }

                Text {
                    id: pageText
                    anchors.left: pageIcon.right
                    anchors.leftMargin: SemanticTokens.spacing8
                    anchors.right: highlight.right
                    anchors.rightMargin: SemanticTokens.spacing8
                    anchors.verticalCenter: parent.verticalCenter
                    text: navItem.label
                    color: navItem.isActive ? ComponentTokens.settingsSelectionInk : SemanticTokens.textPrimary
                    font.pixelSize: SemanticTokens.fontSizeBody
                    font.weight: navItem.isActive ? Font.DemiBold : Font.Normal
                    font.family: SemanticTokens.fontFamily
                    wrapMode: Text.Wrap
                }

                MouseArea {
                    id: hoverArea
                    objectName: "settingsSidebarItem_" + navItem.modelData.key
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: CursorTokens.clickable
                    focus: true

                    // A page tab (#238): VoiceOver reads which page is open and
                    // can switch pages with its press action.
                    Accessible.role: Accessible.PageTab
                    Accessible.name: navItem.label
                    Accessible.checkable: true
                    Accessible.checked: navItem.isActive
                    Accessible.onPressAction: {
                        forceActiveFocus()
                        root.currentIndex = navItem.index
                    }

                    onClicked: {
                        forceActiveFocus()
                        root.currentIndex = navItem.index
                    }
                    Keys.onSpacePressed: root.currentIndex = navItem.index
                    Keys.onReturnPressed: root.currentIndex = navItem.index
                    Keys.onDownPressed: {
                        var nextIndex = navItem.index + 1
                        if (nextIndex < navList.count) {
                            root.currentIndex = nextIndex
                            navList.currentIndex = nextIndex
                            var nextItem = navList.itemAtIndex(nextIndex)
                            if (nextItem) nextItem.focusArea.forceActiveFocus()
                        }
                    }
                    Keys.onUpPressed: {
                        var prevIndex = navItem.index - 1
                        if (prevIndex >= 0) {
                            root.currentIndex = prevIndex
                            navList.currentIndex = prevIndex
                            var prevItem = navList.itemAtIndex(prevIndex)
                            if (prevItem) prevItem.focusArea.forceActiveFocus()
                        }
                    }
                }
            }
        }
    }
}
