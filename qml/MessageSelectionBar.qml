pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id: selection
    required property var app
    required property string conversation
    required property var rows
    required property var deleteHere
    property var deleteEveryone: null
    // Nearby queues remote mutations locally. Relay and account mutations are
    // confirmed asynchronously and only allow one in-flight request.
    property bool asynchronous: false
    property var ids: []
    property var queue: []
    property string awaiting: ""
    property bool forEveryone: false
    property int failures: 0
    property string notice: ""
    readonly property bool active: ids.length > 0
    readonly property bool running: queue.length > 0 || awaiting.length > 0
    readonly property bool confirming: confirm.opened
    readonly property var eligible: {
        const counts = new Map()
        for (const row of rows || []) {
            const id = row.messageId || row.id
            if (id) counts.set(id, (counts.get(id) || 0) + 1)
        }
        // Some Room transports can display the same message ID from different
        // senders. Existing delete APIs take an ID only, so don't guess.
        return (rows || []).filter(row => {
            const id = row.messageId || row.id
            return id && counts.get(id) === 1 && !row.messageDeleted && !row.selectionBlocked
        })
    }
    readonly property var eligibleIds: new Set(eligible.map(row => row.messageId || row.id))
    readonly property var remoteIds: new Set(eligible.filter(row => row.outgoing
        && ["sent", "accepted", "read"].includes(row.delivery))
        .map(row => row.messageId || row.id))
    readonly property bool canDeleteEveryone: !!deleteEveryone && active && ids.every(id => remoteIds.has(id))

    objectName: "chatMessageSelection"
    visible: !!conversation && (active || running)
    spacing: 4
    onConversationChanged: reset()

    function reset() {
        deadline.stop()
        ids = []
        queue = []
        awaiting = ""
        notice = ""
        confirm.close()
    }
    function has(id) { return ids.includes(id) }
    function toggle(id) {
        if (!conversation || running || !eligibleIds.has(id)) return
        notice = ""
        ids = has(id) ? ids.filter(item => item !== id) : ids.concat([id])
    }
    function begin(everyone) {
        if (running || !active || (everyone && !canDeleteEveryone)) return
        notice = ""
        forEveryone = everyone
        failures = 0
        queue = ids.slice()
        next()
    }
    function next() {
        if (!conversation || awaiting.length) return
        if (!queue.length) {
            if (failures) notice = qsTr("Could not delete %1 selected messages.").arg(failures)
            else confirm.close()
            return
        }
        const id = queue[0]
        const handler = forEveryone ? deleteEveryone : deleteHere
        awaiting = id
        queue = queue.slice(1)
        const valid = forEveryone ? remoteIds.has(id) : eligibleIds.has(id)
        if (!handler || !valid || !handler(id)) complete(id, false)
        else if (!forEveryone || !asynchronous) complete(id, true)
        else deadline.restart()
    }
    function complete(id, ok) {
        if (!awaiting.length || id !== awaiting) return
        deadline.stop()
        awaiting = ""
        if (ok) ids = ids.filter(item => item !== id)
        else failures++
        // Yield for model updates and don't recurse through a long history.
        Qt.callLater(selection.next)
    }
    Timer {
        id: deadline
        interval: 28000
        onTriggered: {
            // The first request may still reach the server; do not send the
            // rest after a timeout or treat the first one as rejected.
            selection.awaiting = ""
            selection.queue = []
            selection.notice = qsTr("Deletion was not confirmed. Check the conversation before retrying.")
        }
    }

    RowLayout {
        Layout.fillWidth: true
        Label {
            Layout.fillWidth: true
            color: selection.app.ink
            text: qsTr("%1 selected").arg(selection.ids.length)
            elide: Text.ElideRight
        }
        NLButton {
            text: qsTr("Done")
            base: selection.app.raised; ink: selection.app.ink; stroke: selection.app.divider; focusColor: selection.app.accent
            enabled: !selection.running
            onClicked: selection.reset()
        }
        NLButton {
            objectName: "deleteSelectedMessages"
            text: qsTr("Delete…")
            base: selection.app.raised; ink: selection.app.ink; stroke: selection.app.divider; focusColor: selection.app.accent
            enabled: selection.active && !selection.running
            onClicked: { selection.notice = ""; confirm.open() }
        }
    }
    Popup {
        id: confirm
        parent: Overlay.overlay
        anchors.centerIn: Overlay.overlay
        width: Math.min(380, parent ? Math.max(100, parent.width - 22) : 360)
        padding: 14
        modal: true
        focus: true
        closePolicy: selection.running ? Popup.NoAutoClose : Popup.CloseOnEscape | Popup.CloseOnPressOutside
        background: Rectangle { radius: 14; color: selection.app.sidebar; border.color: selection.app.divider }
        contentItem: ColumnLayout {
            LayoutMirroring.enabled: !!selection.app.rtl
            LayoutMirroring.childrenInherit: true
            spacing: 7
            Label {
                Layout.fillWidth: true
                color: selection.app.ink
                font.bold: true
                wrapMode: Text.Wrap
                text: selection.running ? qsTr("Deleting messages…")
                    : qsTr("Delete %1 selected messages?").arg(selection.ids.length)
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: selection.app.hint
                text: selection.notice.length ? selection.notice : selection.canDeleteEveryone
                    ? qsTr("Delete from this device only, or delete for everyone when the changes sync.")
                    : qsTr("Delete for everyone is available only if every selected message is yours, sent, and supported by this chat.")
            }
            NLButton {
                Layout.fillWidth: true
                objectName: "bulkDeleteForMe"
                enabled: !selection.running && selection.active
                text: qsTr("Delete for me")
                base: selection.app.raised; ink: selection.app.ink; stroke: selection.app.divider; focusColor: selection.app.accent
                onClicked: selection.begin(false)
            }
            NLButton {
                Layout.fillWidth: true
                objectName: "bulkDeleteForEveryone"
                visible: selection.canDeleteEveryone
                enabled: !selection.running
                text: qsTr("Delete for everyone")
                base: selection.app.raised; ink: selection.app.ink; stroke: selection.app.divider; focusColor: selection.app.accent
                onClicked: selection.begin(true)
            }
            NLButton {
                Layout.alignment: Qt.AlignRight
                enabled: !selection.running
                text: qsTr("Cancel")
                base: selection.app.raised; ink: selection.app.ink; stroke: selection.app.divider; focusColor: selection.app.accent
                onClicked: confirm.close()
            }
        }
    }
}
