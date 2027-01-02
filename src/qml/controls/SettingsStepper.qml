pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import SnapTrayQml

SettingsRow {
    id: row
    required property int value
    required property int from
    required property int to
    property string suffix: ""
    signal moved(int value)

    SpinBox {
        id: stepper
        objectName: "settingsStepperInput"
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        width: Math.min(parent.width, 128)
        height: ComponentTokens.inputHeight
        from: row.from
        to: row.to
        value: row.value
        activeFocusOnTab: true
        // The value with its unit, as SettingsSlider does (#248): the bare
        // number would be read as "5" instead of "5%".
        Accessible.name: row.label + ", " + stepper.displayText
        onValueModified: row.moved(value)
        textFromValue: (v, locale) => v.toLocaleString(locale, 'f', 0) + row.suffix
        Keys.onLeftPressed: row.moved(Math.max(from, value - 1))
        Keys.onRightPressed: row.moved(Math.min(to, value + 1))

        background: Rectangle {
            color: ComponentTokens.settingsRaised
            radius: SemanticTokens.radiusMedium
            border.color: ComponentTokens.settingsControlEdge
        }
        contentItem: Text {
            text: stepper.displayText
            color: SemanticTokens.textPrimary
            font.family: SemanticTokens.fontFamily
            font.pixelSize: SemanticTokens.fontSizeBody
            verticalAlignment: Text.AlignVCenter
            horizontalAlignment: Text.AlignHCenter
        }
        component Indicator: Rectangle {
            required property string symbol
            required property bool highlighted
            implicitWidth: stepper.height
            height: stepper.height
            color: highlighted ? ComponentTokens.buttonGhostBackgroundHover : "transparent"
            radius: SemanticTokens.radiusMedium
            Text {
                anchors.centerIn: parent
                text: parent.symbol
                font.pixelSize: SemanticTokens.fontSizeH3
                color: parent.enabled ? SemanticTokens.textPrimary : SemanticTokens.textTertiary
            }
        }
        down.indicator: Indicator {
            symbol: "−"
            highlighted: stepper.down.hovered || stepper.down.pressed
        }
        up.indicator: Indicator {
            x: stepper.width - width
            symbol: "+"
            highlighted: stepper.up.hovered || stepper.up.pressed
        }
        FocusFrame { showFocus: stepper.activeFocus }
    }
}
