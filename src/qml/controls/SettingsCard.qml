import QtQuick
import SnapTrayQml

// Preserve the Column padding contract used by SettingsRow and SettingsToggle.
Rectangle {
    id: root

    default property alias content: rows.data
    property bool highlighted: false
    property int trailingInset: 0
    readonly property real contentWidth: rows.width - rows.leftPadding - rows.rightPadding

    width: {
        const column = parent as Column
        return column ? column.width - column.leftPadding - column.rightPadding : (parent ? parent.width : 0)
    }
    implicitHeight: rows.implicitHeight
    radius: ComponentTokens.settingsCardRadius
    color: highlighted ? ComponentTokens.settingsSidebarActiveItem : ComponentTokens.settingsCard
    border.width: 1
    border.color: SemanticTokens.highContrast ? ComponentTokens.settingsControlEdge : ComponentTokens.settingsDivider

    Column {
        id: rows
        width: root.width - root.trailingInset
        leftPadding: ComponentTokens.compactButtonTarget + SemanticTokens.spacing4
        rightPadding: SemanticTokens.spacing16
        topPadding: root.highlighted ? SemanticTokens.spacing16 : SemanticTokens.spacing12
        bottomPadding: topPadding
        spacing: SemanticTokens.spacing8
    }
}
