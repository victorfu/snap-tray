import QtQuick
import SnapTrayQml

Rectangle {
    id: root

    property string text: ""
    property string style: "secondary"  // "primary", "danger", "secondary", "ghost"
    property string feedbackText: ""
    property bool feedbackActive: false

    activeFocusOnTab: enabled
    Accessible.role: Accessible.Button
    Accessible.name: text
    Accessible.onPressAction: if (enabled) clicked()
    // Like a native button: Space activates on release, Return/Enter once per
    // press. Auto-repeat from a held key never activates again, so one long
    // press cannot both ask for and confirm a destructive action.
    property bool spaceArmed: false
    onActiveFocusChanged: if (!activeFocus) spaceArmed = false
    Keys.onPressed: function(event) {
        const space = event.key === Qt.Key_Space
        const confirm = event.key === Qt.Key_Return || event.key === Qt.Key_Enter
        if (!space && !confirm) return
        event.accepted = true
        if (event.isAutoRepeat || !enabled) return
        if (space) spaceArmed = true
        else clicked()
    }
    Keys.onReleased: function(event) {
        if (event.key !== Qt.Key_Space) return
        event.accepted = true
        if (event.isAutoRepeat) return
        const armed = spaceArmed
        spaceArmed = false
        if (armed && enabled) clicked()
    }
    FocusFrame { anchors.fill: parent; showFocus: root.activeFocus }

    signal clicked()

    width: implicitWidth
    height: 40
    implicitWidth: Math.max(80, label.implicitWidth + 24)
    radius: DesignSystem.radiusMedium

    // Switch both feedback colors in the same frame. Only animate regular interactions.
    color: enabled && feedbackActive ? SemanticTokens.statusSuccess : baseColor
    property color baseColor: !enabled ? ComponentTokens.buttonDisabledBackground
        : style === "primary" ? ComponentTokens.buttonPrimaryBackground
        : style === "danger" ? ComponentTokens.buttonDangerBackground
        : style === "ghost" ? ComponentTokens.buttonGhostBackground
        : ComponentTokens.buttonSecondaryBackground

    border.width: ["primary", "danger", "ghost"].includes(root.style) ? 0 : 1
    border.color: !root.enabled ? ComponentTokens.buttonDisabledBorder
        : feedbackActive ? SemanticTokens.statusSuccess
        : ComponentTokens.buttonSecondaryBorder

    // Animate pointer transitions only. A palette change must update the
    // background and label together even when the window is obscured.
    states: [
        State {
            name: "pressed"
            when: root.enabled && mouseArea.pressed
            PropertyChanges {
                root.baseColor: root.style === "primary" ? ComponentTokens.buttonPrimaryBackgroundPressed
                    : root.style === "danger" ? ComponentTokens.buttonDangerBackgroundPressed
                    : root.style === "ghost" ? ComponentTokens.buttonGhostBackgroundPressed
                    : ComponentTokens.buttonSecondaryBackgroundPressed
            }
        },
        State {
            name: "hovered"
            when: root.enabled && mouseArea.containsMouse
            PropertyChanges {
                root.baseColor: root.style === "primary" ? ComponentTokens.buttonPrimaryBackgroundHover
                    : root.style === "danger" ? ComponentTokens.buttonDangerBackgroundHover
                    : root.style === "ghost" ? ComponentTokens.buttonGhostBackgroundHover
                    : ComponentTokens.buttonSecondaryBackgroundHover
            }
        }
    ]
    transitions: Transition {
        ColorAnimation { properties: "baseColor"; duration: SemanticTokens.durationFast }
    }

    Text {
        id: label
        objectName: "dialogButtonLabel"
        width: Math.max(0, root.width - 12)
        horizontalAlignment: Text.AlignHCenter
        elide: Text.ElideRight
        anchors.centerIn: parent
        text: root.feedbackActive ? root.feedbackText : root.text
        color: {
            if (!root.enabled) return ComponentTokens.buttonDisabledText
            if (root.feedbackActive) return SemanticTokens.textOnSuccess
            if (root.style === "primary") return ComponentTokens.buttonPrimaryText
            if (root.style === "danger") return ComponentTokens.buttonDangerText
            if (root.style === "ghost") return ComponentTokens.buttonGhostText
            return ComponentTokens.buttonSecondaryText
        }
        font.pixelSize: SemanticTokens.fontSizeBody
        font.family: SemanticTokens.fontFamily
        font.weight: Font.Medium
    }

    MouseArea {
        id: mouseArea
        anchors.fill: parent
        enabled: root.enabled
        cursorShape: root.enabled ? CursorTokens.clickable : CursorTokens.defaultCursor
        hoverEnabled: true
        onClicked: root.clicked()
    }

    Timer {
        id: feedbackTimer
        interval: 1500
        onTriggered: root.feedbackActive = false
    }

    function showFeedback() {
        feedbackActive = true
        feedbackTimer.restart()
    }
}
