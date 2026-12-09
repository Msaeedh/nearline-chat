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
    property string conversation: "direct:one"
    property string reason: ""
    property bool acceptsReaction: true
    property string submittedId: ""
    property string submittedEmoji: ""
    property int attempts: 0
    property int delegateGeneration: 0
    property string copiedText: ""
    property string savedName: ""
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
            Label {
                anchors.centerIn: parent
                visible: message.modelData.kind !== "voice"
                text: message.modelData.text || "File attachment"
                color: win.ink
            }
            MessageInteractions {
                width: parent.width
                anchors.bottom: parent.bottom
                app: win
                message: message.modelData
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

    ReactionPicker {
        id: picker
        app: win
        contextKey: win.conversation
        messages: win.rows
        messageSelection: selection
        blockedReason: win.reason
        copyText: text => win.copiedText = text
        saveAttachment: payload => win.savedName = payload.name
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
