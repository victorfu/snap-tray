pragma ComponentBehavior: Bound

import QtQuick
import SnapTrayQml

DialogBase {
    id: root

    required property var viewModel
    property bool stillMissing: false

    title: viewModel ? viewModel.title : ""
    iconText: "MP4"
    dialogWidth: 480
    onCloseRequested: viewModel.cancel()

    contentItem: Component {
        Column {
            padding: 16
            spacing: 12

            Text {
                width: root.width - 32
                text: qsTr("SnapTray needs FFmpeg for screen recording and editing on Linux. On Ubuntu, open Terminal and run this command.")
                wrapMode: Text.Wrap
                color: SemanticTokens.textPrimary
                font.family: SemanticTokens.fontFamily
                font.pixelSize: SemanticTokens.fontSizeBody
            }

            Rectangle {
                width: root.width - 32
                height: copy.height + 12
                radius: SemanticTokens.radiusSmall
                color: ComponentTokens.inputBackground
                border.color: ComponentTokens.inputBorder
                Text {
                    anchors.left: parent.left
                    anchors.leftMargin: 12
                    anchors.verticalCenter: parent.verticalCenter
                    text: root.viewModel ? root.viewModel.command : ""
                    font.family: "monospace"
                    font.pixelSize: SemanticTokens.fontSizeBody
                    color: SemanticTokens.textPrimary
                }
                DialogButton {
                    id: copy
                    objectName: "copyCommand"
                    anchors.right: parent.right
                    anchors.rightMargin: 6
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("Copy")
                    feedbackText: qsTr("Copied")
                    onClicked: {
                        root.viewModel.copyCommand()
                        showFeedback()
                    }
                }
            }

            Text {
                width: root.width - 32
                wrapMode: Text.Wrap
                text: root.stillMissing
                    ? qsTr("Still unable to run ffmpeg or ffprobe. Check that both are installed, executable and on your PATH.")
                    : qsTr("When installation finishes, choose Try Again to continue.")
                color: SemanticTokens.textPrimary
                font.family: SemanticTokens.fontFamily
                font.pixelSize: SemanticTokens.fontSizeBody
            }
        }
    }

    buttonBar: Component {
        Row {
            padding: 16
            spacing: 8
            layoutDirection: Qt.RightToLeft
            DialogButton {
                objectName: "retry"
                text: qsTr("Try Again")
                style: "primary"
                onClicked: root.stillMissing = !root.viewModel.retry()
            }
            DialogButton {
                text: qsTr("Cancel")
                onClicked: root.closeRequested()
            }
        }
    }
}
