import QtQuick
import QtQuick.Controls.Basic
import SnapTrayQml

/**
 * SettingsSlider: Labeled slider with value display for numeric settings.
 *
 * Custom-styled slider using token colors. Displays current value with
 * optional suffix (e.g. "%").
 */
SettingsRow {
    id: root
    resetFocusTarget: slider

    property int value: 0
    property int from: 0
    property int to: 100
    property string suffix: ""
    property int stepSize: 1

    signal moved(int value)

    Slider {
        id: slider
        activeFocusOnTab: enabled
        objectName: "settingsSliderInput"
        anchors.verticalCenter: parent.verticalCenter
        width: parent.width - valueText.width - 8
        from: root.from
        to: root.to
        value: root.value
        stepSize: root.stepSize
        live: true

        Accessible.role: Accessible.Slider
        // The value with its unit (#248): the slider's own value is a bare
        // number, so "100" would be read instead of "100%".
        Accessible.name: root.label + ", " + valueText.text

        onMoved: {
            root.moved(Math.round(slider.value))
        }

        background: Rectangle {
            x: slider.leftPadding
            y: slider.topPadding + slider.availableHeight / 2 - height / 2
            width: slider.availableWidth
            height: ComponentTokens.sliderHeight
            radius: ComponentTokens.sliderHeight / 2
            color: ComponentTokens.settingsSliderTrack

            Rectangle {
                objectName: "settingsSliderFill"
                width: slider.visualPosition * parent.width
                height: parent.height
                radius: parent.radius
                color: ComponentTokens.settingsControlFill

                Behavior on width {
                    enabled: !slider.pressed && !SemanticTokens.reducedMotion
                    NumberAnimation { duration: SemanticTokens.durationFast; easing.type: Easing.InOutCubic }
                }
            }
        }

        handle: Rectangle {
            x: slider.leftPadding + slider.visualPosition * (slider.availableWidth) - width / 2
            y: slider.topPadding + slider.availableHeight / 2 - height / 2
            width: ComponentTokens.sliderKnobSize
            height: ComponentTokens.sliderKnobSize
            radius: ComponentTokens.sliderKnobSize / 2
            color: ComponentTokens.sliderKnob
            border.width: 1
            border.color: ComponentTokens.settingsControlEdge

            FocusFrame {
                showFocus: slider.activeFocus
                extraRadius: ComponentTokens.sliderKnobSize / 2
            }
        }
    }

    Text {
        id: valueText
        anchors.verticalCenter: parent.verticalCenter
        anchors.right: parent.right
        width: 50
        horizontalAlignment: Text.AlignRight
        text: root.value + root.suffix
        color: SemanticTokens.textSecondary
        font.pixelSize: SemanticTokens.fontSizeBody
        font.family: SemanticTokens.fontFamily
        font.letterSpacing: SemanticTokens.letterSpacingDefault
    }
}
