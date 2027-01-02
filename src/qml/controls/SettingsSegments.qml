pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import SnapTrayQml

// Short, mutually exclusive choices. Only the backend can change the selection.
SettingsRow {
    id: root

    required property var model
    required property int currentIndex
    signal activated(int index)

    resetFocusTarget: options.count > 0 ? options.itemAt(currentIndex) : null

    function choose(index: int) {
        const option = options.itemAt(index)
        if (!option || !option.visible || !option.enabled)
            return
        option.forceActiveFocus(Qt.OtherFocusReason)
        if (index !== currentIndex)
            activated(index)
    }

    minimumRowHeight: rail.implicitHeight
    opacity: enabled ? 1 : 0.6

    Rectangle {
        id: rail
        anchors.right: root.stacked ? undefined : parent.right
        anchors.verticalCenter: parent.verticalCenter
        readonly property int inset: SemanticTokens.spacing4
        readonly property int gap: SemanticTokens.spacing8
        function optionWidth(label: string): int {
            // Reserve the check mark even for unselected choices.
            return Math.ceil(metrics.advanceWidth("✓ " + label)) + 2 * SemanticTokens.spacing12
        }
        implicitWidth: {
            let total = 2 * inset
            for (const entry of root.model)
                total += optionWidth(entry.text) + gap
            return total - gap
        }
        width: Math.min(parent.width, implicitWidth)
        implicitHeight: choices.implicitHeight + 2 * inset
        radius: SemanticTokens.radiusMedium
        color: ComponentTokens.settingsSidebarBg
        Accessible.role: Accessible.Grouping
        Accessible.name: root.label

        FontMetrics {
            id: metrics
            font.family: SemanticTokens.fontFamily
            font.pixelSize: SemanticTokens.fontSizeBody
            font.weight: Font.DemiBold
        }

        Flow {
            id: choices
            x: rail.inset
            y: rail.inset
            width: rail.width - 2 * rail.inset
            spacing: rail.gap

            Repeater {
                id: options
                model: root.model
                delegate: AbstractButton {
                    id: option
                    required property int index
                    required property var modelData
                    readonly property bool selected: root.currentIndex === index
                    objectName: root.objectName + "Option" + index
                    width: rail.width < rail.implicitWidth ? choices.width : rail.optionWidth(text)
                    implicitHeight: Math.max(32, contentItem.implicitHeight + SemanticTokens.spacing12)
                    padding: 0
                    text: modelData.text
                    hoverEnabled: true
                    // Keep the tab stop valid until focus has actually moved.
                    // The setup dialog can change this value while Settings is open.
                    activeFocusOnTab: selected || activeFocus
                    onSelectedChanged: {
                        if (!selected && activeFocus)
                            options.itemAt(root.currentIndex)?.forceActiveFocus(Qt.OtherFocusReason)
                    }
                    Accessible.role: Accessible.RadioButton
                    Accessible.name: root.label + ", " + text
                    Accessible.checkable: true
                    Accessible.checked: selected
                    Accessible.onPressAction: root.choose(index)
                    onClicked: root.choose(index)

                    Keys.onPressed: function(event) {
                        const previous = event.key === Qt.Key_Left || event.key === Qt.Key_Up
                        const next = event.key === Qt.Key_Right || event.key === Qt.Key_Down
                        if (previous || next) {
                            root.choose((index + (previous ? -1 : 1) + options.count) % options.count)
                            event.accepted = true
                        } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                            if (!event.isAutoRepeat)
                                root.choose(index)
                            event.accepted = true
                        }
                    }
                    background: Rectangle {
                        radius: SemanticTokens.radiusSmall
                        color: option.down ? ComponentTokens.settingsSidebarActiveItem
                            : option.selected ? ComponentTokens.settingsRaised
                            : option.hovered ? ComponentTokens.settingsSidebarHoverItem : "transparent"
                        border.width: option.selected ? 1 : 0
                        border.color: ComponentTokens.settingsSelectionInk
                    }
                    contentItem: Text {
                        leftPadding: SemanticTokens.spacing8
                        rightPadding: leftPadding
                        text: (option.selected ? "✓ " : "") + option.text
                        color: option.selected ? ComponentTokens.settingsSelectionInk : SemanticTokens.textPrimary
                        font: metrics.font
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                        wrapMode: Text.Wrap
                        Accessible.ignored: true
                    }
                    FocusFrame {
                        showFocus: option.activeFocus
                        extraRadius: SemanticTokens.radiusSmall
                    }
                }
            }
        }
    }
}
