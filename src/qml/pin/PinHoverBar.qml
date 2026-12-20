import QtQuick
import SnapTrayQml

// The pin hover bar (#225): zoom and opacity values, the Live status chip,
// Annotate and More. Values open PinValuePanel; PinHoverBar (C++) places it.
GlassSurface {
    id: root
    required property var viewModel

    implicitWidth: row.implicitWidth + 2 * SemanticTokens.spacing4
    implicitHeight: 32
    width: implicitWidth
    height: implicitHeight

    // The width of the full (not compact) bar, for PinHoverBar to decide
    // whether it fits the pin.
    readonly property real fullWidth: 2 * SemanticTokens.spacing4
        + zoomButton.implicitWidth + opacityButton.implicitWidth
        + (root.viewModel.status !== 0 ? statusButton.expandedWidth + row.spacing : 0)
        + annotateButton.width + moreButton.width + 3 * row.spacing
    // Keep the status control even when its caption is hidden. (Bindings, so both are known
    // before the Row re-lays out.)
    readonly property real compactWidth: 2 * SemanticTokens.spacing4
        + zoomButton.implicitWidth + opacityButton.implicitWidth + moreButton.width + 2 * row.spacing
        + (root.viewModel.status !== 0 ? statusButton.compactSize + row.spacing : 0)

    Accessible.role: Accessible.ToolBar
    Accessible.name: qsTr("Pin controls")

    // Window coordinates of a named button, for anchoring the value panel.
    // Icon-only buttons name themselves in a tooltip; the controller shows it.
    signal iconHovered(string text, real x, real y, real w, real h)
    signal iconUnhovered()

    function buttonRect(name) {
        const item = buttonFor(name)
        if (!item || !item.visible) return Qt.rect(0, 0, 0, 0)
        const p = item.mapToItem(root, 0, 0)
        return Qt.rect(p.x, p.y, item.width, item.height)
    }
    function focusButton(name) {
        const item = buttonFor(name)
        if (item && item.visible) item.forceActiveFocus(Qt.TabFocusReason)
        else moreButton.forceActiveFocus(Qt.TabFocusReason)
    }
    function buttonFor(name) {
        return ({ "pinHoverZoom": zoomButton, "pinHoverOpacity": opacityButton,
                  "pinHoverStatus": statusButton, "pinHoverAnnotate": annotateButton,
                  "pinHoverMore": moreButton })[name] || null
    }

    component ValueButton: Rectangle {
        id: button
        property string label: ""
        property bool active: false
        signal activated()
        implicitWidth: labelText.implicitWidth + 2 * SemanticTokens.spacing8
        implicitHeight: 24
        radius: 4
        color: area.containsMouse || button.activeFocus || button.active
            ? (SemanticTokens.isDarkMode ? Qt.rgba(1, 1, 1, 0.12) : Qt.rgba(0, 0, 0, 0.08))
            : "transparent"
        border.width: button.activeFocus ? 1 : 0
        border.color: DesignSystem.accentDefault
        activeFocusOnTab: true
        Accessible.role: Accessible.Button
        Accessible.name: label
        Accessible.onPressAction: button.activated()
        Keys.onReturnPressed: button.activated()
        Keys.onEnterPressed: button.activated()
        Keys.onSpacePressed: button.activated()
        Text {
            id: labelText
            anchors.centerIn: parent
            text: button.label
            font.pixelSize: SemanticTokens.fontSizeSmall
            font.family: SemanticTokens.fontFamily
            color: ComponentTokens.toolbarIcon
        }
        MouseArea {
            id: area
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: CursorTokens.toolbarControl
            onClicked: button.activated()
        }
    }

    Row {
        id: row
        anchors.centerIn: parent
        spacing: 2
        ValueButton {
            id: zoomButton
            objectName: "pinHoverZoom"
            label: qsTr("Zoom %1%").arg(root.viewModel.zoomPercent)
            active: root.viewModel.panel === 1
            anchors.verticalCenter: parent.verticalCenter
            KeyNavigation.right: opacityButton
            onActivated: root.viewModel.openPanel(1)
        }
        ValueButton {
            id: opacityButton
            objectName: "pinHoverOpacity"
            label: qsTr("Opacity %1%").arg(root.viewModel.opacityPercent)
            active: root.viewModel.panel === 2
            anchors.verticalCenter: parent.verticalCenter
            KeyNavigation.left: zoomButton
            KeyNavigation.right: statusButton.visible ? statusButton
                : (annotateButton.visible ? annotateButton : moreButton)
            onActivated: root.viewModel.openPanel(2)
        }
        ValueButton {
            id: statusButton
            objectName: "pinHoverStatus"
            visible: root.viewModel.status !== 0
            readonly property bool paused: root.viewModel.status === 2
            readonly property int compactSize: 24
            readonly property real expandedWidth: compactSize + Math.ceil(Math.max(
                metrics.advanceWidth(qsTr("Paused")), metrics.advanceWidth(qsTr("Live")))) + 8
            implicitWidth: root.viewModel.compact ? compactSize : expandedWidth
            FontMetrics {
                id: metrics
                font: caption.font
            }
            Text {
                id: caption
                visible: !root.viewModel.compact
                x: statusButton.compactSize
                anchors.verticalCenter: parent.verticalCenter
                text: statusButton.paused ? qsTr("Paused") : qsTr("Live")
                font.pixelSize: SemanticTokens.fontSizeSmall
                font.family: SemanticTokens.fontFamily
                color: ComponentTokens.toolbarIcon
            }
            Rectangle {
                x: 8
                anchors.verticalCenter: parent.verticalCenter
                width: statusButton.paused ? 3 : 8
                height: 8
                radius: statusButton.paused ? 0 : 4
                color: ComponentTokens.toolbarIcon
                Rectangle {
                    visible: statusButton.paused
                    x: 5
                    width: 3
                    height: 8
                    color: parent.color
                }
            }
            Accessible.name: root.viewModel.status === 2 ? qsTr("Resume Live Update (P)")
                                                          : qsTr("Pause Live Update (P)")
            anchors.verticalCenter: parent.verticalCenter
            KeyNavigation.left: opacityButton
            KeyNavigation.right: annotateButton.visible ? annotateButton : moreButton
            onActivated: root.viewModel.toggleStatus()
        }
        ToolbarButton {
            id: annotateButton
            objectName: "pinHoverAnnotate"
            visible: !root.viewModel.compact
            onVisibleChanged: if (!visible && focus) moreButton.forceActiveFocus()
            iconSource: "qrc:/icons/icons/pencil.svg"
            tooltipText: qsTr("Annotate (Space)")
            activeFocusOnTab: true
            Accessible.role: Accessible.Button
            Accessible.name: qsTr("Annotate")
            anchors.verticalCenter: parent.verticalCenter
            Keys.onReturnPressed: root.viewModel.requestAnnotate()
            Keys.onSpacePressed: root.viewModel.requestAnnotate()
            onClicked: root.viewModel.requestAnnotate()
            onHovered: function(id, x, y, w, h) { root.iconHovered(tooltipText, x, y, w, h) }
            onUnhovered: root.iconUnhovered()
        }
        ToolbarButton {
            id: moreButton
            objectName: "pinHoverMore"
            textLabel: "⋯"
            tooltipText: qsTr("More")
            activeFocusOnTab: true
            Accessible.role: Accessible.Button
            Accessible.name: qsTr("More")
            anchors.verticalCenter: parent.verticalCenter
            Keys.onReturnPressed: root.viewModel.requestMore()
            Keys.onSpacePressed: root.viewModel.requestMore()
            onClicked: root.viewModel.requestMore()
            onHovered: function(id, x, y, w, h) { root.iconHovered(tooltipText, x, y, w, h) }
            onUnhovered: root.iconUnhovered()
        }
    }
}
