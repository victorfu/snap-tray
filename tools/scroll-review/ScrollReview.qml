import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import SnapTrayQml
import SnapTray.Review 1.0

Rectangle {
    id: root
    required property ReviewModel review
    width: 1080
    height: 780
    focus: true
    color: SemanticTokens.backgroundPrimary

    readonly property bool loaded: review.size.width > 0
    readonly property bool selecting: review.phase === ReviewModel.Selecting
    readonly property bool capturing: review.phase === ReviewModel.Capturing
    readonly property bool checking: review.phase === ReviewModel.Checking
    readonly property bool preview: review.phase === ReviewModel.Reviewing
    readonly property bool active: capturing || checking
    readonly property bool stopped: review.phase === ReviewModel.Cancelled || review.phase === ReviewModel.Rejected
    readonly property real factor: loaded ? viewport.width * zoom / review.size.width : 1
    readonly property int offset: Math.round(viewport.contentY / factor)
    readonly property rect selected: box.width > 0 && box.height > 0
        ? box : Qt.rect(0, 0, viewport.width, Math.min(viewport.height, viewport.contentHeight))
    readonly property rect document: Qt.rect(0, 0, review.size.width, review.size.height)
    readonly property rect extent: active ? review.accepted : document
    property rect box: Qt.rect(0, 0, 0, 0)
    property bool drawing: false
    property real zoom: 1

    function clearSelection() {
        drawing = false
        box = Qt.rect(0, 0, 0, 0)
    }

    function resizeSource() {
        if (active) review.cancel()
        clearSelection()
    }

    function start() {
        if (!selecting || !loaded || drawing) return
        viewport.cancelFlick()
        const x = Math.round(selected.x / factor)
        const y = Math.round(selected.y / factor)
        const right = Math.round((selected.x + selected.width) / factor)
        const bottom = Math.round((selected.y + selected.height) / factor)
        review.start(Qt.rect(x, offset + y, right - x, bottom - y))
        viewport.forceActiveFocus()
    }

    function scrollStep() {
        const distance = Math.floor(selected.height / 3)
        viewport.contentY = Math.max(0, Math.min(viewport.contentHeight - viewport.height,
                                                 viewport.contentY + distance))
    }

    function setZoom(value) {
        const fy = viewport.contentY / Math.max(1, viewport.contentHeight - viewport.height)
        const fx = viewport.contentX / Math.max(1, viewport.contentWidth - viewport.width)
        zoom = Math.max(1, Math.min(3, value))
        viewport.contentY = fy * Math.max(0, viewport.contentHeight - viewport.height)
        viewport.contentX = fx * Math.max(0, viewport.contentWidth - viewport.width)
    }

    Connections {
        target: root.review
        function onSourceChanged() {
            viewport.cancelFlick()
            root.clearSelection()
            root.zoom = 1
            viewport.contentX = 0
            viewport.contentY = 0
            viewport.forceActiveFocus()
        }
    }

    Shortcut {
        sequence: "Escape"
        autoRepeat: false
        onActivated: {
            if (root.active) root.review.cancel()
            else if (root.preview || root.stopped) root.review.reset()
            else root.clearSelection()
        }
    }
    Shortcut { sequence: "Home"; enabled: root.preview; onActivated: viewport.contentY = 0 }
    Shortcut { sequence: "End"; enabled: root.preview; onActivated: viewport.contentY = Math.max(0, viewport.contentHeight - viewport.height) }

    component Caption: Text {
        color: SemanticTokens.textSecondary
        font.family: SemanticTokens.fontFamily
        font.pixelSize: SemanticTokens.fontSizeBody
        elide: Text.ElideRight
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 20
        spacing: 16

        RowLayout {
            spacing: 12
            Image {
                source: "qrc:/review/snaptray.png"
                sourceSize: Qt.size(72, 72)
                Layout.preferredWidth: 36
                Layout.preferredHeight: 36
            }
            Caption {
                text: qsTr("SnapTray   /   長截圖")
                font.pixelSize: 19
                font.weight: Font.DemiBold
                color: SemanticTokens.textPrimary
            }
            Caption { text: qsTr("離線評審"); Layout.fillWidth: true }
            Row {
                spacing: 2
                Repeater {
                    model: [qsTr("系統"), qsTr("淺色"), qsTr("深色")]
                    DialogButton {
                        required property string modelData
                        required property int index
                        objectName: "theme" + index
                        text: modelData
                        width: 58
                        style: root.review.appearance === index ? "primary" : "ghost"
                        onClicked: root.review.setAppearance(index)
                    }
                }
            }
            DialogButton {
                objectName: "open"
                text: qsTr("開啟驗證長圖")
                enabled: !root.active
                onClicked: root.review.pickFile()
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            radius: 16
            color: SemanticTokens.backgroundElevated
            border.color: SemanticTokens.borderDefault
            ColumnLayout {
                anchors.centerIn: parent
                visible: !root.loaded
                spacing: 16
                Caption {
                    Layout.alignment: Qt.AlignHCenter
                    text: qsTr("選擇已核對的長截圖")
                    color: SemanticTokens.textPrimary
                    font.pixelSize: 20
                    font.weight: Font.DemiBold
                }
                Caption { text: qsTr("支援 article.png、rfc.png、w3.png、debian.png 原始樣本") }
                DialogButton {
                    Layout.alignment: Qt.AlignHCenter
                    text: qsTr("選擇 PNG")
                    style: "primary"
                    onClicked: root.review.pickFile()
                }
            }
            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 16
                spacing: 12
                visible: root.loaded
                RowLayout {
                    Caption {
                        text: root.review.label + "    " + root.review.size.width + " × " + root.review.size.height + " px"
                        Layout.fillWidth: true
                        color: SemanticTokens.textPrimary
                        font.weight: Font.DemiBold
                    }
                    Caption {
                        visible: root.selecting && root.box.width > 0
                        text: qsTr("選取 %1 × %2 px").arg(Math.round(root.selected.width / root.factor))
                            .arg(Math.round(root.selected.height / root.factor))
                    }
                    Caption {
                        text: root.preview ? (root.review.segment ? qsTr("片段 · 未確認首尾") : qsTr("實測樣本 · 唯讀"))
                            : root.active ? qsTr("手動捲動 · 離線") : qsTr("樣本文件")
                        color: SemanticTokens.isDarkMode ? DesignSystem.accentLight : SemanticTokens.accentPressed
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    spacing: 16
                    Item {
                        id: surface
                        Layout.preferredWidth: 780
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        ReviewImage {
                            model: root.review
                            width: surface.width
                            height: Math.min(surface.height, viewport.contentHeight)
                            region: Qt.rect(viewport.contentX / root.factor, viewport.contentY / root.factor,
                                            width / root.factor, height / root.factor)
                        }
                        Flickable {
                            id: viewport
                            objectName: "viewport"
                            anchors.fill: parent
                            contentWidth: width * root.zoom
                            contentHeight: root.review.size.height * root.factor
                            boundsBehavior: Flickable.StopAtBounds
                            interactive: !root.drawing && !root.checking && !root.stopped
                            focus: true
                            onWidthChanged: root.resizeSource()
                            onHeightChanged: root.resizeSource()
                            onContentYChanged: {
                                if (root.capturing)
                                    root.review.moveTo(Math.round(contentY / root.factor) + Math.round(root.selected.y / root.factor))
                            }
                            Keys.onPressed: event => {
                                if (event.isAutoRepeat || root.checking || root.drawing) return
                                if (event.key === Qt.Key_Down || event.key === Qt.Key_PageDown) {
                                    root.scrollStep()
                                } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                                    if (root.selecting) root.start()
                                    else if (root.review.canFinish) root.review.finish()
                                } else return
                                event.accepted = true
                            }
                            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                            ScrollBar.horizontal: ScrollBar { policy: ScrollBar.AsNeeded }
                        }
                        // Clip the dimming border to the source. This overlay
                        // never enters the image passed to the assembler.
                        Rectangle {
                            readonly property int margin: Math.ceil(Math.max(surface.width, surface.height))
                            visible: selection.visible && root.box.width > 0
                            x: selection.x - margin
                            y: selection.y - margin
                            width: selection.width + 2 * margin
                            height: selection.height + 2 * margin
                            color: "transparent"
                            border.width: margin
                            border.color: SemanticTokens.backgroundOverlay
                        }
                        Rectangle {
                            id: selection
                            visible: root.selecting || root.active
                            x: root.selected.x
                            y: root.selected.y
                            width: root.selected.width
                            height: root.selected.height
                            color: "transparent"
                            border.color: SemanticTokens.accentDefault
                            border.width: 3
                            Rectangle {
                                anchors.fill: parent
                                anchors.margins: 3
                                color: "transparent"
                                border.color: "white"
                            }
                        }
                        MouseArea {
                            id: picker
                            objectName: "picker"
                            anchors.fill: parent
                            enabled: root.drawing
                            cursorShape: Qt.CrossCursor
                            property point origin
                            onPressed: mouse => origin = Qt.point(mouse.x, mouse.y)
                            function select(x, y) {
                                const endX = Math.max(0, Math.min(width, x))
                                const endY = Math.max(0, Math.min(height, y))
                                root.box = Qt.rect(Math.min(origin.x, endX), Math.min(origin.y, endY),
                                                   Math.abs(endX - origin.x), Math.abs(endY - origin.y))
                            }
                            onPositionChanged: mouse => { if (pressed) select(mouse.x, mouse.y) }
                            onReleased: mouse => {
                                select(mouse.x, mouse.y)
                                root.drawing = false
                                viewport.forceActiveFocus()
                            }
                            onCanceled: root.clearSelection()
                        }
                    }

                    ColumnLayout {
                        Layout.preferredWidth: root.width < 860 ? 102 : 148
                        Layout.fillWidth: false
                        Layout.fillHeight: true
                        spacing: 10
                        Caption {
                            Layout.alignment: Qt.AlignHCenter
                            text: root.active ? qsTr("已核對範圍") : qsTr("全圖導覽")
                        }
                        Item {
                            id: overview
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            readonly property real ratio: Math.min(width / Math.max(1, root.extent.width),
                                                                    height / Math.max(1, root.extent.height))
                            ReviewImage {
                                id: miniature
                                anchors.centerIn: parent
                                model: root.review
                                region: root.extent
                                width: root.extent.width * overview.ratio
                                height: root.extent.height * overview.ratio
                                Rectangle {
                                    x: root.active ? 0 : viewport.visibleArea.xPosition * parent.width
                                    y: root.active ? parent.height - height : viewport.visibleArea.yPosition * parent.height
                                    width: root.active ? parent.width : viewport.visibleArea.widthRatio * parent.width
                                    height: root.active ? Math.min(parent.height, root.selected.height * overview.ratio / root.factor)
                                                        : viewport.visibleArea.heightRatio * parent.height
                                    border.color: SemanticTokens.accentDefault
                                    border.width: 2
                                    color: Qt.alpha(SemanticTokens.accentDefault, 0.14)
                                }
                                MouseArea {
                                    anchors.fill: parent
                                    objectName: "overview"
                                    enabled: !root.active && !root.stopped && !root.drawing
                                    cursorShape: Qt.PointingHandCursor
                                    function navigate(x, y) {
                                        viewport.contentX = Math.max(0, Math.min(viewport.contentWidth - viewport.width,
                                            x / width * viewport.contentWidth - viewport.width / 2))
                                        viewport.contentY = Math.max(0, Math.min(viewport.contentHeight - viewport.height,
                                            y / height * viewport.contentHeight - viewport.height / 2))
                                    }
                                    onPressed: mouse => navigate(mouse.x, mouse.y)
                                    onPositionChanged: mouse => { if (pressed) navigate(mouse.x, mouse.y) }
                                }
                            }
                        }
                        Caption {
                            Layout.alignment: Qt.AlignHCenter
                            text: (root.active ? root.review.accepted.height : root.review.size.height) + " px"
                        }
                    }
                }
                RowLayout {
                    visible: root.preview
                    DialogButton { text: qsTr("頂端"); onClicked: viewport.contentY = 0 }
                    DialogButton {
                        text: qsTr("底端")
                        objectName: "bottom"
                        onClicked: viewport.contentY = Math.max(0, viewport.contentHeight - viewport.height)
                    }
                    Item { Layout.fillWidth: true }
                    DialogButton { text: "−"; Accessible.name: qsTr("縮小"); Layout.preferredWidth: 44; enabled: root.zoom > 1; onClicked: root.setZoom(root.zoom - 0.25) }
                    Caption { text: Math.round(root.zoom * 100) + "%" }
                    DialogButton {
                        text: "+"
                        objectName: "zoomIn"
                        Layout.preferredWidth: 44
                        Accessible.name: qsTr("放大")
                        enabled: root.zoom < 3
                        onClicked: root.setZoom(root.zoom + 0.25)
                    }
                    DialogButton { text: qsTr("符合寬度"); onClicked: root.setZoom(1) }
                }
            }
        }

        GlassSurface {
            Layout.fillWidth: true
            Layout.leftMargin: Math.max(0, (root.width - 1040) / 2)
            Layout.rightMargin: Layout.leftMargin
            Layout.preferredHeight: 88
            glassBg: ComponentTokens.panelGlassBackground
            glassBgTop: ComponentTokens.panelGlassBackgroundTop
            glassHighlight: ComponentTokens.panelGlassHighlight
            glassBorder: ComponentTokens.panelGlassBorder
            glassRadius: 14
            RowLayout {
                anchors.fill: parent
                anchors.margins: 14
                spacing: 10
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 4
                    Caption {
                        color: root.review.error ? SemanticTokens.statusError : SemanticTokens.textPrimary
                        font.pixelSize: 16
                        font.weight: Font.DemiBold
                        text: root.review.error ? qsTr("無法完成") : !root.loaded ? qsTr("離線檢視")
                            : root.preview ? qsTr("唯讀預覽") : root.checking ? qsTr("正在核對接縫與末幀")
                            : root.capturing ? (root.review.busy ? qsTr("核對中…")
                                : root.review.canFinish ? qsTr("已核對 %1 px").arg(root.review.accepted.height)
                                                        : qsTr("向下捲動"))
                            : root.stopped ? qsTr("已取消") : root.drawing ? qsTr("拖曳框選範圍") : qsTr("手動捲動")
                    }
                    Caption {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        maximumLineCount: 2
                        text: root.review.error || (!root.loaded ? qsTr("不會擷取桌面或寫入檔案。")
                            : root.preview ? qsTr("拖曳縮圖或使用 Home / End。複製、儲存與釘選未開放。")
                            : root.active ? qsTr("請小幅捲動並等候核對。Esc 可取消。")
                            : root.stopped ? qsTr("已丟棄擷取片段。")
                            : qsTr("先捲到起點，再框選範圍或直接開始。"))
                    }
                }
                DialogButton {
                    objectName: "inspect"
                    visible: root.selecting && root.loaded && !root.drawing
                    text: qsTr("檢視原圖")
                    style: "ghost"
                    onClicked: root.review.inspect()
                }
                DialogButton {
                    objectName: "draw"
                    visible: root.selecting && root.loaded
                    text: root.drawing || root.box.width > 0 ? qsTr("重設範圍") : qsTr("框選")
                    onClicked: {
                        viewport.cancelFlick()
                        if (root.drawing || root.box.width > 0) root.clearSelection()
                        else root.drawing = true
                    }
                }
                DialogButton {
                    objectName: "start"
                    visible: root.selecting && root.loaded
                    enabled: !root.drawing
                    text: qsTr("開始擷取")
                    style: "primary"
                    onClicked: root.start()
                }
                DialogButton {
                    objectName: "cancel"
                    visible: root.active
                    text: qsTr("取消")
                    onClicked: root.review.cancel()
                }
                DialogButton {
                    objectName: "advance"
                    visible: root.capturing
                    enabled: !root.review.busy && viewport.contentY + viewport.height < viewport.contentHeight
                    text: qsTr("向下捲動")
                    onClicked: root.scrollStep()
                }
                DialogButton {
                    objectName: "finish"
                    visible: root.capturing
                    enabled: root.review.canFinish
                    text: qsTr("完成")
                    style: "primary"
                    onClicked: root.review.finish()
                }
                DialogButton {
                    objectName: "back"
                    visible: root.stopped || root.preview
                    text: qsTr("重新選取")
                    style: "primary"
                    onClicked: root.review.reset()
                }
            }
        }
    }
}
