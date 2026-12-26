import QtQuick
import SnapTrayQml

/**
 * Toast notification — Linear app aesthetic.
 *
 * Ultra-minimal, crisp dark surface with subtle 1px borders, micro-gradients,
 * and a gentle status symbol. No heavy accent strips.
 *
 * Controlled from C++ via properties: level, title, message, anchorMode.
 * Call show() to display and startHide() to dismiss.
 */
Item {
    id: root

    // ---- Public properties set from C++ ----
    property int level: 3              // 0=Success, 1=Error, 2=Warning, 3=Info
    property string title: ""
    property string message: ""
    property int anchorMode: 0         // 0=ScreenTopRight, 1=ParentTopCenter, 2=NearRect
    property int displayDuration: ComponentTokens.toastDisplayDuration
    property bool fixedWidth: false    // true for screen-level (320px), false for auto-width

    // ---- Theme ----
    readonly property bool isDark: ThemeManager ? ThemeManager.isDarkMode : false

    // ---- Signals ----
    signal hideFinished()

    // ---- Status symbol color (from token system) ----
    readonly property color statusColor: {
        switch (level) {
        case 0: return SemanticTokens.statusSuccess
        case 1: return SemanticTokens.statusError
        case 2: return SemanticTokens.statusWarning
        case 3: return SemanticTokens.statusInfo
        }
        return SemanticTokens.statusInfo
    }

    // ---- Surface colors (from token system) ----
    readonly property color surfaceBg: ComponentTokens.toastBackground
    readonly property color surfaceBorder: ComponentTokens.toastBorder
    readonly property color titleColor: ComponentTokens.toastTitleText
    readonly property color messageColor: ComponentTokens.toastMessageText

    // ---- Computed width ----
    readonly property string announcementText: message.length ? title + ". " + message : title
    Accessible.role: Accessible.AlertMessage
    Accessible.name: announcementText
    readonly property int preferredWidth: ComponentTokens.toastScreenWidth
    property int maximumWidth: preferredWidth
    readonly property int markerSize: ComponentTokens.iconSizeToolbar
    width: Math.min(maximumWidth, fixedWidth ? ComponentTokens.toastScreenWidth : computedAutoWidth)
    height: contentColumn.height + ComponentTokens.toastPaddingV * 2

    readonly property int computedAutoWidth: {
        var textW = Math.max(titleMetrics.advanceWidth, 80)
        if (root.message.length > 0) {
            textW = Math.max(textW, messageMetrics.advanceWidth)
        }
        return ComponentTokens.toastIconLeftMargin + markerSize + ComponentTokens.toastIconTextGap + textW + ComponentTokens.toastPaddingH + SemanticTokens.spacing4
    }

    TextMetrics {
        id: titleMetrics
        font.pixelSize: ComponentTokens.toastTitleFontSize
        font.weight: Font.Medium
        font.family: SemanticTokens.fontFamily
        text: root.title
    }

    TextMetrics {
        id: messageMetrics
        font.pixelSize: ComponentTokens.toastMessageFontSize
        font.weight: Font.Normal
        font.family: SemanticTokens.fontFamily
        text: root.message
    }

    // ---- Visual state ----
    opacity: 0
    visible: false

    // ---- Toast body ----
    Item {
        id: toastBody
        anchors.fill: parent

        // Main surface
        Rectangle {
            id: surface
            anchors.fill: parent
            radius: ComponentTokens.toastRadius
            color: surfaceBg

            // 1px hairline border
            border.width: 1
            border.color: surfaceBorder
        }

        // Content row: status symbol + text
        Row {
            id: contentRow
            anchors.left: parent.left
            anchors.leftMargin: ComponentTokens.toastIconLeftMargin
            anchors.verticalCenter: parent.verticalCenter
            spacing: ComponentTokens.toastIconTextGap

            Rectangle {
                width: root.markerSize
                height: width
                radius: width / 2
                anchors.verticalCenter: parent.verticalCenter
                color: "transparent"
                border.color: root.statusColor
                Text {
                    anchors.centerIn: parent
                    text: ["✓", "×", "!", "i"][root.level] || "i"
                    color: root.titleColor
                    font.pixelSize: ComponentTokens.toastMessageFontSize
                    font.bold: true
                }
            }

            // Text column
            Column {
                id: contentColumn
                anchors.verticalCenter: parent.verticalCenter
                spacing: root.message.length > 0 ? ComponentTokens.toastTitleMessageGap : 0
                width: Math.max(1, root.width - ComponentTokens.toastIconLeftMargin - root.markerSize
                    - ComponentTokens.toastIconTextGap - ComponentTokens.toastPaddingH)

                Text {
                    id: titleText
                    text: root.title
                    // Messages can carry names chosen by other devices: never markup.
                    textFormat: Text.PlainText
                    color: root.titleColor
                    font.pixelSize: ComponentTokens.toastTitleFontSize
                    font.weight: Font.Medium
                    font.family: SemanticTokens.fontFamily
                    width: parent.width
                    wrapMode: Text.Wrap
                    // Letter spacing for Linear crispness
                    font.letterSpacing: SemanticTokens.letterSpacingDefault
                }

                Text {
                    id: messageText
                    text: root.message
                    textFormat: Text.PlainText
                    color: root.messageColor
                    font.pixelSize: ComponentTokens.toastMessageFontSize
                    font.weight: Font.Normal
                    font.family: SemanticTokens.fontFamily
                    width: parent.width
                    wrapMode: Text.Wrap
                    visible: root.message.length > 0
                    font.letterSpacing: SemanticTokens.letterSpacingDefault
                }
            }
        }
    }

    // ---- Display timer ----
    Timer {
        id: displayTimer
        interval: root.displayDuration
        repeat: false
        onTriggered: root.startHide()
    }

    // ---- Show animation (snappy, Linear-style) ----
    ParallelAnimation {
        id: showAnimation
        NumberAnimation {
            target: root
            property: "opacity"
            from: 0; to: 1
            duration: ComponentTokens.toastShowDuration
            easing.type: Easing.OutCubic
        }
    }

    // ---- Hide animation ----
    ParallelAnimation {
        id: hideAnimation
        NumberAnimation {
            target: root
            property: "opacity"
            to: 0
            duration: ComponentTokens.toastHideDuration
            easing.type: Easing.InCubic
        }
        onFinished: {
            root.visible = false
            root.hideFinished()
        }
    }

    // ---- Public methods ----
    function cancelPendingHide() {
        displayTimer.stop()
        hideAnimation.stop()
    }

    function show() {
        cancelPendingHide()
        visible = true
        showAnimation.start()
        displayTimer.restart()
    }

    function startHide() {
        displayTimer.stop()
        showAnimation.stop()
        hideAnimation.start()
    }
}
