import QtQuick
import SnapTrayQml

/**
 * SettingsPermissionRow: Permission status row with grant action button.
 *
 * Shows a "Granted" / "Not Granted" status label, an optional description
 * explaining why the permission is needed, and an "Open Settings" button.
 */
Column {
    id: root

    property string label: ""
    property string description: ""
    property bool granted: false
    property string statusOverride: ""

    signal openSettingsClicked()

    width: parent ? parent.width - parent.leftPadding - parent.rightPadding : 0
    spacing: 0

    SettingsRow {
        id: settingsRow
        label: root.label
        width: root.width

        Row {
            anchors.verticalCenter: parent ? parent.verticalCenter : undefined
            spacing: SemanticTokens.spacing8

            Text {
                id: statusText
                text: root.statusOverride || (root.granted ? qsTr("Granted") : qsTr("Not Granted"))
                color: root.statusOverride ? SemanticTokens.textSecondary : root.granted ? SemanticTokens.textSuccess : SemanticTokens.textError
                font.pixelSize: SemanticTokens.fontSizeBody
                font.family: SemanticTokens.fontFamily
                font.letterSpacing: SemanticTokens.letterSpacingDefault
                anchors.verticalCenter: parent.verticalCenter
            }

            SettingsButton {
                text: qsTr("Open Settings")
                // Every permission row has this button (#238): say which
                // permission it opens and its status, which is otherwise
                // only shown as colored text.
                Accessible.name: text + ", " + root.label + ", " + statusText.text
                onClicked: root.openSettingsClicked()
            }
        }
    }

    // Permission description
    Text {
        text: root.description
        color: SemanticTokens.textSecondary
        font.pixelSize: SemanticTokens.fontSizeCaption
        font.family: SemanticTokens.fontFamily
        font.letterSpacing: SemanticTokens.letterSpacingDefault
        visible: root.description.length > 0
        leftPadding: settingsRow.effectiveLabelWidth
        topPadding: 2
        width: root.width
        wrapMode: Text.WordWrap
    }
}
