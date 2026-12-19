pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic as Basic
import QtQuick.Layouts

Popup {
    id: browser
    required property var app
    property string mode: "search"
    property var rows: []
    signal chosen(var message)
    signal mentionsSeen(string roomId, var messageIds)
    function markVisibleMentions() {
        if (mode !== "mentions" || !opened || !app.active || !resultList.visible) return
        const seen = new Map()
        for (let i = 0; i < resultList.count; ++i) {
            const row = resultList.itemAtIndex(i)
            if (!row || row.y < resultList.contentY || row.y + row.height > resultList.contentY + resultList.height) continue
            const entry = row.modelData
            if (!entry || !entry.unread || !entry.roomId || !entry.messageId) continue
            if (!seen.has(entry.roomId)) seen.set(entry.roomId, [])
            seen.get(entry.roomId).push(entry.messageId)
        }
        for (const [room, ids] of seen) mentionsSeen(room, ids)
    }
    Timer {
        interval: 600
        repeat: true
        running: browser.opened && browser.mode === "mentions"
        onTriggered: browser.markVisibleMentions()
    }
    parent: Overlay.overlay
    anchors.centerIn: Overlay.overlay
    width: mode === "mentions" && parent ? parent.width : Math.min(parent ? parent.width - 22 : 350, 540)
    height: mode === "mentions" && parent ? parent.height : Math.min(parent ? parent.height - 34 : 400, 490)
    modal: true
    focus: true
    padding: 14
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    background: Rectangle { radius: 14; color: browser.app.sidebar; border.color: browser.app.divider }
    onOpened: {
        query.clear()
        dateQuery.clear()
        files.currentIndex = 0
        if (mode === "search") query.forceActiveFocus()
    }

    function displayed(message) {
        const kind = message.kind || ""
        if (kind === "voice" || kind === "room-voice") return qsTr("Voice message")
        if (kind === "file" || kind === "room-file") return message.name || message.filename || message.text || qsTr("Attachment")
        return message.text || ""
    }
    function dateOf(message) {
        const timestamp = Number(message.receivedAt || 0) || Number(message.created_at || 0) * 1000
        return timestamp > 0 ? Qt.formatDate(new Date(timestamp), "yyyy-MM-dd") : ""
    }
    function mediaOf(message) {
        const kind = message.kind || ""
        if (kind === "voice" || kind === "room-voice") return 3
        if (kind !== "file" && kind !== "room-file") return 0
        return /\.(avif|gif|heic|jpeg|jpg|png|webp)$/i.test(message.name || message.filename || message.text || "") ? 1 : 2
    }
    readonly property var matches: {
        const source = rows || []
        if (mode !== "search") return source
        const needle = query.text.trim().toLocaleLowerCase()
        const onDate = dateQuery.text.trim()
        const type = files.currentIndex
        return source.filter(row => (!needle || browser.displayed(row).toLocaleLowerCase().includes(needle))
            && (!onDate || browser.dateOf(row) === onDate)
            && (type <= 0 || browser.mediaOf(row) === type)).reverse()
    }
    contentItem: ColumnLayout {
        spacing: 7
        RowLayout {
            Layout.fillWidth: true
            Label {
                Layout.fillWidth: true
                color: browser.app.ink
                font.pixelSize: 18
                font.bold: true
                text: browser.mode === "mentions" ? qsTr("Room mentions") : browser.mode === "pins" ? qsTr("Pinned messages") : qsTr("Search in chat")
            }
            NLButton {
                text: browser.mode === "mentions" ? qsTr("Back") : qsTr("Close")
                base: browser.app.raised; ink: browser.app.ink; stroke: browser.app.divider; focusColor: browser.app.accent
                onClicked: browser.close()
            }
        }
        TextField {
            id: query
            objectName: "conversationSearchString"
            visible: browser.mode === "search"
            Layout.fillWidth: true
            maximumLength: 180
            placeholderText: qsTr("Search messages and attachment names")
            color: browser.app.ink
            placeholderTextColor: browser.app.hint
            background: Rectangle { color: browser.app.raised; border.color: query.activeFocus ? browser.app.accent : browser.app.divider; radius: 8 }
        }
        RowLayout {
            visible: browser.mode === "search"
            Layout.fillWidth: true
            TextField {
                id: dateQuery
                Layout.fillWidth: true
                placeholderText: qsTr("Date: YYYY-MM-DD")
                Accessible.name: placeholderText
                maximumLength: 10
                color: browser.app.ink
                placeholderTextColor: browser.app.hint
                background: Rectangle { color: browser.app.raised; border.color: dateQuery.activeFocus ? browser.app.accent : browser.app.divider; radius: 8 }
            }
            // Use the customizable Basic control even if the packaged app
            // selects a native style that paints its own palette.
            Basic.ComboBox {
                id: files
                Layout.fillWidth: true
                Accessible.name: qsTr("Attachment type")
                model: [qsTr("All types"), qsTr("Photos"), qsTr("Files"), qsTr("Voice notes")]
                objectName: "conversationSearchTypes"
                hoverEnabled: true
                palette.base: browser.app.raised
                palette.button: browser.app.raised
                palette.window: browser.app.sidebar
                palette.text: browser.app.ink
                palette.buttonText: browser.app.ink
                palette.windowText: browser.app.ink
                palette.highlight: browser.app.accent
                leftPadding: mirrored ? 28 : 10
                rightPadding: mirrored ? 10 : 28
                topPadding: 8
                bottomPadding: 8
                contentItem: Text {
                    text: files.displayText
                    font: files.font
                    color: browser.app.ink
                    textFormat: Text.PlainText
                    verticalAlignment: Text.AlignVCenter
                    elide: Text.ElideRight
                }
                indicator: Text {
                    x: files.mirrored ? 10 : files.width - width - 10
                    y: (files.height - height) / 2
                    text: files.popup.visible ? "▴" : "▾"
                    color: browser.app.ink
                }
                background: Rectangle {
                    implicitHeight: 40
                    radius: 8
                    color: files.down ? browser.app.tone : browser.app.raised
                    border.width: files.visualFocus ? 2 : 1
                    border.color: files.visualFocus || files.popup.visible ? browser.app.accent : browser.app.divider
                }
                popup: Basic.Popup {
                    y: files.height + 2
                    width: files.width
                    padding: 3
                    implicitHeight: popupRows.contentHeight + 2 * padding
                    background: Rectangle { radius: 8; color: browser.app.sidebar; border.color: browser.app.divider }
                    contentItem: ListView {
                        id: popupRows
                        clip: true
                        model: files.popup.visible ? files.delegateModel : null
                        currentIndex: files.highlightedIndex
                        boundsBehavior: Flickable.StopAtBounds
                    }
                }
                delegate: Basic.ItemDelegate {
                    id: typeOption
                    required property int index
                    required property string modelData
                    objectName: "conversationSearchType_" + index
                    width: files.width - 6
                    implicitHeight: 42
                    leftPadding: 8
                    rightPadding: 8
                    text: modelData
                    font: files.font
                    highlighted: files.highlightedIndex === index
                    hoverEnabled: true
                    background: Rectangle {
                        radius: 5
                        color: typeOption.highlighted || typeOption.hovered ? browser.app.tone : browser.app.sidebar
                        border.color: typeOption.index === files.currentIndex ? browser.app.accent : "transparent"
                    }
                    contentItem: Text {
                        text: typeOption.text
                        color: browser.app.ink
                        font: typeOption.font
                        verticalAlignment: Text.AlignVCenter
                        textFormat: Text.PlainText
                        elide: Text.ElideRight
                    }
                }
            }
        }
        Label {
            visible: browser.matches.length === 0
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: browser.app.hint
            text: browser.mode === "mentions" ? qsTr("No recent @mentions in your joined Rooms.")
                : browser.mode === "pins" ? qsTr("No pinned messages in this chat.") : qsTr("No matching messages in the available history.")
        }
        ListView {
            id: resultList
            Layout.fillHeight: true
            Layout.fillWidth: true
            clip: true
            spacing: 3
            model: browser.matches
            ScrollBar.vertical: ScrollBar { LayoutMirroring.enabled: false; anchors.right: parent.right }
            delegate: NLButton {
                id: result
                required property var modelData
                width: ListView.view.width
                implicitHeight: 55
                base: browser.app.raised; ink: browser.app.ink; stroke: browser.app.divider; focusColor: browser.app.accent
                Accessible.name: browser.displayed(modelData)
                contentItem: ColumnLayout {
                    spacing: 1
                    Label {
                        Layout.fillWidth: true
                        text: [result.modelData.roomName, result.modelData.sender || result.modelData.senderName, browser.dateOf(result.modelData), result.modelData.time].filter(Boolean).join(" · ")
                        color: browser.app.hint
                        textFormat: Text.PlainText
                        elide: Text.ElideRight
                    }
                    Label {
                        Layout.fillWidth: true
                        text: browser.displayed(result.modelData).replace(/\s+/g, " ")
                        color: browser.app.ink
                        textFormat: Text.PlainText
                        elide: Text.ElideRight
                    }
                }
                onClicked: {
                    const chosen = modelData
                    browser.close()
                    browser.chosen(chosen)
                }
            }
        }
    }
}
