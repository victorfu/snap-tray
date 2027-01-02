import QtQuick
import QtQuick.Controls.Basic
import SnapTrayQml

/**
 * SettingsRow: Generic label + content row for settings forms.
 *
 * Places a label on the left with a default content slot on the right. The
 * label column is labelWidth wide, and widens for a single word that would
 * otherwise break mid-word (long German compounds), up to maxLabelFraction
 * of the row (#227).
 *
 * resetKey (#227): a SettingsBackend property with a per-setting reset. While
 * the value differs from its default, a reset button shows in the left gutter.
 */
Item {
    id: root

    property string label: ""
    property real minimumRowHeight: 36
    property bool stacked: false
    readonly property int controlReserve: 260
    readonly property int preferredLabelWidth: Math.max(0, Math.min(220,
        Math.max(140, Math.floor(width * 0.32)), Math.max(140, width - controlReserve), width))
    property int labelWidth: preferredLabelWidth
    property real maxLabelFraction: 0.45
    property string resetKey: ""
    // Brief accent highlight when search opens this row.
    property bool searchHighlight: false

    readonly property bool resettable: resetKey.length > 0
        && typeof settingsBackend !== "undefined" && settingsBackend !== null
        && settingsBackend.changedSettings.indexOf(resetKey) >= 0

    default property alias content: contentContainer.data
    // Search lands in the editor, even when the label's reset action is visible.
    readonly property Item searchContent: contentContainer
    property Item resetFocusTarget: null

    function restoreDefault() {
        if (!root.enabled || !root.resettable)
            return
        // Reset can hide its own button. Resolve the selected segment after
        // the backend has rebound the value, without jumping to another row.
        const next = root.resetFocusTarget ? null : resetButton.nextItemInFocusChain(true)
        settingsBackend.resetSetting(root.resetKey)
        const target = root.resetFocusTarget || next
        for (let item = target; item; item = item.parent) {
            if (item === contentContainer) {
                if (target.enabled && target.visible)
                    target.forceActiveFocus(Qt.TabFocusReason)
                break
            }
        }
    }

    function longestWordWidth() {
        var words = root.label.split(/\s+/)
        var widest = 0
        for (var i = 0; i < words.length; i++)
            widest = Math.max(widest, labelMetrics.advanceWidth(words[i]))
        return Math.ceil(widest)
    }

    readonly property int effectiveLabelWidth: Math.min(
        Math.max(root.labelWidth, longestWordWidth() + labelText.rightPadding + 1),
        Math.max(root.labelWidth, Math.min(root.width - root.controlReserve,
            Math.floor(root.width * root.maxLabelFraction))))

    width: {
        const column = parent as Column
        return column ? column.width - column.leftPadding - column.rightPadding : (parent ? parent.width : 0)
    }
    implicitHeight: stacked
        ? labelText.implicitHeight + SemanticTokens.spacing8 + minimumRowHeight
        : Math.max(minimumRowHeight, labelText.implicitHeight + SemanticTokens.spacing8)

    FontMetrics {
        id: labelMetrics
        font: labelText.font
    }

    Text {
        id: labelText
        text: root.label
        color: SemanticTokens.textPrimary
        font.pixelSize: root.stacked ? SemanticTokens.fontSizeH3 : SemanticTokens.fontSizeBody
        font.weight: root.stacked ? Font.DemiBold : Font.Normal
        font.family: SemanticTokens.fontFamily
        font.letterSpacing: SemanticTokens.letterSpacingDefault
        width: root.stacked ? root.width : root.effectiveLabelWidth
        rightPadding: SemanticTokens.spacing12
        // Break between words; a word longer than the column still breaks.
        wrapMode: Text.Wrap
        anchors.verticalCenter: root.stacked ? undefined : parent.verticalCenter

        Rectangle {
            objectName: "settingsSearchHighlight"
            z: -1
            x: -SemanticTokens.spacing8
            y: -labelText.y - SemanticTokens.spacing4
            width: root.width + 2 * SemanticTokens.spacing8
            height: root.height + 2 * SemanticTokens.spacing4
            radius: SemanticTokens.radiusSmall
            color: SemanticTokens.accentDefault
            opacity: root.searchHighlight ? 0.14 : 0
            visible: opacity > 0
            Behavior on opacity { NumberAnimation { duration: SemanticTokens.durationNormal } }
        }

        // In the gutter left of the label, so it never moves the row's content.
        Rectangle {
            id: resetButton
            objectName: "settingsResetButton"
            visible: root.resettable
            x: -width
            anchors.verticalCenter: parent.verticalCenter
            width: ComponentTokens.compactButtonTarget
            height: width
            radius: SemanticTokens.radiusSmall
            color: resetMouse.pressed
                ? ComponentTokens.buttonGhostBackgroundPressed
                : resetMouse.containsMouse ? ComponentTokens.buttonGhostBackgroundHover : "transparent"

            activeFocusOnTab: true
            Accessible.role: Accessible.Button
            Accessible.name: qsTr("Reset %1 to default").arg(root.label)
            Accessible.onPressAction: root.restoreDefault()
            Keys.onSpacePressed: root.restoreDefault()
            Keys.onReturnPressed: root.restoreDefault()
            Keys.onEnterPressed: root.restoreDefault()

            SvgIcon {
                anchors.centerIn: parent
                // Loaded only while shown: most rows never need it.
                source: root.resettable ? "qrc:/icons/icons/reset.svg" : ""
                iconSize: 14
                color: ComponentTokens.settingsSelectionInk
            }

            FocusFrame {
                anchors.margins: 0
                showFocus: resetButton.activeFocus
                extraRadius: resetButton.radius
            }

            MouseArea {
                id: resetMouse
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: CursorTokens.clickable
                onClicked: root.restoreDefault()
            }

            ToolTip.visible: resetMouse.containsMouse
            ToolTip.text: qsTr("Reset to default")
            ToolTip.delay: 400
        }
    }

    Item {
        id: contentContainer
        anchors.left: root.stacked ? parent.left : labelText.right
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: root.stacked ? root.minimumRowHeight : parent.height
    }
}
