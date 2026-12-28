import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import SnapTrayQml
import SnapTray.Scroll 1.0

Rectangle {
    id: root
    required property var controller
    readonly property size pixels: controller.dimensions
    readonly property real factor: viewport.width * zoom / Math.max(1, pixels.width)
    property real zoom: 1
    color: SemanticTokens.backgroundPrimary
    focus: true
    property bool confirming: false
    property Item previousFocus
    function keepPreview() {
        confirming = false
        if (previousFocus && previousFocus.visible && previousFocus.enabled)
            previousFocus.forceActiveFocus()
        else
            root.forceActiveFocus()
    }
    Connections {
        target: root.controller
        function onConfirmDiscard() {
            if (!root.confirming) root.previousFocus = root.Window.activeFocusItem
            root.confirming = true
            keep.forceActiveFocus()
        }
    }
    Keys.onEscapePressed: event => {
        if (event.isAutoRepeat) return
        if (confirming) keepPreview()
        else controller.requestClose()
    }
    Keys.onPressed: event => {
        if (confirming || event.modifiers !== Qt.NoModifier)
            return
        if (event.key === Qt.Key_PageDown || event.key === Qt.Key_PageUp) {
            // Leave a little overlap so the reader can follow a line across pages.
            const page = viewport.height * 0.9
            const limit = Math.max(0, viewport.contentHeight - viewport.height)
            viewport.contentY = Math.max(0, Math.min(limit,
                viewport.contentY + (event.key === Qt.Key_PageDown ? page : -page)))
            event.accepted = true
        }
    }
    Shortcut { enabled: !root.confirming; sequence: "Home"; onActivated: viewport.contentY = 0 }
    Shortcut { enabled: !root.confirming; sequence: "End"; onActivated: root.jumpToBottom() }

    function jumpToBottom() { viewport.contentY = Math.max(0, viewport.contentHeight - viewport.height) }
    function magnify(value) {
        const y = viewport.contentY / Math.max(1, viewport.contentHeight - viewport.height)
        const x = viewport.contentX / Math.max(1, viewport.contentWidth - viewport.width)
        zoom = value
        viewport.contentY = y * Math.max(0, viewport.contentHeight - viewport.height)
        viewport.contentX = x * Math.max(0, viewport.contentWidth - viewport.width)
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 16
        spacing: 12
        RowLayout {
            enabled: !root.confirming
            GridLayout {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                columns: title.implicitWidth + dimensions.implicitWidth + columnSpacing > width ? 1 : 2
                rowSpacing: 0
                Text {
                    id: title
                    text: root.controller.complete ? qsTr("Scrolling capture") : qsTr("Scrolling capture segment")
                    elide: Text.ElideRight
                    font.pixelSize: 18
                    font.weight: Font.DemiBold
                    color: SemanticTokens.textPrimary
                }
                Text {
                    id: dimensions
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                    text: qsTr("%1 × %2 px").arg(root.pixels.width).arg(root.pixels.height)
                    color: SemanticTokens.textSecondary
                }
            }
            DialogButton { text: "−"; Accessible.name: qsTr("Zoom out"); Layout.preferredWidth: 40; enabled: root.zoom > 1; onClicked: root.magnify(root.zoom - 0.25) }
            Text { text: Math.round(root.zoom * 100) + "%"; color: SemanticTokens.textPrimary }
            DialogButton { text: "+"; Accessible.name: qsTr("Zoom in"); Layout.preferredWidth: 40; enabled: root.zoom < 3; onClicked: root.magnify(root.zoom + 0.25) }
            DialogButton { text: qsTr("Fit width"); onClicked: root.magnify(1) }
        }
        Rectangle {
            readonly property color ink: root.controller.complete ? SemanticTokens.textSuccess
                                                                  : SemanticTokens.textWarning
            color: Qt.alpha(ink, 0.10)
            radius: SemanticTokens.radiusSmall
            implicitWidth: scope.implicitWidth + 20
            implicitHeight: scope.height + 8
            Layout.maximumWidth: parent.width
            Text {
                id: scope
                objectName: "coverage"
                anchors.centerIn: parent
                width: parent.width - 20
                wrapMode: Text.Wrap
                color: parent.ink
                text: root.controller.coverage
            }
        }
        Text {
            objectName: "notice"
            visible: text.length > 0
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: SemanticTokens.textWarning
            text: [root.controller.notice, root.controller.clippingWarning].filter(Boolean).join("\n")
        }
        Rectangle {
            enabled: !root.confirming
            Layout.fillWidth: true
            Layout.fillHeight: true
            color: SemanticTokens.backgroundElevated
            radius: SemanticTokens.radiusMedium
            Item {
                id: paper
                anchors.fill: parent
                anchors.margins: 10
                anchors.rightMargin: 142
                clip: true
                ScrollRaster {
                    image: root.controller.image
                    width: viewport.width
                    height: Math.max(0, Math.min(viewport.height, viewport.contentHeight))
                    region: Qt.rect(viewport.contentX / root.factor, viewport.contentY / root.factor,
                                    width / root.factor, height / root.factor)
                }
                Flickable {
                    id: viewport
                    objectName: "previewViewport"
                    anchors.fill: parent
                    contentWidth: width * root.zoom
                    contentHeight: Math.max(0, root.pixels.height * root.factor)
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: ScrollBar {}
                    ScrollBar.horizontal: ScrollBar {}
                }
            }
            ColumnLayout {
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                anchors.right: parent.right
                anchors.margins: 10
                width: 118
                Item {
                    id: rail
                    Layout.fillHeight: true
                    Layout.fillWidth: true
                    readonly property real ratio: Math.min(width / Math.max(1, root.pixels.width),
                                                            height / Math.max(1, root.pixels.height))
                    ScrollRaster {
                        image: root.controller.image
                        width: Math.max(1, root.pixels.width * rail.ratio)
                        height: Math.max(1, root.pixels.height * rail.ratio)
                        anchors.centerIn: parent
                        Rectangle {
                            x: viewport.visibleArea.xPosition * parent.width
                            y: viewport.visibleArea.yPosition * parent.height
                            width: viewport.visibleArea.widthRatio * parent.width
                            height: viewport.visibleArea.heightRatio * parent.height
                            color: Qt.alpha(SemanticTokens.accentDefault, 0.15)
                            border.color: SemanticTokens.accentDefault
                            border.width: 2
                        }
                        MouseArea {
                            anchors.fill: parent
                            cursorShape: Qt.PointingHandCursor
                            function jump(mouse) {
                                viewport.contentX = Math.max(0, Math.min(viewport.contentWidth - viewport.width,
                                    mouse.x / width * viewport.contentWidth - viewport.width / 2))
                                viewport.contentY = Math.max(0, Math.min(viewport.contentHeight - viewport.height,
                                    mouse.y / height * viewport.contentHeight - viewport.height / 2))
                            }
                            onPressed: mouse => jump(mouse)
                            onPositionChanged: mouse => { if (pressed) jump(mouse) }
                        }
                    }
                }
                DialogButton { Layout.fillWidth: true; text: qsTr("Top"); onClicked: viewport.contentY = 0 }
                DialogButton {
                    objectName: "jumpToBottom"
                    Layout.fillWidth: true
                    text: qsTr("Bottom")
                    onClicked: root.jumpToBottom()
                }
            }
        }
        Text {
            objectName: "deliveryStatus"
            Layout.fillWidth: true
            visible: text.length > 0
            text: root.controller.delivering ? qsTr("Processing…") : root.controller.message
            textFormat: Text.PlainText
            color: SemanticTokens.textSecondary
            wrapMode: Text.Wrap
            maximumLineCount: 3
            elide: Text.ElideRight
        }
        RowLayout {
            visible: root.confirming
            Layout.fillWidth: true
            Text {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("Discard this unsaved capture?")
                color: SemanticTokens.textPrimary
                font.weight: Font.DemiBold
            }
            DialogButton {
                objectName: "discard"
                text: qsTr("Discard")
                onClicked: root.controller.cancel()
            }
            DialogButton {
                id: keep
                objectName: "keep"
                text: qsTr("Keep reviewing")
                style: "primary"
                onClicked: root.keepPreview()
            }
        }
        GridLayout {
            id: actions
            visible: !root.confirming
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            readonly property bool stacked: closeButton.implicitWidth + pinButton.implicitWidth
                + saveButton.implicitWidth + copyButton.implicitWidth + 4 * columnSpacing > width
            readonly property real widestAction: Math.ceil(Math.max(closeButton.implicitWidth,
                pinButton.implicitWidth, saveButton.implicitWidth, copyButton.implicitWidth))
            // Leave room for the overview and both navigation buttons at minimum height.
            readonly property int actionHeight: columns === 1 ? 28 : 40
            columns: !stacked ? 5 : (2 * widestAction + columnSpacing <= width ? 2 : 1)
            uniformCellWidths: stacked
            enabled: !root.controller.delivering
            DialogButton {
                id: closeButton
                objectName: "close"
                Layout.fillWidth: actions.stacked
                Layout.preferredHeight: actions.actionHeight
                text: qsTr("Close")
                onClicked: root.controller.requestClose()
            }
            Item { visible: !actions.stacked; Layout.fillWidth: true }
            DialogButton {
                id: pinButton
                objectName: "pin"
                Layout.fillWidth: actions.stacked
                Layout.preferredHeight: actions.actionHeight
                text: root.controller.complete ? qsTr("Pin") : qsTr("Pin segment")
                onClicked: root.controller.pin()
            }
            DialogButton {
                id: saveButton
                objectName: "save"
                Layout.fillWidth: actions.stacked
                Layout.preferredHeight: actions.actionHeight
                text: root.controller.saveFailed ? qsTr("Save as…")
                    : root.controller.complete ? qsTr("Save") : qsTr("Save segment")
                onClicked: {
                    if (root.controller.saveFailed) root.controller.saveAs()
                    else root.controller.save()
                }
            }
            DialogButton {
                id: copyButton
                objectName: "copy"
                Layout.fillWidth: actions.stacked
                Layout.preferredHeight: actions.actionHeight
                style: "primary"
                text: root.controller.complete ? qsTr("Copy") : qsTr("Copy segment")
                onClicked: root.controller.copy()
            }
        }
    }
}
