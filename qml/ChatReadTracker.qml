pragma ComponentBehavior: Bound
import QtQuick

Timer {
    id: tracker
    required property ListView viewport
    required property Item row
    required property string messageId
    required property bool eligible
    property bool reported: false
    signal viewed()
    // Measure only the portion that overlaps the visible scroll viewport.
    // A tall message can still be read without having to fit on screen.
    property real leadingInset: 0
    readonly property real readHeight: row.height - leadingInset
    readonly property real overlap: Math.min(row.y + row.height, viewport.contentY + viewport.height)
                                 - Math.max(row.y + leadingInset, viewport.contentY)
    onMessageIdChanged: reported = false
    interval: 450
    repeat: false
    running: !reported && messageId.length > 0 && eligible && viewport.visible
             && !viewport.moving && overlap >= Math.min(readHeight * 0.6, viewport.height * 0.6)
             && overlap > 0
    onTriggered: {
        reported = true
        viewed()
    }
}
