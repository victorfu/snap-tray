pragma ComponentBehavior: Bound
import QtQuick
import SnapTrayQml

Row {
    id: root
    required property var look
    property bool choosingStyle: false
    height: ComponentTokens.toolOptionTarget
    spacing: 4
    leftPadding: 6

    component Chip: Rectangle {
        id: chip
        property string caption: ""
        property string title: caption
        property bool selected: false
        signal triggered()
        height: root.height
        width: Math.max(height, label.implicitWidth + 16)
        radius: ComponentTokens.annotationControlRadius
        color: hit.pressed ? ComponentTokens.annotationPressed
            : hit.containsMouse ? ComponentTokens.annotationHover
            : selected ? ComponentTokens.annotationTint : ComponentTokens.annotationField
        activeFocusOnTab: true
        Accessible.role: Accessible.Button
        Accessible.name: title
        Accessible.onPressAction: triggered()
        Text {
            id: label
            anchors.centerIn: parent
            text: chip.caption
            textFormat: Text.PlainText
            color: chip.selected ? ComponentTokens.annotationAccent : ComponentTokens.annotationInk
            font.pixelSize: SemanticTokens.fontSizeBody
            font.family: SemanticTokens.fontFamily
            font.weight: Font.Medium
        }
        MouseArea {
            id: hit
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: CursorTokens.clickable
            onClicked: chip.triggered()
        }
    }

    component Divider: Rectangle {
        anchors.verticalCenter: parent.verticalCenter
        width: 1
        height: 16
        color: ComponentTokens.annotationDivider
    }

    Chip {
        id: style
        objectName: "quickStyle"
        readonly property var builtIns: root.look ? root.look.styleModel : []
        readonly property var saved: root.look ? root.look.customStyleModel : []
        readonly property int chosen: !root.look ? -1 : root.look.currentCustomStyle >= 0
            ? builtIns.length + root.look.currentCustomStyle : root.look.currentStyle
        readonly property var current: chosen < 0 ? null : chosen < builtIns.length
            ? builtIns[chosen] : saved[chosen - builtIns.length]
        caption: root.choosingStyle ? "←" : (current ? current.name : qsTranslate("BeautifyPanel", "Custom")) + "  ›"
        title: root.choosingStyle ? qsTranslate("BeautifyPanel", "Cancel") : caption
        onTriggered: root.choosingStyle = !root.choosingStyle
    }
    Repeater {
        model: root.choosingStyle ? style.builtIns.concat(style.saved) : []
        delegate: Chip {
            required property int index
            required property var modelData
            objectName: "quickStyleOption" + index
            caption: modelData.name
            selected: index === style.chosen
            Accessible.checkable: true
            Accessible.checked: selected
            onTriggered: {
                if (index < style.builtIns.length) root.look.applyStyle(index)
                else root.look.applyCustomStyle(index - style.builtIns.length)
                root.choosingStyle = false
                if (root.look && root.look.replacingImage) root.look.customize()
            }
        }
    }
    Divider { visible: !root.choosingStyle }
    Repeater {
        model: root.look && !root.choosingStyle ? root.look.presetModel : []
        delegate: Chip {
            id: swatch
            required property int index
            required property var modelData
            objectName: "quickBackground" + index
            title: modelData.name
            selected: !!root.look && root.look.currentPreset === index
            Accessible.checkable: true
            Accessible.checked: selected
            width: height
            radius: height / 2
            border.width: selected ? 2 : 0
            border.color: ComponentTokens.annotationAccent
            Rectangle {
                anchors.fill: parent
                anchors.margins: swatch.selected ? 4 : 3
                radius: height / 2
                gradient: Gradient {
                    orientation: Gradient.Horizontal
                    GradientStop { position: 0; color: swatch.modelData.startColor }
                    GradientStop { position: 1; color: swatch.modelData.endColor }
                }
                Text {
                    anchors.centerIn: parent
                    visible: swatch.selected
                    text: "✓"
                    color: "white"
                    style: Text.Outline
                    styleColor: "#66000000"
                }
            }
            onTriggered: root.look.applyPreset(index)
        }
    }
    Divider { visible: !root.choosingStyle }
    component Step: Row {
        id: step
        required property string name
        required property int value
        required property int increment
        signal adjusted(int amount)
        spacing: 1
        Chip {
            caption: "−"
            title: step.name + " −"
            onTriggered: step.adjusted(-step.increment)
        }
        Text {
            anchors.verticalCenter: parent.verticalCenter
            width: Math.max(84, implicitWidth + 8)
            horizontalAlignment: Text.AlignHCenter
            text: step.name + " " + step.value + " px"
            font.pixelSize: SemanticTokens.fontSizeCaption
            color: ComponentTokens.annotationInk
        }
        Chip {
            caption: "+"
            title: step.name + " +"
            onTriggered: step.adjusted(step.increment)
        }
    }
    Step {
        visible: !root.choosingStyle
        name: qsTranslate("BeautifyPanel", "Padding")
        increment: 8
        value: root.look ? root.look.padding : 0
        onAdjusted: delta => root.look.padding += delta
    }
    Step {
        visible: !root.choosingStyle
        name: qsTranslate("BeautifyPanel", "Corners")
        increment: 2
        value: root.look ? root.look.cornerRadius : 0
        onAdjusted: delta => root.look.cornerRadius += delta
    }
    Chip {
        visible: !root.choosingStyle
        caption: qsTranslate("BeautifyPanel", "Shadow")
        selected: !!root.look && root.look.shadowEnabled
        Accessible.checkable: true
        Accessible.checked: selected
        onTriggered: root.look.shadowEnabled = !root.look.shadowEnabled
    }
    Chip {
        objectName: "quickCustomize"
        caption: qsTranslate("BeautifyPanel", "Customize") + " ↗"
        selected: true
        onTriggered: root.look.customize()
    }
    Chip {
        objectName: "quickDisable"
        caption: "×"
        title: qsTranslate("BeautifyPanel", "Beautify") + " ×"
        onTriggered: root.look.disable()
    }
}
