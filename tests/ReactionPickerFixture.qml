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
    property var rows: [{messageId: "a", outgoing: false, text: "Hello"}]

    ListView {
        anchors.fill: parent
        anchors.margins: 12
        model: win.rows
        delegate: MessageInteractions {
            required property var modelData
            width: ListView.view.width
            app: win
            message: modelData
            reactionEntry: !!modelData.messageId
            onReactionRequested: picker.openFor(modelData.messageId)
            Component.onCompleted: ++win.delegateGeneration
        }
    }

    ReactionPicker {
        id: picker
        app: win
        contextKey: win.conversation
        messages: win.rows
        blockedReason: win.reason
        submitReaction: (id, emoji) => {
            ++win.attempts
            win.submittedId = id
            win.submittedEmoji = emoji
            return win.acceptsReaction
        }
    }
}
