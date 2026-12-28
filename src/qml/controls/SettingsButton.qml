import QtQuick
import SnapTrayQml

/**
 * SettingsButton: Styled button with primary and secondary variants.
 *
 * Primary uses accent color background, secondary uses elevated surface with border.
 * Includes hover/press state animations.
 */
Rectangle {
    id: root

    property string text: ""
    property bool primary: false
    property int activationReason: Qt.OtherFocusReason

    signal clicked()

    function activate(reason: int) {
        if (!enabled) return
        activationReason = reason
        clicked()
    }

    activeFocusOnTab: root.enabled

    Accessible.role: Accessible.Button
    Accessible.name: root.text
    Accessible.onPressAction: root.activate(Qt.ShortcutFocusReason)

    width: buttonText.implicitWidth + 32
    height: 32
    radius: SemanticTokens.radiusMedium
    color: {
        if (!root.enabled) return ComponentTokens.buttonDisabledBackground
        if (mouseArea.pressed) return root.primary
            ? ComponentTokens.buttonPrimaryBackgroundPressed
            : ComponentTokens.buttonSecondaryBackgroundPressed
        if (mouseArea.containsMouse) return root.primary
            ? ComponentTokens.buttonPrimaryBackgroundHover
            : ComponentTokens.buttonSecondaryBackgroundHover
        return root.primary
            ? ComponentTokens.buttonPrimaryBackground
            : ComponentTokens.buttonSecondaryBackground
    }

    border.width: root.primary ? 0 : 1
    border.color: !root.enabled ? ComponentTokens.buttonDisabledBorder
        : root.primary ? "transparent" : ComponentTokens.buttonSecondaryBorder

    Behavior on color {
        ColorAnimation { duration: SemanticTokens.durationFast }
    }

    Text {
        id: buttonText
        anchors.centerIn: parent
        text: root.text
        color: !root.enabled ? ComponentTokens.buttonDisabledText
            : root.primary
                ? ComponentTokens.buttonPrimaryText
                : ComponentTokens.buttonSecondaryText
        font.pixelSize: SemanticTokens.fontSizeBody
        font.family: SemanticTokens.fontFamily
        font.weight: Font.Medium
        font.letterSpacing: SemanticTokens.letterSpacingDefault
    }

    FocusFrame {
        showFocus: root.activeFocus
        extraRadius: root.radius
    }

    MouseArea {
        id: mouseArea
        anchors.fill: parent
        enabled: root.enabled
        cursorShape: root.enabled ? CursorTokens.clickable : CursorTokens.defaultCursor
        hoverEnabled: true
        onClicked: {
            root.forceActiveFocus()
            root.activate(Qt.MouseFocusReason)
        }
    }

    Keys.onSpacePressed: root.activate(Qt.ShortcutFocusReason)
    Keys.onReturnPressed: root.activate(Qt.ShortcutFocusReason)
}
