import QtQuick
import SnapTrayQml

Item {
    id: root

    property bool compactHeader: false
    property Component headerActions: null
    readonly property real footerHeight: buttonBarLoader.height
    property string title: ""
    property string subtitle: ""
    property string iconText: ""
    property Component contentItem: null
    property Component buttonBar: null
    property int dialogWidth: 420

    signal closeRequested()

    width: dialogWidth
    height: titleBar.height + contentLoader.height + buttonBarLoader.height

    focus: true
    Keys.onEscapePressed: root.closeRequested()

    // Glass background
    Rectangle {
        anchors.fill: parent
        visible: root.compactHeader
        radius: DesignSystem.dialogRadius
        color: ComponentTokens.settingsWorkspace
        border.color: ComponentTokens.settingsDivider
    }
    GlassSurface {
        visible: !root.compactHeader
        anchors.fill: parent
        glassBg: ComponentTokens.toolbarPopupBackground
        glassBgTop: ComponentTokens.toolbarPopupBackgroundTop
        glassHighlight: ComponentTokens.toolbarPopupHighlight
        glassBorder: ComponentTokens.toolbarPopupBorder
        glassRadius: DesignSystem.dialogRadius
    }

    Column {
        anchors.fill: parent

        // Title bar (72px, draggable)
        Item {
            id: titleBar
            width: parent.width
            height: root.compactHeader ? 48 : 72

            MouseArea {
                id: dragArea
                anchors.fill: parent
                property point screenDragStart
                property point windowStart
                cursorShape: CursorTokens.dialogMove

                onPressed: function(mouse) {
                    let global = mapToGlobal(mouse.x, mouse.y)
                    screenDragStart = Qt.point(global.x, global.y)
                    let win = root.Window.window
                    if (win) windowStart = Qt.point(win.x, win.y)
                }
                onPositionChanged: function(mouse) {
                    let win = root.Window.window
                    if (win && pressed) {
                        let global = mapToGlobal(mouse.x, mouse.y)
                        win.x = windowStart.x + (global.x - screenDragStart.x)
                        win.y = windowStart.y + (global.y - screenDragStart.y)
                    }
                }
            }

            Row {
                anchors.fill: parent
                anchors.margins: 12
                anchors.leftMargin: root.compactHeader ? 20 : 12
                spacing: 12

                // Icon
                Rectangle {
                    visible: !root.compactHeader
                    width: 56; height: 56
                    radius: DesignSystem.radiusMedium
                    color: DesignSystem.inputBackground
                    border.width: 1
                    border.color: DesignSystem.inputBorder

                    Text {
                        anchors.centerIn: parent
                        text: root.iconText
                        color: SemanticTokens.textSecondary
                        font.pixelSize: 16
                        font.family: SemanticTokens.fontFamily
                        font.weight: Font.Medium
                    }
                }

                // Title + subtitle
                Column {
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 4

                    Text {
                        text: root.title
                        // Titles can carry names chosen by other devices: never markup.
                        textFormat: Text.PlainText
                        color: SemanticTokens.textPrimary
                        font.pixelSize: root.compactHeader ? DesignSystem.fontSizeH2 : DesignSystem.fontSizeH3
                        font.family: SemanticTokens.fontFamily
                        font.weight: Font.DemiBold
                    }

                    Text {
                        text: root.subtitle
                        textFormat: Text.PlainText
                        color: SemanticTokens.textSecondary
                        font.pixelSize: DesignSystem.fontSizeSmallBody
                        font.family: SemanticTokens.fontFamily
                        visible: text.length > 0
                    }
                }
            }
            Loader {
                anchors.right: parent.right
                anchors.rightMargin: 14
                anchors.verticalCenter: parent.verticalCenter
                sourceComponent: root.headerActions
            }
        }

        // Content area
        Loader {
            id: contentLoader
            width: parent.width
            sourceComponent: root.contentItem
        }

        // Button bar (56px)
        Loader {
            id: buttonBarLoader
            width: parent.width
            sourceComponent: root.buttonBar
        }
    }
}
