pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import SnapTrayQml

// A picture someone wants to send ("request") or one that arrived ("received").
DialogBase {
    id: root
    required property var viewModel
    readonly property bool isRequest: viewModel.kind === "request"
    objectName: isRequest ? "deviceSyncRequestCard" : "deviceSyncReceivedCard"
    title: viewModel.title
    subtitle: viewModel.message
    iconText: "⇅"
    dialogWidth: viewModel.cardWidth
    Accessible.role: isRequest ? Accessible.AlertMessage : Accessible.Dialog
    Accessible.name: title
    onCloseRequested: viewModel.trigger(isRequest ? "decline" : "dismiss")

    contentItem: Component {
        Item {
            height: root.viewModel.imageSource.length > 0 ? 196 : 0
            visible: height > 0
            Rectangle {
                anchors.fill: parent
                anchors.leftMargin: 16
                anchors.rightMargin: 16
                radius: DesignSystem.radiusMedium
                color: DesignSystem.inputBackground
                border.width: 1
                border.color: DesignSystem.inputBorder
                Image {
                    objectName: "deviceSyncPreview"
                    anchors.fill: parent
                    anchors.margins: 6
                    source: root.viewModel.imageSource
                    fillMode: Image.PreserveAspectFit
                    asynchronous: true
                    cache: false
                    Accessible.role: Accessible.Graphic
                    Accessible.name: qsTranslate("SnapTray::DeviceSyncController", "Preview")
                }
            }
        }
    }

    buttonBar: Component {
        Item {
            height: 56
            Row {
                anchors.right: parent.right
                anchors.rightMargin: 16
                anchors.verticalCenter: parent.verticalCenter
                spacing: 8

                // Request: Decline / Accept
                DialogButton {
                    objectName: "deviceSyncDecline"
                    visible: root.isRequest
                    text: qsTranslate("SnapTray::DeviceSyncController", "Decline")
                    // The request window does not take focus; if it ever has
                    // focus, the safe choice holds it, never Accept.
                    Component.onCompleted: if (root.isRequest) forceActiveFocus()
                    onClicked: root.viewModel.trigger("decline")
                }
                DialogButton {
                    objectName: "deviceSyncAccept"
                    visible: root.isRequest
                    style: "primary"
                    text: qsTranslate("SnapTray::DeviceSyncController", "Accept")
                    onClicked: root.viewModel.trigger("accept")
                }

                DialogButton {
                    visible: !root.isRequest && root.viewModel.fileActions
                    text: "⋯"
                    style: "ghost"
                    Accessible.name: qsTranslate("SnapTray::DeviceSyncController", "Open")
                    onClicked: fileMenu.popup()
                    Menu {
                        id: fileMenu
                        MenuItem {
                            objectName: "deviceSyncOpen"
                            text: qsTranslate("SnapTray::DeviceSyncController", "Open")
                            onTriggered: root.viewModel.trigger("open")
                        }
                        MenuItem {
                            objectName: "deviceSyncReveal"
                            text: qsTranslate("SnapTray::DeviceSyncController", "Show in Folder")
                            onTriggered: root.viewModel.trigger("reveal")
                        }
                    }
                }
                DialogButton {
                    objectName: "deviceSyncPin"
                    visible: !root.isRequest
                    text: qsTranslate("SnapTray::DeviceSyncController", "Pin")
                    onClicked: root.viewModel.trigger("pin")
                }
                DialogButton {
                    objectName: "deviceSyncCopy"
                    visible: !root.isRequest
                    style: "primary"
                    text: qsTranslate("SnapTray::DeviceSyncController", "Copy")
                    Component.onCompleted: if (!root.isRequest) forceActiveFocus()
                    onClicked: root.viewModel.trigger("copy")
                }
            }
        }
    }
}
