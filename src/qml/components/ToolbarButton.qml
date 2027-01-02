import QtQuick
import SnapTrayQml

/**
 * ToolbarButton: Reusable toolbar icon button with hover/active states.
 *
 * Visual structure:
 *   - Hover background rectangle (2px inset)
 *   - Centered SvgIcon with state-dependent color
 *   - MouseArea with hover tracking
 *
 * Usage:
 *   ToolbarButton {
 *       buttonId: 0
 *       iconSource: "qrc:/icons/icons/pencil.svg"
 *       isActive: viewModel.activeTool === 0
 *       onClicked: function(id) { viewModel.toolSelected(id) }
 *   }
 */
Item {
    id: root

    // Only FloatingToolbar opts in. PinHoverBar keeps the original paints.
    property bool annotationStyle: false
    property string iconKey: ""
    readonly property bool board: iconKey === "whiteboard" || iconKey === "blackboard"
    readonly property bool accentAction: annotationStyle && (isAction || iconKey === "copy")
    property int buttonId: -1
    property string iconSource: ""
    property string textLabel: ""
    property bool isAction: false
    property bool underlineSelection: false
    readonly property bool filled: isActive && !underlineSelection
    // Set by hosts whose window cannot take focus and that route keys themselves.
    property bool keyboardFocused: false
    onKeyboardFocusedChanged: {
        if (!keyboardFocused || !visible) return
        Accessible.announce(Accessible.name)
        const anchor = mapToItem(null, 0, 0)
        hovered(buttonId, anchor.x, anchor.y, width, height)
    }
    activeFocusOnTab: enabled
    Keys.onPressed: event => {
        if ([Qt.Key_Space, Qt.Key_Return, Qt.Key_Enter].includes(event.key)) {
            event.accepted = true
            if (!event.isAutoRepeat && enabled)
                clicked(buttonId)
        }
    }
    FocusFrame {
        showFocus: root.activeFocus || root.keyboardFocused
        z: root.annotationStyle ? 2 : 0
        border.color: root.annotationStyle ? ComponentTokens.annotationFocus : ComponentTokens.focusRingColor
        extraRadius: root.buttonRadius
    }
    property bool isCancel: false
    property bool isActive: false
    property bool isDisabled: false
    property string tooltipText: ""
    property bool separatorBefore: false
    // Drawing tools report isActive as their checked state; actions do not.
    property bool accessibleCheckable: false

    // Icon color overrides (default to toolbar tokens)
    property color iconNormalColor: ComponentTokens.toolbarIcon
    property color iconActionColor: ComponentTokens.toolbarActionIcon
    property color iconCancelColor: SemanticTokens.isDarkMode
        ? DesignSystem.red400 : DesignSystem.red500
    property color iconActiveColor: ComponentTokens.toolbarIconActive
    property color hoverBgColor: SemanticTokens.isDarkMode
        ? Qt.rgba(80 / 255, 80 / 255, 80 / 255, 1.0)
        : Qt.rgba(220 / 255, 220 / 255, 220 / 255, 1.0)
    property color activeBgColor: DesignSystem.accentDefault
    property int buttonRadius: 4
    property int iconSize: 16

    width: 28
    height: 24
    opacity: root.isDisabled ? (root.annotationStyle ? 0.56 : 0.4) : 1.0
    // Screen readers read a disabled button as unavailable (#248). A disabled
    // item gets no hover, so a toolbar that wants tooltips on disabled
    // buttons covers them itself (see the disabled-button hover MouseArea in
    // FloatingToolbar.qml).
    enabled: !root.isDisabled

    signal clicked(int buttonId)
    signal hovered(int buttonId, real globalX, real globalY, real w, real h)
    signal unhovered()

    // Screen readers (#238): the tooltip (tool name and shortcut) is the
    // name, since the button shows only an icon.
    Accessible.role: Accessible.Button
    Accessible.name: root.tooltipText !== "" ? root.tooltipText : root.textLabel
    Accessible.checkable: root.accessibleCheckable
    Accessible.checked: root.accessibleCheckable && root.isActive
    Accessible.onPressAction: if (!root.isDisabled) root.clicked(root.buttonId)

    // Keep all emphasis inside the existing button bounds.
    Rectangle {
        anchors.fill: parent
        anchors.margins: 2
        radius: root.buttonRadius
        visible: !root.isDisabled && (root.filled || mouseArea.containsMouse
            || (root.annotationStyle && (root.isActive || mouseArea.pressed)))
        color: {
            if (!root.annotationStyle) return root.filled ? root.activeBgColor : root.hoverBgColor
            if (root.filled) return mouseArea.pressed ? SemanticTokens.accentPressed
                : mouseArea.containsMouse ? SemanticTokens.accentHover : ComponentTokens.annotationSelected
            if (mouseArea.pressed) return ComponentTokens.annotationPressed
            if (root.isActive) return ComponentTokens.annotationTint
            return ComponentTokens.annotationHover
        }
        opacity: root.annotationStyle ? 1 : root.filled
            ? (mouseArea.pressed ? 0.78 : mouseArea.containsMouse ? 0.9 : 1)
            : (mouseArea.pressed ? 1 : 0.8)
    }
    Rectangle {
        anchors.bottom: parent.bottom
        anchors.horizontalCenter: parent.horizontalCenter
        width: root.iconSize
        height: 2
        radius: 1
        visible: root.underlineSelection && root.isActive && !root.isDisabled
        color: root.iconActionColor
    }

    // Both board icons have a transparent interior. Fill only the board
    // face so their meaning survives a theme change and selection.
    Rectangle {
        visible: root.board
        anchors.centerIn: parent
        width: 12
        height: 12
        radius: 2
        color: root.iconKey === "whiteboard" ? ComponentTokens.annotationBoardPaper : ComponentTokens.annotationBoardSlate
        border.color: root.iconKey === "whiteboard" ? ComponentTokens.annotationBoardPaperInk : ComponentTokens.annotationBoardSlateEdge
    }

    // Icon
    SvgIcon {
        visible: root.textLabel.length === 0
        anchors.centerIn: parent
        source: root.iconSource
        iconSize: root.iconSize
        color: {
            if (root.board)
                return root.iconKey === "whiteboard" ? ComponentTokens.annotationBoardPaperInk : ComponentTokens.annotationBoardSlateInk
            if (root.annotationStyle && root.isDisabled) return root.iconNormalColor
            if (root.filled)
                return root.iconActiveColor;
            if (root.annotationStyle && (root.isActive || root.accentAction || mouseArea.containsMouse) && !root.isCancel)
                return root.iconActionColor
            if (root.isCancel)
                return root.iconCancelColor;
            if (root.isAction)
                return root.iconActionColor;
            return root.iconNormalColor;
        }
    }

    // Defer first-use text initialization, then retain it across visibility changes.
    property bool textLabelNeeded: false
    Binding on textLabelNeeded {
        when: root.visible && root.textLabel.length > 0
        value: true
        restoreMode: Binding.RestoreNone
    }

    Loader {
        anchors.centerIn: parent
        active: root.textLabelNeeded && root.textLabel.length > 0
        sourceComponent: Text {
            objectName: "toolbarTextLabel"
            text: root.textLabel
            font.pixelSize: 20
            color: root.isActive ? root.iconActiveColor : root.iconNormalColor
        }
    }

    // Interaction
    MouseArea {
        id: mouseArea
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: CursorTokens.toolbarControl

        onClicked: {
            if (!root.isDisabled)
                root.clicked(root.buttonId)
        }

        onContainsMouseChanged: {
            if (containsMouse) {
                var mapped = root.mapToItem(null, 0, 0)
                root.hovered(root.buttonId, mapped.x, mapped.y,
                             root.width, root.height)
            } else {
                root.unhovered()
            }
        }
    }
}
