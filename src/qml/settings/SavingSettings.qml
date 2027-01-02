import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import SnapTrayQml

/**
 * SavingSettings (#227): where files go, their names, the watermark on them,
 * and how many screenshots the Library keeps. Was the Files and Watermark pages.
 */
Flickable {
    id: root
    clip: true

    // Let the next reveal tick measure the newly opened rows.
    function expandForSearch(target) {
        if (!locations.expanded && ["screenshotPath", "screenshotPathPicker", "recordingPath",
                                    "filenameTemplate"].includes(target)) {
            locations.expanded = true
            return true
        }
        if (!watermark.expanded && target.startsWith("watermark")) {
            watermark.expanded = true
            return true
        }
        return false
    }

    component Disclosure: AbstractButton {
        id: disclosure
        property bool expanded: false
        property bool section: false
        required property string title
        width: parent.width - 2 * ComponentTokens.settingsContentPadding
        height: Math.max(ComponentTokens.inputHeight, implicitContentHeight + SemanticTokens.spacing8)
        activeFocusOnTab: true
        Accessible.name: title
        Accessible.expandable: true
        Accessible.expanded: expanded
        leftPadding: SemanticTokens.spacing12
        rightPadding: ComponentTokens.inputHeight
        onClicked: expanded = !expanded
        Keys.onReturnPressed: click()
        Keys.onEnterPressed: click()
        contentItem: Text {
            text: disclosure.title
            color: disclosure.section ? ComponentTokens.settingsSectionText : SemanticTokens.textPrimary
            font.family: SemanticTokens.fontFamily
            font.pixelSize: SemanticTokens.fontSizeH3
            font.weight: Font.Medium
            verticalAlignment: Text.AlignVCenter
            wrapMode: Text.Wrap
        }
        background: Rectangle {
            radius: SemanticTokens.radiusMedium
            color: disclosure.hovered ? ComponentTokens.buttonGhostBackgroundHover
                : disclosure.expanded ? ComponentTokens.settingsSidebarActiveItem : ComponentTokens.settingsCard
            border.color: ComponentTokens.settingsDivider
            FocusFrame { showFocus: disclosure.visualFocus }
        }
        SvgIcon {
            anchors.right: parent.right
            anchors.rightMargin: SemanticTokens.spacing12
            anchors.verticalCenter: parent.verticalCenter
            source: "qrc:/icons/icons/chevron-right.svg"
            rotation: disclosure.expanded ? 90 : 0
            iconSize: ComponentTokens.iconSizeMenu
            color: SemanticTokens.iconColor
        }
    }

    contentHeight: content.height
    boundsBehavior: Flickable.StopAtBounds
    ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

    Column {
        id: content
        width: Math.min(root.width, ComponentTokens.settingsMaxContentWidth + 2 * ComponentTokens.settingsContentPadding)
        x: (root.width - width) / 2
        padding: ComponentTokens.settingsContentPadding
        spacing: ComponentTokens.settingsColumnSpacing

        SettingsPageHeader {
            title: qsTr("Saving")
            description: qsTr("Where screenshots and recordings are saved, how they are named, and the watermark added to them.")
        }

        Disclosure {
            id: locations
            objectName: "savingLocations"
            title: qsTr("Save Locations") + " · " + qsTr("Filename Format")
        }

        SettingsCard {
            id: locationsCard
            visible: locations.expanded
            SettingsPathPicker {
                resetKey: "screenshotPath"
                objectName: "screenshotPathPicker"
                label: qsTr("Screenshots")
                path: settingsBackend.screenshotPath
                onBrowseClicked: settingsBackend.browseScreenshotPath()
            }

            SettingsPathPicker {
                resetKey: "recordingPath"
                label: qsTr("Recordings")
                visible: settingsBackend.recordingSupported
                path: settingsBackend.recordingPath
                onBrowseClicked: settingsBackend.browseRecordingPath()
            }

            SettingsSection { title: qsTr("Filename Format") }

            SettingsRow {
                resetKey: "filenameTemplate"
                label: qsTr("Template")

                Rectangle {
                    width: parent ? parent.width : 200
                    height: 30
                    radius: ComponentTokens.inputRadius
                    color: ComponentTokens.settingsRaised
                    border.width: 1
                    border.color: templateInput.activeFocus
                        ? ComponentTokens.focusRingColor
                        : ComponentTokens.settingsControlEdge
                    anchors.verticalCenter: parent ? parent.verticalCenter : undefined

                    TextInput {
                        id: templateInput
                        activeFocusOnTab: true
                        Accessible.role: Accessible.EditableText
                        Accessible.name: qsTr("Template")
                        anchors.fill: parent
                        anchors.leftMargin: 8
                        anchors.rightMargin: 8
                        verticalAlignment: TextInput.AlignVCenter
                        text: settingsBackend.filenameTemplate
                        color: SemanticTokens.textPrimary
                        selectionColor: ComponentTokens.inputSelectionBackground
                        selectedTextColor: ComponentTokens.inputSelectionText
                        font.pixelSize: SemanticTokens.fontSizeBody
                        font.family: SemanticTokens.fontFamily
                        font.letterSpacing: SemanticTokens.letterSpacingDefault
                        clip: true
                        selectByMouse: true
                        onTextChanged: settingsBackend.filenameTemplate = text
                    }
                }
            }

            Text {
                width: locationsCard.contentWidth
                text: qsTr("Tokens: {prefix} {type} {w} {h} {monitor} {windowTitle} {appName} {regionIndex} {ext} {#}\nDate tokens: {yyyyMMdd_HHmmss}, {yyyy-MM-dd_HH-mm-ss}, or {date}")
                color: SemanticTokens.textSecondary
                font.pixelSize: SemanticTokens.fontSizeCaption
                font.family: SemanticTokens.fontFamily
                font.letterSpacing: SemanticTokens.letterSpacingDefault
                wrapMode: Text.Wrap
            }

            Text {
                width: locationsCard.contentWidth
                text: qsTr("Preview: ") + settingsBackend.filenamePreview
                textFormat: Text.PlainText
                color: settingsBackend.filenameUsesFallback ? SemanticTokens.textWarning : ComponentTokens.settingsSelectionInk
                font.pixelSize: SemanticTokens.fontSizeCaption
                font.family: SemanticTokens.fontFamily
                font.letterSpacing: SemanticTokens.letterSpacingDefault
                wrapMode: Text.Wrap
            }

            Text {
                objectName: "filenameFallbackNotice"
                visible: settingsBackend.filenameUsesFallback
                width: locationsCard.contentWidth
                text: qsTr("Invalid template. The default filename will be used.")
                color: SemanticTokens.textWarning
                font.family: SemanticTokens.fontFamily
                font.pixelSize: SemanticTokens.fontSizeBody
                wrapMode: Text.Wrap
            }

        }

        SettingsSection { iconSource: "qrc:/icons/icons/save.svg"; title: qsTr("Save Behavior") }

        SettingsCard {
            SettingsToggle {
                trailingSwitch: true
                resetKey: "autoSaveScreenshots"
                label: qsTr("Auto-save screenshots")
                checked: settingsBackend.autoSaveScreenshots
                onToggled: function(checked) { settingsBackend.autoSaveScreenshots = checked }
            }

            SettingsToggle {
                trailingSwitch: true
                resetKey: "autoSaveRecordings"
                label: qsTr("Auto-save recordings")
                visible: settingsBackend.recordingSupported
                checked: settingsBackend.autoSaveRecordings
                onToggled: function(checked) { settingsBackend.autoSaveRecordings = checked }
            }

            SettingsToggle {
                trailingSwitch: true
                resetKey: "useLastScreenshotSaveLocation"
                objectName: "rememberLastFolderToggle"
                label: qsTr("Remember last folder")
                description: qsTr("When saving an image manually, the dialog opens in the folder of the last successful save. Auto-save still uses the Screenshots folder above.")
                checked: settingsBackend.useLastScreenshotSaveLocation
                onToggled: function(checked) { settingsBackend.useLastScreenshotSaveLocation = checked }
            }
        }

        Disclosure {
            id: watermark
            objectName: "watermarkDisclosure"
            title: qsTr("Watermark")
            section: true
            expanded: true
        }

        GridLayout {
            id: watermarkLayout
            readonly property int maxPreviewWidth: 400
            readonly property int sideBySideWidth: 620
            visible: watermark.expanded
            width: parent.width - 2 * parent.padding
            columns: width >= sideBySideWidth ? 2 : 1
            columnSpacing: SemanticTokens.spacing16
            rowSpacing: SemanticTokens.spacing8

            Column {
                Layout.fillWidth: true
                Layout.preferredWidth: watermarkLayout.width * 0.55
                spacing: SemanticTokens.spacing4

                SettingsToggle {
                    resetKey: "watermarkEnabled"
                    objectName: "watermarkImagesToggle"
                    label: qsTr("Apply to images")
                    checked: settingsBackend.watermarkEnabled
                    onToggled: function(checked) { settingsBackend.watermarkEnabled = checked }
                }

                SettingsToggle {
                    resetKey: "watermarkApplyToRecording"
                    label: qsTr("Apply to recordings")
                    visible: settingsBackend.recordingSupported
                    checked: settingsBackend.watermarkApplyToRecording
                    onToggled: function(checked) { settingsBackend.watermarkApplyToRecording = checked }
                }

                SettingsPathPicker {
                    objectName: "watermarkImage"
                    label: qsTr("Image")
                    path: settingsBackend.watermarkImagePath
                    onBrowseClicked: settingsBackend.browseWatermarkImage()
                }

                SettingsSlider {
                    resetKey: "watermarkScale"
                    label: qsTr("Scale")
                    value: settingsBackend.watermarkScale
                    from: 10
                    to: 200
                    suffix: "%"
                    onMoved: function(value) { settingsBackend.watermarkScale = value }
                }

                SettingsSlider {
                    resetKey: "watermarkOpacity"
                    label: qsTr("Opacity")
                    value: settingsBackend.watermarkOpacity
                    from: 10
                    to: 100
                    suffix: "%"
                    onMoved: function(value) { settingsBackend.watermarkOpacity = value }
                }

                SettingsSlider {
                    resetKey: "watermarkMargin"
                    objectName: "watermarkMarginSlider"
                    label: qsTr("Margin")
                    value: settingsBackend.watermarkMargin
                    from: 0
                    to: 100
                    suffix: " px"
                    onMoved: function(value) { settingsBackend.watermarkMargin = value }
                }

                SettingsCombo {
                    resetKey: "watermarkPosition"
                    label: qsTr("Position")
                    model: [
                        { text: qsTr("Top-Left"), value: 0 },
                        { text: qsTr("Top-Right"), value: 1 },
                        { text: qsTr("Bottom-Left"), value: 2 },
                        { text: qsTr("Bottom-Right"), value: 3 }
                    ]
                    currentIndex: settingsBackend.watermarkPosition
                    onActivated: function(index) { settingsBackend.watermarkPosition = index }
                }
            }

            Column {
                Layout.fillWidth: true
                Layout.preferredWidth: watermarkLayout.width * 0.45
                Layout.maximumWidth: watermarkLayout.maxPreviewWidth
                Layout.alignment: Qt.AlignCenter
                spacing: SemanticTokens.spacing8

                Image {
                    id: sample
                    width: parent.width
                    height: width * 9 / 16
                    source: "PreviewLake.jpg"
                    sourceSize.width: 800
                    clip: true

                    // A fixed logical capture size keeps margin and image size
                    // in the same coordinate system as WatermarkRenderer.
                    readonly property int captureWidth: 1280
                    readonly property real ratio: width / captureWidth
                    Image {
                        id: mark
                        objectName: "watermarkSample"
                        source: settingsBackend.watermarkPreviewUrl
                        visible: status === Image.Ready
                        readonly property real inset: settingsBackend.watermarkMargin * sample.ratio
                        readonly property bool atRight: settingsBackend.watermarkPosition % 2 === 1
                        readonly property bool atBottom: settingsBackend.watermarkPosition >= 2
                        width: Math.round(implicitWidth * settingsBackend.watermarkScale / 100) * sample.ratio
                        height: Math.round(implicitHeight * settingsBackend.watermarkScale / 100) * sample.ratio
                        x: atRight ? sample.width - width - inset : inset
                        y: atBottom ? sample.height - height - inset : inset
                        opacity: settingsBackend.watermarkOpacity / 100
                        fillMode: Image.PreserveAspectFit
                        mipmap: true
                    }
                }

                Text {
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: mark.visible ? qsTranslate("SnapTray::DeviceSyncController", "Preview") : qsTr("No image")
                    color: SemanticTokens.textSecondary
                    font.pixelSize: SemanticTokens.fontSizeCaption
                    font.family: SemanticTokens.fontFamily
                }
            }
        }

        SettingsSection { iconSource: "qrc:/icons/icons/image.svg"; title: qsTr("Library") }

        SettingsCard {
            id: historyCard
            SettingsStepper {
                resetKey: "pinMaxCacheFiles"
                objectName: "libraryMaxScreenshotsSlider"
                label: qsTr("Screenshots kept in Library")
                value: settingsBackend.pinMaxCacheFiles
                from: 5
                to: 200
                onMoved: function(value) { settingsBackend.pinMaxCacheFiles = value }
            }

            Text {
                width: historyCard.contentWidth
                text: qsTr("When there are more, the oldest are removed from the Library. Files you saved stay where they are.")
                color: SemanticTokens.textSecondary
                font.pixelSize: SemanticTokens.fontSizeCaption
                font.family: SemanticTokens.fontFamily
                font.letterSpacing: SemanticTokens.letterSpacingDefault
                wrapMode: Text.Wrap
            }
        }
    }
}
