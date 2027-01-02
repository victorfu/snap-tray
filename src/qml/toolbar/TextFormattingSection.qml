pragma ComponentBehavior: Bound
import QtQuick
import SnapTrayQml

/**
 * TextFormattingSection: Bold/Italic/Underline toggles + font size/family dropdowns.
 *
 * Layout: [B] [I] [U] | [Font Size ▼] | [Font Family ▼]
 */
Item {
    id: root
    property var viewModel: null
    readonly property bool hasViewModel: root.viewModel !== null && root.viewModel !== undefined
    readonly property bool boldValue: root.hasViewModel && root.viewModel.isBold
    readonly property bool italicValue: root.hasViewModel && root.viewModel.isItalic
    readonly property bool underlineValue: root.hasViewModel && root.viewModel.isUnderline
    readonly property int fontSizeValue: root.hasViewModel ? root.viewModel.fontSize : 0
    readonly property string fontFamilyValue: root.hasViewModel && root.viewModel.fontFamily
        ? root.viewModel.fontFamily
        : qsTr("Default")

    readonly property int sectionPadding: 6
    readonly property int buttonSize: ComponentTokens.toolOptionTarget

    implicitWidth: sectionPadding + bRow.width + 8 + fontSizeBtn.width + 8 + fontFamilyBtn.width + sectionPadding
    implicitHeight: ComponentTokens.toolOptionTarget
    width: implicitWidth
    height: implicitHeight

    readonly property color btnText: ComponentTokens.annotationInk
    readonly property color btnActiveText: ComponentTokens.toolbarIconActive

    // Keep the delegates alive while toggling a style. Reading the checked
    // state in the model array would rebuild the row and drop keyboard focus.
    Row {
        id: bRow
        spacing: ComponentTokens.toolOptionGap
        anchors.left: parent.left
        anchors.leftMargin: root.sectionPadding
        anchors.verticalCenter: parent.verticalCenter

        Repeater {
            model: [
                { label: "B", name: qsTr("Bold"), bold: true, selected: function() { return root.boldValue }, action: function() { if (root.hasViewModel) root.viewModel.handleBoldToggled() } },
                { label: "I", name: qsTr("Italic"), italic: true, selected: function() { return root.italicValue }, action: function() { if (root.hasViewModel) root.viewModel.handleItalicToggled() } },
                { label: "U", name: qsTr("Underline"), underline: true, selected: function() { return root.underlineValue }, action: function() { if (root.hasViewModel) root.viewModel.handleUnderlineToggled() } }
            ]

            Rectangle {
                id: formatControl
                required property var modelData
                readonly property bool checked: modelData.selected()
                width: root.buttonSize
                height: root.buttonSize
                radius: ComponentTokens.annotationControlRadius
                color: ComponentTokens.toolOptionFill(biuMouse, formatControl.checked, ComponentTokens.annotationField)
                // Screen readers (#248): "Bold, on" rather than "B".
                activeFocusOnTab: enabled
                Accessible.role: Accessible.CheckBox
                Accessible.name: formatControl.modelData.name
                Accessible.checkable: true
                Accessible.checked: formatControl.checked
                Accessible.onPressAction: formatControl.modelData.action()
                Accessible.onToggleAction: formatControl.modelData.action()

                Text {
                    anchors.centerIn: parent
                    text: formatControl.modelData.label
                    font.pixelSize: 11
                    font.bold: formatControl.modelData.bold || false
                    font.italic: formatControl.modelData.italic || false
                    font.underline: formatControl.modelData.underline || false
                    color: formatControl.checked ? root.btnActiveText : root.btnText
                }

                MouseArea {
                    id: biuMouse
                    anchors.fill: parent
                    cursorShape: CursorTokens.toolbarControl
                    hoverEnabled: true
                    onClicked: formatControl.modelData.action()
                }
            }
        }
    }

    // Font size dropdown
    Rectangle {
        id: fontSizeBtn
        // Screen readers (#248): opens the size menu; reads the current size.
        activeFocusOnTab: enabled
        Accessible.role: Accessible.ButtonMenu
        Accessible.name: qsTr("Font size") + ", " + root.fontSizeValue
        Accessible.onPressAction: {
            if (!root.hasViewModel)
                return
            var mapped = fontSizeBtn.mapToGlobal(0, fontSizeBtn.height)
            root.viewModel.handleFontSizeDropdown(mapped.x, mapped.y)
        }
        anchors.left: bRow.right
        anchors.leftMargin: 8
        anchors.verticalCenter: parent.verticalCenter
        width: 40
        height: root.buttonSize
        radius: ComponentTokens.annotationControlRadius
        color: ComponentTokens.toolOptionFill(fontSizeMouse, false, ComponentTokens.annotationField)
        border.width: 1
        border.color: ComponentTokens.annotationEdge

        Text {
            anchors.left: parent.left
            anchors.leftMargin: 6
            anchors.verticalCenter: parent.verticalCenter
            text: root.fontSizeValue
            font.pixelSize: 10
            color: root.btnText
        }

        ToolbarChevron {
            anchors.right: parent.right
            anchors.rightMargin: 5
            anchors.verticalCenter: parent.verticalCenter
            strokeColor: root.btnText
        }

        MouseArea {
            id: fontSizeMouse
            anchors.fill: parent
            cursorShape: CursorTokens.toolbarControl
            hoverEnabled: true
            onClicked: {
                if (!root.hasViewModel)
                    return
                var mapped = fontSizeBtn.mapToGlobal(0, fontSizeBtn.height)
                root.viewModel.handleFontSizeDropdown(mapped.x, mapped.y)
            }
        }
    }

    // Font family dropdown
    Rectangle {
        id: fontFamilyBtn
        activeFocusOnTab: enabled
        Accessible.role: Accessible.ButtonMenu
        Accessible.name: qsTr("Font") + ", " + root.fontFamilyValue
        Accessible.onPressAction: {
            if (!root.hasViewModel)
                return
            var mapped = fontFamilyBtn.mapToGlobal(0, fontFamilyBtn.height)
            root.viewModel.handleFontFamilyDropdown(mapped.x, mapped.y)
        }
        anchors.left: fontSizeBtn.right
        anchors.leftMargin: 8
        anchors.verticalCenter: parent.verticalCenter
        width: 90
        height: root.buttonSize
        radius: ComponentTokens.annotationControlRadius
        color: ComponentTokens.toolOptionFill(fontFamilyMouse, false, ComponentTokens.annotationField)
        border.width: 1
        border.color: ComponentTokens.annotationEdge

        Text {
            anchors.left: parent.left
            anchors.leftMargin: 6
            anchors.right: dropArrow2.left
            anchors.rightMargin: 4
            anchors.verticalCenter: parent.verticalCenter
            text: root.fontFamilyValue
            font.pixelSize: 10
            color: root.btnText
            elide: Text.ElideRight
        }

        ToolbarChevron {
            id: dropArrow2
            anchors.right: parent.right
            anchors.rightMargin: 5
            anchors.verticalCenter: parent.verticalCenter
            strokeColor: root.btnText
        }

        MouseArea {
            id: fontFamilyMouse
            anchors.fill: parent
            cursorShape: CursorTokens.toolbarControl
            hoverEnabled: true
            onClicked: {
                if (!root.hasViewModel)
                    return
                var mapped = fontFamilyBtn.mapToGlobal(0, fontFamilyBtn.height)
                root.viewModel.handleFontFamilyDropdown(mapped.x, mapped.y)
            }
        }
    }
}
