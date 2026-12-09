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
            height: messageRowData.height || 37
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
        onClicked: win.jumps++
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
