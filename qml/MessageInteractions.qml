pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id: view
    required property var app
    required property var message
    required property bool canReact
    property bool details: false
    property string peerName: ""
    signal react(string emoji)
    readonly property var choices: ["👍", "❤️", "😂", "😮", "😢", "🎉"]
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
    readonly property string currentReaction: {
        const mine = reactionRows.find(item => item.reactedByMe)
        return mine ? mine.emoji : ""
    }
    spacing: 3
    visible: canReact || seen.length > 0 || reactionRows.length > 0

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
                visible: view.canReact
                text: "☺ +"
                Accessible.name: "React to message"
                onClicked: picker.open()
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
                    enabled: view.canReact
                    onClicked: view.react(modelData.reactedByMe ? "" : modelData.emoji)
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

    Popup {
        id: picker
        parent: Overlay.overlay
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        padding: 12
        width: Math.min(290, parent ? parent.width - 22 : 290)
        background: Rectangle { radius: 14; color: view.app.sidebar; border.color: view.app.divider }
        contentItem: ColumnLayout {
            spacing: 8
            Label { text: "React to message"; color: view.app.ink; font.weight: Font.DemiBold }
            GridLayout {
                columns: 3
                Layout.fillWidth: true
                Repeater {
                    model: view.choices
                    Chip {
                        required property string modelData
                        Layout.fillWidth: true
                        text: modelData
                        Accessible.name: "React " + modelData
                        base: modelData === view.currentReaction ? view.app.tone : view.app.raised
                        onClicked: {
                            view.react(modelData === view.currentReaction ? "" : modelData)
                            picker.close()
                        }
                    }
                }
            }
            Chip { text: "Done"; Layout.alignment: Qt.AlignRight; onClicked: picker.close() }
        }
    }
}
