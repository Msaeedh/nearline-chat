pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id: view
    required property var app
    required property var message
    required property bool reactionEntry
    property bool details: false
    property string peerName: ""
    signal reactionRequested()
    readonly property var seen: {
        if (!message.outgoing) return []
        const readers = message.seenBy || []
        if (readers.length)
            return readers.map(reader => typeof reader === "string" ? reader : reader.name).filter(Boolean)
        return message.delivery === "read" && peerName.length ? [peerName] : []
    }
    readonly property var reactionRows: {
        const items = message.reactions || []
        if (items.length) return items
        let grouped = []
        const mine = message.myReaction || ""
        const peer = message.peerReaction || ""
        if (mine) grouped.push({emoji: mine, count: peer === mine ? 2 : 1, reactedByMe: true,
                               names: peer === mine ? ["You", peerName] : ["You"]})
        if (peer && peer !== mine) grouped.push({emoji: peer, count: 1, reactedByMe: false, names: [peerName]})
        return grouped
    }
    spacing: 3
    visible: reactionEntry || seen.length > 0 || reactionRows.length > 0

    component Chip: NLButton {
        base: view.app.raised
        ink: view.app.ink
        stroke: view.app.divider
        focusColor: view.app.accent
        implicitHeight: 36
    }
    Item {
        Layout.fillWidth: true
        implicitHeight: chips.implicitHeight
        Flow {
            id: chips
            width: parent.width
            spacing: 4
            Chip {
                visible: view.reactionEntry
                objectName: "reactToMessage_" + (view.message.messageId || "")
                text: "React"
                implicitHeight: 44
                Accessible.name: "React to message"
                onClicked: view.reactionRequested()
            }
            Repeater {
                model: view.reactionRows
                Chip {
                    required property var modelData
                    text: modelData.emoji + " " + modelData.count
                    Accessible.name: modelData.emoji + ", " + modelData.count + " reactions"
                    ToolTip.visible: hovered && !!ToolTip.text
                    ToolTip.text: (modelData.names || []).filter(Boolean).join(", ")
                    base: modelData.reactedByMe ? view.app.tone : view.app.raised
                    enabled: view.reactionEntry
                    onClicked: view.reactionRequested()
                }
            }
            Chip {
                visible: view.seen.length > 0
                text: "Seen by " + view.seen.length
                Accessible.name: text + "; show who read this message"
                onClicked: view.details = !view.details
            }
        }
    }
    Label {
        Layout.fillWidth: true
        visible: view.details && view.seen.length > 0
        text: view.seen.join(", ")
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
        color: view.app.hint
        font.pixelSize: 12
    }

}
