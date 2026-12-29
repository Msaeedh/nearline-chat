pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id: block
    required property var app
    required property var historyController
    required property string messageId
    property string bodyText: ""
    property string suffix: ""
    property real textSize: 15
    property var likeMessage: null
    readonly property bool lengthy: bodyText.length > 200 || bodyText.split("\n", 7).length > 6
    readonly property bool expanded: !!historyController.expandedMessages[messageId]
    readonly property bool collapsed: lengthy && !expanded
    readonly property string displayedText: {
        if (!collapsed) return bodyText + suffix
        let excerpt = bodyText.slice(0, 200)
        // Do not display half of a supplementary Unicode character.
        if (excerpt.length && /[\uD800-\uDBFF]$/.test(excerpt))
            excerpt = excerpt.slice(0, -1)
        return excerpt + (excerpt.length < bodyText.length ? "…" : "") + suffix
    }
    spacing: 1
    Label {
        objectName: "messageText_" + block.messageId
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        text: block.displayedText
        textFormat: Text.PlainText
        color: block.app.ink
        font.pixelSize: block.textSize
        wrapMode: Text.Wrap
        maximumLineCount: block.collapsed ? 6 : 2147483647
        elide: block.collapsed ? Text.ElideRight : Text.ElideNone
        TapHandler {
            enabled: !!block.likeMessage && block.enabled
            acceptedButtons: Qt.LeftButton
            gesturePolicy: TapHandler.DragThreshold
            onDoubleTapped: if (block.likeMessage) block.likeMessage()
        }
    }
    NLButton {
        objectName: "expandMessage_" + block.messageId
        visible: block.lengthy
        text: block.expanded ? qsTr("Show less") : qsTr("Show more")
        Accessible.name: text
        ink: block.app.accent
        base: block.app.raised
        stroke: block.app.divider
        focusColor: block.app.accent
        implicitHeight: Qt.platform.os === "android" ? 44 : 34
        topPadding: 3
        bottomPadding: 3
        leftPadding: 8
        rightPadding: 8
        onClicked: block.historyController.toggleMessageExpansion(block.messageId)
    }
}
