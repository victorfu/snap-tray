import QtQuick
import SnapTrayQml

/**
 * SettingsToggle: Toggle switch row for boolean settings.
 *
 * Displays a label with a custom animated toggle switch. Includes optional
 * description text below the row.
 */
Column {
    id: root

    property string label: ""
    property string description: ""
    property bool checked: false
    property bool trailingSwitch: false
    property string resetKey: ""
    property bool searchHighlight: false

    signal toggled(bool checked)

    function activateToggle() {
        if (!root.enabled)
            return

        toggleArea.forceActiveFocus()
        root.toggled(!root.checked)
    }

    width: parent ? parent.width - parent.leftPadding - parent.rightPadding : 0
    spacing: 0

    SettingsRow {
        id: settingsRow
        label: root.label
        labelWidth: root.trailingSwitch ? Math.max(0, width - track.width) : preferredLabelWidth
        width: root.width
        resetKey: root.resetKey
        resetFocusTarget: toggleArea
        searchHighlight: root.searchHighlight

        Item {
            width: parent.width
            height: parent.height

            // Toggle track
            Rectangle {
                id: track
                objectName: "settingsToggleTrack"
                opacity: root.enabled ? 1 : 0.45
                anchors.verticalCenter: parent.verticalCenter
                width: ComponentTokens.toggleWidth
                height: ComponentTokens.toggleHeight
                radius: ComponentTokens.toggleHeight / 2
                color: root.checked ? ComponentTokens.settingsControlFill : ComponentTokens.settingsControlEdge

                Behavior on color {
                    ColorAnimation { duration: SemanticTokens.durationFast }
                }

                // Toggle knob
                Rectangle {
                    id: knob
                    objectName: "settingsToggleKnob"
                    width: ComponentTokens.toggleKnobSize
                    height: ComponentTokens.toggleKnobSize
                    radius: ComponentTokens.toggleKnobRadius
                    color: SemanticTokens.isDarkMode ? ComponentTokens.settingsWorkspace : ComponentTokens.toggleKnob
                    anchors.verticalCenter: parent.verticalCenter
                    x: root.checked ? (track.width - knob.width - ComponentTokens.toggleKnobInset) : ComponentTokens.toggleKnobInset

                    Behavior on x {
                        enabled: !SemanticTokens.reducedMotion
                        NumberAnimation { duration: SemanticTokens.durationFast; easing.type: Easing.InOutCubic }
                    }
                }

                FocusFrame {
                    showFocus: toggleArea.activeFocus
                    extraRadius: track.radius
                }
            }

            MouseArea {
                id: toggleArea
                anchors.fill: parent
                cursorShape: CursorTokens.clickable
                activeFocusOnTab: root.enabled

                Accessible.role: Accessible.CheckBox
                Accessible.name: root.label
                Accessible.description: root.description
                Accessible.checked: root.checked
                Accessible.onPressAction: root.activateToggle()
                Accessible.onToggleAction: root.activateToggle()

                onClicked: root.activateToggle()
                Keys.onSpacePressed: function(event) {
                    if (!event.isAutoRepeat)
                        root.activateToggle()
                    event.accepted = true
                }
            }
        }
    }

    // Optional description
    Text {
        text: root.description
        color: SemanticTokens.textSecondary
        font.pixelSize: SemanticTokens.fontSizeCaption
        font.family: SemanticTokens.fontFamily
        font.letterSpacing: SemanticTokens.letterSpacingDefault
        visible: root.description.length > 0
        leftPadding: root.trailingSwitch ? 0 : settingsRow.effectiveLabelWidth
        topPadding: 2
        width: root.width
        wrapMode: Text.WordWrap
    }
}
