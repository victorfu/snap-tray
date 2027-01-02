import QtQuick
import SnapTrayQml

/**
 * SettingsSection: Section header divider for settings pages.
 *
 * Displays a heading with an optional leading icon and description.
 * Uses token system for all colors and sizes.
 */
Column {
    id: root

    property string title: ""
    property string description: ""
    property url iconSource

    width: {
        const column = parent as Column
        return column ? column.width - column.leftPadding - column.rightPadding : (parent ? parent.width : 0)
    }
    topPadding: ComponentTokens.settingsSectionTopPadding
    spacing: 2

    Row {
        width: parent.width
        spacing: SemanticTokens.spacing8
        SvgIcon {
            id: icon
            visible: root.iconSource.toString().length > 0
            source: root.iconSource
            iconSize: 17
            color: ComponentTokens.settingsSelectionInk
            anchors.verticalCenter: parent.verticalCenter
            Accessible.ignored: true
        }
        Text {
            width: parent.width - (icon.visible ? icon.width + parent.spacing : 0)
            text: root.title
            color: ComponentTokens.settingsSectionText
            font.pixelSize: SemanticTokens.fontSizeH3
            font.weight: Font.DemiBold
            font.family: SemanticTokens.fontFamily
            wrapMode: Text.Wrap
            Accessible.role: Accessible.Heading
        }
    }

    Text {
        width: root.width
        wrapMode: Text.WordWrap
        text: root.description
        color: SemanticTokens.textSecondary
        font.pixelSize: SemanticTokens.fontSizeCaption
        font.family: SemanticTokens.fontFamily
        font.letterSpacing: SemanticTokens.letterSpacingDefault
        visible: root.description.length > 0
    }

    Spacer {}
}
