pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The window owns this popup. Message delegates may be recycled as receipts,
// presence or reactions change; never keep a reference to a delegate here.
Popup {
    id: picker
    objectName: "messageReactionPicker"
    required property var app
    required property string contextKey
    required property var messages
    required property string blockedReason
    required property var submitReaction
    required property var copyText
    required property var saveAttachment
    property string peerName: ""
    property string targetContext: ""
    property string targetId: ""
    property string error: ""
    property string page: "actions"
    property point requestedPosition
    readonly property var choices: ["👍", "❤️", "😂", "😮", "😢", "🎉"]
    readonly property var target: targetId && targetContext === contextKey
        ? (messages || []).find(row => row.messageId === targetId) || null : null
    readonly property bool media: !!target && ["voice", "room-voice", "file", "room-file"].includes(target.kind)
    readonly property bool storedMedia: media && !!(target.data || target.archivePath || target.localCopy)
    readonly property var readers: {
        if (!target || !target.outgoing) return []
        const seen = target.seenBy || []
        if (seen.length) return seen.map(person => typeof person === "string" ? person : person.name).filter(Boolean)
        return target.delivery === "read" && peerName.length ? [peerName] : []
    }
    readonly property string currentReaction: {
        if (!target) return ""
        const mine = (target.reactions || []).find(row => row.reactedByMe)
        return mine ? mine.emoji : target.myReaction || ""
    }
    readonly property string unavailable: {
        if (!target) return qsTr("This message is no longer available.")
        if (target.outgoing && !["sent", "accepted", "read"].includes(target.delivery))
            return qsTr("Wait for this message to be sent before reacting.")
        return blockedReason
    }
    parent: Overlay.overlay
    x: Math.max(8, Math.min(requestedPosition.x, parent ? parent.width - width - 8 : 8))
    y: Math.max(8, Math.min(requestedPosition.y, parent ? parent.height - height - 8 : 8))
    modal: true
    dim: false
    focus: true
    // Close on an independent tap outside, not the release of the touch that opened it.
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    padding: 10
    width: Math.min(page === "actions" ? 244 : 300, parent ? Math.max(100, parent.width - 16) : 300)
    onContextKeyChanged: if (visible && contextKey !== targetContext) close()
    onClosed: {
        targetId = ""
        targetContext = ""
        error = ""
        page = "actions"
    }

    function openFor(messageId, scenePosition) {
        if (!messageId || !contextKey) return
        targetContext = contextKey
        targetId = messageId
        if (!target) return
        error = ""
        page = "actions"
        requestedPosition = parent ? parent.mapFromItem(null, scenePosition.x, scenePosition.y) : scenePosition
        open()
    }
    function choose(emoji) {
        if (unavailable.length) return
        if (!submitReaction(targetId, emoji === currentReaction ? "" : emoji)) {
            error = qsTr("Could not save your reaction. Try again.")
            return
        }
        close()
    }

    background: Rectangle {
        radius: 14
        color: picker.app.sidebar
        border.color: picker.app.divider
    }
    component Choice: NLButton {
        base: picker.app.raised
        ink: picker.app.ink
        stroke: picker.app.divider
        focusColor: picker.app.accent
        implicitHeight: 44
    }
    contentItem: ColumnLayout {
        LayoutMirroring.enabled: !!picker.app.rtl
        LayoutMirroring.childrenInherit: true
        spacing: 5
        Label {
            text: !picker.target ? qsTr("Message no longer available") : picker.page === "reactions" ? qsTr("React to message")
                : picker.page === "seen" ? qsTr("Seen by · ") + picker.readers.length : qsTr("Message actions")
            color: picker.app.ink
            font.weight: Font.DemiBold
            Layout.fillWidth: true
        }
        Choice {
            objectName: "messageMenuCopy"
            visible: picker.page === "actions" && !!picker.target && !picker.media && !!picker.target.text
            text: qsTr("Copy message")
            Layout.fillWidth: true
            onClicked: {
                picker.copyText(picker.target.text)
                picker.close()
            }
        }
        Choice {
            objectName: "messageMenuSave"
            visible: picker.page === "actions" && picker.media
            enabled: picker.storedMedia
            text: qsTr("Save as…")
            Layout.fillWidth: true
            onClicked: {
                const payload = picker.target.kind === "room-voice"
                              ? Object.assign({}, picker.target, {kind: "voice"}) : picker.target
                picker.close()
                picker.saveAttachment(payload)
            }
        }
        Choice {
            objectName: "messageMenuReact"
            visible: picker.page === "actions" && !!picker.target
            text: qsTr("React")
            Layout.fillWidth: true
            onClicked: picker.page = "reactions"
        }
        Choice {
            objectName: "messageMenuSeen"
            visible: picker.page === "actions" && !!picker.target && !!picker.target.outgoing
            text: qsTr("See who has seen it")
            Layout.fillWidth: true
            onClicked: picker.page = "seen"
        }
        ScrollView {
            visible: picker.page === "seen"
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(140, Math.max(24, people.implicitHeight))
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
            Label {
                id: people
                objectName: "messageMenuReaders"
                width: parent ? parent.width : 0
                text: picker.readers.length ? picker.readers.join("\n") : qsTr("No read receipts yet.")
                textFormat: Text.PlainText
                color: picker.app.hint
                wrapMode: Text.Wrap
            }
        }
        Label {
            visible: picker.page === "reactions" && text.length > 0
            text: picker.error || picker.unavailable
            color: picker.app.hint
            wrapMode: Text.Wrap
            Layout.fillWidth: true
        }
        GridLayout {
            visible: picker.page === "reactions"
            columns: 3
            Layout.fillWidth: true
            Repeater {
                model: picker.choices
                Choice {
                    required property string modelData
                    required property int index
                    objectName: "reactionChoice_" + index
                    Layout.fillWidth: true
                    enabled: !picker.unavailable.length
                    text: modelData
                    font.pixelSize: 19
                    Accessible.name: (modelData === picker.currentReaction ? qsTr("Remove ") : qsTr("React ")) + modelData
                    base: modelData === picker.currentReaction ? picker.app.tone : picker.app.raised
                    onClicked: picker.choose(modelData)
                }
            }
        }
        RowLayout {
            Layout.fillWidth: true
            Choice {
                visible: picker.page !== "actions"
                text: qsTr("Back")
                onClicked: {
                    picker.error = ""
                    picker.page = "actions"
                }
            }
            Item { Layout.fillWidth: true }
            Choice {
                objectName: "closeReactionPicker"
                text: qsTr("Close")
                onClicked: picker.close()
            }
        }
    }
}
