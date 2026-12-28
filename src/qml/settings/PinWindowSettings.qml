import QtQuick
import QtQuick.Controls.Basic
import SnapTrayQml

/**
 * PinWindowSettings (#227): how new pins look and how far each zoom or opacity step goes.
 */
Flickable {
    id: root
    clip: true
    contentHeight: content.height
    boundsBehavior: Flickable.StopAtBounds
    ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

    Column {
        id: content
        width: root.width
        padding: ComponentTokens.settingsContentPadding
        spacing: ComponentTokens.settingsColumnSpacing

        SettingsPageHeader {
            title: qsTr("Pin Windows")
            description: qsTr("How new pins look, and how much each zoom or opacity step changes.")
        }

        Rectangle {
            width: parent.width - 2 * parent.padding
            readonly property int previewHeight: 144
            height: previewHeight
            radius: SemanticTokens.radiusMedium
            gradient: Gradient {
                orientation: Gradient.Horizontal
                GradientStop { position: 0; color: ComponentTokens.editorCanvas }
                GradientStop { position: 1; color: ComponentTokens.editorSelection }
            }

            Text {
                x: SemanticTokens.spacing12
                y: x
                text: qsTranslate("DeviceSyncCard", "Preview")
                font.family: SemanticTokens.fontFamily
                font.pixelSize: SemanticTokens.fontSizeCaption
                color: SemanticTokens.textSecondary
            }

            Image {
                objectName: "pinSample"
                anchors.centerIn: parent
                height: parent.height - SemanticTokens.spacing16 * 2
                width: height * 16 / 9
                source: "PreviewLake.jpg"
                sourceSize.width: 640
                opacity: settingsBackend.pinDefaultOpacity / 100
                HoverHandler { id: sampleHover }
                SvgIcon {
                    x: SemanticTokens.spacing8
                    y: x
                    iconSize: ComponentTokens.iconSizeMenu
                    color: "white"
                    source: "qrc:/icons/icons/pin.svg"
                }

                Rectangle {
                    objectName: "pinSampleToolbar"
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    anchors.margins: SemanticTokens.spacing8
                    visible: settingsBackend.pinShowHoverControls && sampleHover.hovered
                    radius: SemanticTokens.radiusMedium
                    color: ComponentTokens.panelGlassBackground
                    width: icons.width + SemanticTokens.spacing16
                    height: ComponentTokens.inputHeight
                    Row {
                        id: icons
                        anchors.centerIn: parent
                        spacing: SemanticTokens.spacing12
                        Repeater {
                            model: ["copy", "pin", "close"]
                            delegate: SvgIcon {
                                required property string modelData
                                source: "qrc:/icons/icons/" + modelData + ".svg"
                                iconSize: ComponentTokens.iconSizeMenu
                                color: SemanticTokens.iconColor
                            }
                        }
                    }
                }
            }
        }

        SettingsSection { title: qsTr("Appearance") }

        SettingsSlider {
            resetKey: "pinDefaultOpacity"
            objectName: "pinDefaultOpacitySlider"
            label: qsTr("Default opacity")
            value: settingsBackend.pinDefaultOpacity
            from: 10
            to: 100
            suffix: "%"
            onMoved: function(value) { settingsBackend.pinDefaultOpacity = value }
        }

        SettingsToggle {
            resetKey: "pinShowHoverControls"
            objectName: "pinHoverControlsToggle"
            label: qsTr("Show controls on hover")
            checked: settingsBackend.pinShowHoverControls
            onToggled: function(checked) { settingsBackend.pinShowHoverControls = checked }
        }

        SettingsToggle {
            resetKey: "pinProtectUnsavedEdits"
            objectName: "pinProtectUnsavedEditsToggle"
            label: qsTr("Confirm before closing edited pins")
            checked: settingsBackend.pinProtectUnsavedEdits
            onToggled: function(checked) { settingsBackend.pinProtectUnsavedEdits = checked }
        }

        SettingsSection { title: qsTr("Steps") }

        SettingsStepper {
            resetKey: "pinOpacityStep"
            objectName: "pinOpacityStepSlider"
            label: qsTr("Opacity step")
            value: settingsBackend.pinOpacityStep
            from: 1
            to: 20
            suffix: "%"
            onMoved: function(value) { settingsBackend.pinOpacityStep = value }
        }

        SettingsStepper {
            resetKey: "pinZoomStep"
            objectName: "pinZoomStepSlider"
            label: qsTr("Zoom step")
            value: settingsBackend.pinZoomStep
            from: 1
            to: 20
            suffix: "%"
            onMoved: function(value) { settingsBackend.pinZoomStep = value }
        }

        ToolbarSettings {
            backend: settingsBackend
            viewport: root
            pin: true
        }
    }
}
