pragma ComponentBehavior: Bound
import QtQuick

// Own the displayed row snapshot and expose a stable model for delegates.
// A new QVariantList for a receipt must not rebuild the timeline.
NLButton {
    id: control
    required property ListView history
    required property string conversation
    required property var rows
    property string displayedConversation: ""
    property var displayedRows: []
    readonly property alias historyModel: stableRows
    readonly property bool canShowTimeline: conversation === displayedConversation && !waitingForInitialRows
    ListModel { id: stableRows; dynamicRoles: true }
    // Expansion belongs to the message ID, not to a disposable ListView
    // delegate. Read receipts and reactions must not collapse visible text.
    property var expandedMessages: ({})
    function toggleMessageExpansion(messageId) {
        if (!messageId || conversation !== displayedConversation) return
        const previous = getPosition(true)
        const next = Object.assign({}, expandedMessages)
        if (next[messageId]) delete next[messageId]
        else next[messageId] = true
        expandedMessages = next
        const target = displayedConversation
        Qt.callLater(function() {
            if (target === conversation && target === displayedConversation && previous)
                restore(previous)
        })
    }
    property var positions: new Map()
    property bool initialized: false
    property string unreadBoundary: ""
    readonly property string highlightedMessageId: conversation === displayedConversation ? replyTarget : ""
    property string replyTarget: ""
    property var replyReturnPosition: null
    Timer {
        id: replyHighlightTimer
        interval: 2000
        repeat: false
        onTriggered: control.replyTarget = ""
    }
    function highlightReply(messageId) {
        if (!messageId || conversation !== displayedConversation) return
        replyTarget = messageId
        replyHighlightTimer.restart()
    }
    function jumpToReply(messageId, index) {
        if (!messageId || index < 0 || conversation !== displayedConversation) return false
        // Capture an anchored viewport even when we were at the current end:
        // new arrivals must not move the saved origin of this reply jump.
        replyReturnPosition = getPosition(true)
        history.cancelFlick()
        history.forceLayout()
        history.positionViewAtIndex(index, ListView.Center)
        history.forceLayout()
        lastPosition = getPosition() || lastPosition
        highlightReply(messageId)
        return true
    }
    function goDown() {
        const saved = replyReturnPosition
        replyReturnPosition = null
        if (!saved) { jumpToLatest(); return }
        history.cancelFlick()
        restore(saved)
    }
    property bool foreground: Qt.application.state === Qt.ApplicationActive
    readonly property bool canTrackRead: foreground && !settlingForeground && !positioning && canShowTimeline
    property bool settlingForeground: false
    property string suspendedConversation: ""
    property var suspendedUnread: new Set()
    property bool suspendedAtLatest: false
    property bool positioning: true
    property bool waitingForInitialRows: false
    property string pendingConversation: ""
    property var visibleReadQueue: new Set()
    signal readBatch(string targetConversation, var messageIds)
    readonly property bool atLatest: history.atYEnd
        || history.contentHeight + history.topMargin + history.bottomMargin <= history.height
    property var lastPosition: null
    property real viewportHeight: 0
    property string viewportAdjustmentConversation: ""

    anchors.right: history.right
    anchors.rightMargin: 16
    anchors.bottom: history.bottom
    anchors.bottomMargin: 10
    z: 3
    visible: history.visible && displayedConversation.length > 0 && history.count > 0 && (!atLatest || !!replyReturnPosition)
    objectName: "jumpToLatestMessage"
    Accessible.name: replyReturnPosition ? qsTr("Return to the reply") : qsTr("Jump to latest message")
    text: "↓"
    font.pixelSize: 17
    width: 44
    height: 44
    padding: 0
    background: Item {
        Rectangle {
            anchors.centerIn: parent
            width: 30
            height: 30
            radius: 15
            color: control.down ? Qt.darker(control.base, 1.17) : control.base
            border.color: control.visualFocus ? control.focusColor : control.stroke
            border.width: control.visualFocus ? 2 : 1
        }
    }
    onClicked: goDown()

    Component.onCompleted: {
        viewportHeight = history.height
        initialized = true
        scheduleUpdate()
    }
    onConversationChanged: {
        replyHighlightTimer.stop()
        replyTarget = ""
        replyReturnPosition = null
        scheduleUpdate()
    }
    onRowsChanged: scheduleUpdate()
    onForegroundChanged: {
        if (!initialized) return
        if (!foreground) {
            visibleReadQueue.clear()
            settlingForeground = false
            suspendedConversation = displayedConversation
            suspendedUnread = new Set(displayedRows.filter(row => row.homeUnread).map(row => row.messageId))
            const position = getPosition() || lastPosition
            suspendedAtLatest = !position || !!position.bottom
        } else {
            // Let the timeline position and divider settle before rows can be
            // reported as viewed, including a receive queued just before focus.
            settlingForeground = true
            scheduleUpdate()
        }
    }

    Connections {
        target: control.history
        function onHeightChanged() { control.adjustToViewport() }
    }

    function adjustToViewport() {
        const previousHeight = viewportHeight
        viewportHeight = history.height
        if (!initialized || !previousHeight || positioning || !canShowTimeline
            || !history.visible || !history.count || history.moving)
            return
        const last = history.itemAtIndex(history.count - 1)
        if (last && nearEnd(last, previousHeight)) {
            viewportAdjustmentConversation = displayedConversation
            Qt.callLater(maintainEnd)
        }
    }

    function nearEnd(last, height) {
        return last.y + last.height + history.bottomMargin - (history.contentY + height) <= 2
    }

    function maintainEnd() {
        // Layout work from a prior chat must not override first-unread placement.
        const target = viewportAdjustmentConversation
        viewportAdjustmentConversation = ""
        if (target.length && target === conversation && target === displayedConversation
            && canShowTimeline && !positioning && history.visible && !history.moving)
            jumpToLatest()
    }

    function reportViewed(id) {
        if (!canTrackRead || !id || conversation !== displayedConversation) return
        if (pendingConversation !== displayedConversation) visibleReadQueue.clear()
        pendingConversation = displayedConversation
        visibleReadQueue.add(id)
        Qt.callLater(flushViewed)
    }
    function flushViewed() {
        const ids = Array.from(visibleReadQueue)
        visibleReadQueue.clear()
        if (canTrackRead && ids.length && pendingConversation === conversation) readBatch(pendingConversation, ids)
    }

    function scheduleUpdate() {
        if (initialized) Qt.callLater(updateRows)
    }

    function getPosition(preserveBottomAnchor) {
        if (!history.count || !history.height || !history.width) return null
        history.forceLayout()
        const last = history.itemAtIndex(history.count - 1)
        if (!preserveBottomAnchor && (history.atYEnd || (last && nearEnd(last, history.height)))) return {bottom: true}
        const top = history.contentY
        const x = history.contentX + 1
        const maxY = top + history.height
        // indexAt only accepts points inside an instantiated delegate. Skip
        // top margins and spacing, then record the first visible message.
        for (let y = top + 0.1; y < maxY; y += 1) {
            const index = history.indexAt(x, y)
            if (index < 0) continue
            const row = history.itemAtIndex(index)
            const item = displayedRows[index]
            return row && item && item.messageId
                ? {id: item.messageId, offset: row.y - top}
                : null
        }
        return null
    }

    function replaceRows(nextRows, newConversation) {
        if (newConversation) stableRows.clear()
        const desired = new Set(nextRows.map(row => row.messageId))
        for (let i = stableRows.count - 1; i >= 0; --i) {
            if (!desired.has(stableRows.get(i).stableMessageId)) stableRows.remove(i)
        }
        for (let index = 0; index < nextRows.length; ++index) {
            const row = nextRows[index]
            const id = row.messageId
            if (index >= stableRows.count) {
                stableRows.append({stableMessageId: id, messageRowData: row})
                continue
            }
            if (stableRows.get(index).stableMessageId !== id) {
                let found = index + 1
                while (found < stableRows.count && stableRows.get(found).stableMessageId !== id) ++found
                if (found < stableRows.count) stableRows.move(found, index, 1)
                else {
                    stableRows.insert(index, {stableMessageId: id, messageRowData: row})
                    continue
                }
            }
            stableRows.setProperty(index, "messageRowData", row)
        }
    }

    function jumpToLatest() {
        lastPosition = {bottom: true}
        if (history.count) {
            history.cancelFlick()
            history.forceLayout()
            history.positionViewAtEnd()
            // With variable-height delegates, ListView can initially land on
            // an estimate. Use the instantiated last row for the exact end.
            history.forceLayout()
            const last = history.itemAtIndex(history.count - 1)
            if (last)
                history.contentY = Math.max(history.originY - history.topMargin,
                    last.y + last.height + history.bottomMargin - history.height)
        }
    }

    function restore(position) {
        history.forceLayout()
        if (!history.count) return
        if (!position || position.bottom) {
            jumpToLatest()
            return
        }
        const index = displayedRows.findIndex(row => row.messageId === position.id)
        if (index < 0) {
            jumpToLatest()
            return
        }
        let row = history.itemAtIndex(index)
        // Avoid seeking to a new index when Qt kept the same delegate alive.
        if (!row) {
            history.positionViewAtIndex(index, ListView.Beginning)
            history.forceLayout()
            row = history.itemAtIndex(index)
        }
        if (!row) {
            jumpToLatest()
            return
        }
        const minY = history.originY - history.topMargin
        const maxY = Math.max(minY, history.originY + history.contentHeight
                             + history.bottomMargin - history.height)
        history.contentY = Math.max(minY, Math.min(maxY, row.y - position.offset))
        lastPosition = position
    }

    function updateRows() {
        const nextConversation = conversation
        const nextRows = nextConversation.length ? (rows || []) : []
        const previous = getPosition() || lastPosition
        positioning = true
        const switching = displayedConversation !== nextConversation
        if (switching) {
            viewportAdjustmentConversation = ""
            if (displayedConversation.length && previous)
                positions.set(displayedConversation, previous)
            waitingForInitialRows = nextConversation.length > 0
            expandedMessages = ({})
            unreadBoundary = ""
            lastPosition = positions.get(nextConversation) || null
            displayedConversation = nextConversation
        } else if (!waitingForInitialRows) {
            lastPosition = previous
            if (unreadBoundary.length && !nextRows.some(row => row.messageId === unreadBoundary))
                unreadBoundary = ""
        }
        if (waitingForInitialRows && nextRows.length) {
            waitingForInitialRows = false
            const firstUnread = nextRows.find(row => !!row.homeUnread)
            if (firstUnread && firstUnread.messageId) {
                unreadBoundary = firstUnread.messageId
                lastPosition = {id: unreadBoundary, offset: 0}
            }
        }
        if (foreground && suspendedConversation.length) {
            if (!switching && nextConversation === suspendedConversation) {
                const firstNewUnread = nextRows.find(row => !!row.homeUnread
                                                      && !suspendedUnread.has(row.messageId))
                if (firstNewUnread) {
                    const firstUnread = nextRows.find(row => !!row.homeUnread)
                    unreadBoundary = firstUnread.messageId
                    if (suspendedAtLatest)
                        lastPosition = {id: unreadBoundary, offset: 0}
                }
            }
            suspendedConversation = ""
            suspendedUnread.clear()
        }
        replaceRows(nextRows, switching)
        displayedRows = nextRows
        restore(lastPosition)
        positioning = false
        if (foreground) settlingForeground = false
    }
}
