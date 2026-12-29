pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import "../qml"

ApplicationWindow {
    id: win
    visible: true
    width: 420
    height: 640
    property color raised: "#202d27"
    property color sidebar: "#18221e"
    property color tone: "#21362d"
    property color ink: "#f0f3e9"
    property color hint: "#adbbb1"
    property color divider: "#36453d"
    property color accent: "#a8e7c1"
    property color accentInk: "#10241a"
    property color canvas: "#10241a"
    property bool rtl: false
    property int keyboardLift: 0
    property string conversation: "direct:one"
    property string reason: ""
    property bool acceptsReaction: true
    property string submittedId: ""
    property string submittedEmoji: ""
    property int attempts: 0
    property int delegateGeneration: 0
    property string copiedText: ""
    property string forwardedSender: ""
    property string forwardedSource: ""
    property int forwardingRequests: 0
    property int forwardingSubmissions: 0
    property string forwardedTarget: ""
    property string forwardedKind: ""
    property string savedName: ""
    property string openedWithName: ""
    property string quickSavedName: ""
    property alias timeline: messages
    function formattedDuration(seconds) {
        return Math.floor(seconds / 60) + ":" + String(seconds % 60).padStart(2, "0")
    }
    property var deletedLocally: []
    property var submittedDeletes: []
    property bool relayDeletes: false
    function finishDelete(id, ok) {
        selection.complete(id, ok)
    }
    property int quickLikes: 0
    property int removedReactions: 0
    property string pinnedChoice: ""
    property string removedPin: ""
    QtObject { id: history; property var expandedMessages: ({}) }
    property var rows: [{messageId: "a", outgoing: false, text: "Hello"}]

    ListView {
        id: messages
        objectName: "mockTimeline"
        anchors.fill: parent
        anchors.margins: 12
        anchors.topMargin: selection.visible ? selection.height + 16 : 12
        clip: true
        model: win.rows
        delegate: Rectangle {
            id: message
            required property var modelData
            width: ListView.view.width
            height: modelData.kind === "voice" ? 140 : 80
            color: win.raised
            ExpandableMessageText {
                anchors.centerIn: parent
                width: parent.width - 30
                visible: message.modelData.kind !== "voice"
                app: win
                historyController: history
                messageId: message.modelData.messageId
                bodyText: message.modelData.text || "File attachment"
                likeMessage: !selection.active && !win.reason && message.modelData.kind === "text"
                    ? () => { ++win.quickLikes } : null
            }
            MessageInteractions {
                width: parent.width
                anchors.bottom: parent.bottom
                app: win
                message: message.modelData
                removeOwnReaction: !selection.active && !win.reason
                    ? () => { ++win.removedReactions } : null
            }
            Loader {
                active: message.modelData.kind === "voice"
                anchors.centerIn: parent
                width: parent.width - 80
                sourceComponent: VoiceNoteControls {
                    app: win
                    note: message.modelData
                    playbackId: "note:" + message.modelData.messageId
                    onMenuRequested: trigger.openCentered()
                }
            }
            MessageMenuTrigger {
                id: trigger
                objectName: "messageMenuTarget_" + message.modelData.messageId
                anchors.fill: parent
                focusColor: win.accent
                messageId: message.modelData.messageId
                selection: selection
                onMenuRequested: (id, position) => picker.openFor(id, position)
            }
            Component.onCompleted: ++win.delegateGeneration
        }
    }

    MessageSelectionBar {
        id: selection
        anchors.left: parent.left
        anchors.right: parent.right
        height: implicitHeight
        app: win
        conversation: win.conversation
        rows: win.rows
        asynchronous: win.relayDeletes
        deleteHere: id => {
            win.deletedLocally = win.deletedLocally.concat([id])
            win.rows = win.rows.filter(row => row.messageId !== id)
            return true
        }
        deleteEveryone: id => {
            win.submittedDeletes = win.submittedDeletes.concat([id])
            return true
        }
    }

    ConversationBrowser {
        app: win
        objectName: "selectionTestSearch"
        rows: win.rows
    }

    ConversationBrowser {
        objectName: "testPins"
        app: win
        mode: "pins"
        rows: win.rows.filter(row => row.pinnedLocal)
        unpinLocal: row => {
            win.removedPin = row.messageId
            win.rows = win.rows.map(item => item.messageId === row.messageId
                ? Object.assign({}, item, {pinnedLocal: false}) : item)
            return true
        }
        onChosen: row => win.pinnedChoice = row.messageId
    }

    IncomingShare {
        id: chooser
        app: win
        destinations: [{id: "synthetic-peer", name: "Synthetic peer"}]
        onForwardChosen: (target, payload, sender) => {
            ++win.forwardingSubmissions
            win.forwardedTarget = target.id
            win.forwardedKind = payload.kind
            win.forwardedSender = sender
            staged()
        }
    }

    ReactionPicker {
        id: picker
        app: win
        contextKey: win.conversation
        messages: win.rows
        messageSelection: selection
        blockedReason: win.reason
        copyText: text => win.copiedText = text
        forwardSenderName: () => "Alice  Example"
        forwardMessage: (row, sender) => {
            ++win.forwardingRequests
            win.forwardedSource = row.messageId
            win.forwardedSender = sender
            chooser.presentForward(row.kind === "voice" ? {kind: "voice", name: row.name}
                : {kind: "text", text: row.text}, sender)
        }
        saveAttachment: payload => win.savedName = payload.name
        openWithAttachment: row => win.openedWithName = row.name
        quickSaveAttachment: row => win.quickSavedName = row.name
        quickSaveLabel: row => row.kind === "voice" ? "Save to Music" : "Save to Downloads"
        submitReaction: (id, emoji) => {
            ++win.attempts
            win.submittedId = id
            win.submittedEmoji = emoji
            return win.acceptsReaction
        }
    }
}
