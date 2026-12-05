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
    property string targetContext: ""
    property string targetId: ""
    property string error: ""
    readonly property var choices: ["👍", "❤️", "😂", "😮", "😢", "🎉"]
    readonly property var target: targetId && targetContext === contextKey
        ? (messages || []).find(row => row.messageId === targetId) || null : null
    readonly property string currentReaction: {
        if (!target) return ""
        const mine = (target.reactions || []).find(row => row.reactedByMe)
        return mine ? mine.emoji : target.myReaction || ""
    }
    readonly property string unavailable: {
        if (!target) return "This message is no longer available."
        if (target.outgoing && !["sent", "accepted", "read"].includes(target.delivery))
            return "Wait for this message to be sent before reacting."
        return blockedReason
    }
    anchors.centerIn: Overlay.overlay
    modal: true
    focus: true
    // A second touch outside the panel or a delegate reset isn't a dismiss.
    closePolicy: Popup.CloseOnEscape
    padding: 14
    width: Math.min(300, parent ? Math.max(100, parent.width - 22) : 300)
    onContextKeyChanged: if (visible && contextKey !== targetContext) close()
    onClosed: {
        targetId = ""
        targetContext = ""
        error = ""
    }

    function openFor(messageId) {
        if (!messageId || !contextKey) return
        targetContext = contextKey
        targetId = messageId
        error = ""
        open()
    }
    function choose(emoji) {
        if (unavailable.length) return
        if (!submitReaction(targetId, emoji === currentReaction ? "" : emoji)) {
            error = "Could not save your reaction. Try again."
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
        spacing: 9
        Label {
            text: "React to message"
            color: picker.app.ink
            font.weight: Font.DemiBold
            Layout.fillWidth: true
        }
        Label {
            visible: text.length > 0
            text: picker.error || picker.unavailable
            color: picker.app.hint
            wrapMode: Text.Wrap
            Layout.fillWidth: true
        }
        GridLayout {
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
                    Accessible.name: (modelData === picker.currentReaction ? "Remove " : "React ") + modelData
                    base: modelData === picker.currentReaction ? picker.app.tone : picker.app.raised
                    onClicked: picker.choose(modelData)
                }
            }
        }
        Choice {
            objectName: "closeReactionPicker"
            text: "Done"
            Layout.alignment: Qt.AlignRight
            onClicked: picker.close()
        }
    }
}
