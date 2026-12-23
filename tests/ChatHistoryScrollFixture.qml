pragma ComponentBehavior: Bound
import QtQuick
import "../qml"

Window {
    id: win
    width: 410
    height: 350
    visible: true
    property string conversation: "one"
    property var rows: []
    property int jumps: 0
    property int delegateGeneration: 0
    property bool chatForeground: true
    property bool trackReads: false
    property var reportedIds: []
    QtObject {
        id: theme
        property color ink: "#1d2b24"
        property color accent: "#209060"
        property color raised: "#ffffff"
        property color divider: "#d7dcd3"
    }
    ListView {
        id: list
        objectName: "history"
        anchors.fill: parent
        anchors.margins: 15
        visible: win.conversation.length > 0 && count > 0
        topMargin: 13
        bottomMargin: 17
        spacing: 7
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        opacity: scroll.canShowTimeline ? 1 : 0
        model: scroll.historyModel
        delegate: Rectangle {
            required property var messageRowData
            width: list.width
            height: (messageRowData.text ? messageBody.implicitHeight : (messageRowData.height || 37)) + marker.height
            id: row
            property alias textBlock: messageBody
            UnreadDivider {
                id: marker
                width: row.width
                ink: "#209060"
                visible: win.trackReads && row.messageRowData.messageId === scroll.unreadBoundary
            }
            ExpandableMessageText {
                id: messageBody
                objectName: "testMessageText_" + row.messageRowData.messageId
                width: row.width
                y: marker.height
                visible: !!row.messageRowData.text
                app: theme
                historyController: scroll
                messageId: row.messageRowData.messageId
                bodyText: row.messageRowData.text || ""
            }
            ChatReadTracker {
                viewport: list
                row: row
                messageId: row.messageRowData.messageId
                leadingInset: marker.height
                eligible: win.trackReads && scroll.canTrackRead && !!row.messageRowData.homeUnread
                onViewed: scroll.reportViewed(messageId)
            }
            property int serial: 0
            Component.onCompleted: serial = ++win.delegateGeneration
        }
    }
    ChatAutoscroll {
        id: autoscroll
        objectName: "autoScroll"
        history: list
        conversation: scroll.displayedConversation
        windowActive: win.active
        accent: "#209060"
        surface: "#111917"
    }
    ChatHistoryScroll {
        id: scroll
        objectName: "scroll"
        conversation: win.conversation
        rows: win.rows
        history: list
        foreground: win.chatForeground
        onReadBatch: (target, ids) => { win.reportedIds = win.reportedIds.concat(ids) }
        onClicked: win.jumps++
    }
    function messageTextAt(index) {
        const row = list.itemAtIndex(index)
        return row ? row.textBlock.displayedText : ""
    }
    function messageCollapsedAt(index) {
        const row = list.itemAtIndex(index)
        return row ? row.textBlock.collapsed : false
    }
    function seek(index, offset) {
        list.positionViewAtIndex(index, ListView.Beginning)
        list.forceLayout()
        list.contentY = list.itemAtIndex(index).y - offset
        list.forceLayout()
    }
    function delegateSerial(index) {
        const item = list.itemAtIndex(index)
        return item ? item.serial : -1
    }
    function visibleId() {
        const point = scroll.getPosition()
        return point && point.id ? point.id : ""
    }
    function visibleOffset() {
        const point = scroll.getPosition()
        return point && point.id ? point.offset : 0
    }
}
