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
        model: scroll.displayedRows
        delegate: Rectangle {
            required property var modelData
            width: list.width
            height: modelData.height || 37
        }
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
    function visibleId() {
        const point = scroll.getPosition()
        return point && point.id ? point.id : ""
    }
    function visibleOffset() {
        const point = scroll.getPosition()
        return point && point.id ? point.offset : 0
    }
}
