pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Popup {
    id: sheet
    objectName: "conversationFilesSheet"
    required property var appWindow
    required property var transferStore
    required property string activeKey
    property var owner: null
    property string peerId: ""
    property string key: ""
    property bool roomWide: false
    property bool selecting: false
    property var selection: []
    property var pending: []
    property string notice: ""
    property bool linkedAccount: false
    readonly property var rows: {
        if (!owner || key !== activeKey) return []
        const items = (roomWide ? owner.roomMessages : owner.messages) || []
        if (linkedAccount) return items.filter(row => row.kind === "file" && row.direction === "incoming"
                && row.from_account === peerId && row.attachmentAvailable)
            .map(row => ({
                messageId: row.id,
                name: row.name || row.filename,
                size: row.size,
                time: row.created_at ? Qt.formatDateTime(new Date(row.created_at * 1000), Qt.locale().dateTimeFormat(Locale.ShortFormat)) : ""
            })).reverse()
        return items.filter(row => row.kind === "file" && !row.outgoing && !row.fileRemoved
            && row.delivery !== "sending" && row.delivery !== "failed" && row.delivery !== "canceled")
            .slice().reverse()
    }
    function payloadFor(row) {
        if (!linkedAccount) return row
        return owner ? owner.receivedPayload(row.messageId) : null
    }
    function showLinkedAccount(source, peer, context) {
        show(source, peer, context, false, true)
    }
    function show(source, peer, context, room, accountMode) {
        linkedAccount = accountMode === true
        roomWide = room
        key = context
        peerId = peer
        owner = source
        selection = []
        notice = ""
        selecting = false
        open()
    }
    function confirm(rows) {
        pending = rows
        if (pending.length) deletion.open()
    }
    onActiveKeyChanged: if (opened && key !== activeKey) close()
    onClosed: {
        deletion.close()
        pending = []
        selection = []
        owner = null
    }
    anchors.centerIn: Overlay.overlay
    width: Math.min(appWindow.width - 22, 580)
    height: Math.min(appWindow.height - 44, 610)
    modal: true
    focus: true
    padding: 14
    palette.window: appWindow.sidebar
    palette.windowText: appWindow.ink
    palette.text: appWindow.ink
    palette.base: appWindow.canvas
    palette.button: appWindow.raised
    palette.buttonText: appWindow.ink
    palette.highlight: appWindow.accent
    palette.highlightedText: appWindow.accentInk
    font.family: appWindow.font.family
    background: Rectangle { radius: 15; color: sheet.appWindow.sidebar; border.color: sheet.appWindow.divider }
    component Caption: Label {
        color: sheet.appWindow.ink
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
    }
    component FileAction: NLButton {
        base: sheet.appWindow.raised
        ink: sheet.appWindow.ink
        stroke: sheet.appWindow.divider
        focusColor: sheet.appWindow.accent
    }
    contentItem: ColumnLayout {
        LayoutMirroring.enabled: !!sheet.appWindow.rtl
        LayoutMirroring.childrenInherit: true
        spacing: 8
        RowLayout {
            Caption {
                Layout.fillWidth: true
                font.pixelSize: 20
                font.bold: true
                text: qsTr("Received files")
            }
            FileAction { text: qsTr("Done"); onClicked: sheet.close() }
        }
        Flow {
            Layout.fillWidth: true
            Layout.preferredHeight: childrenRect.height
            spacing: 5
            visible: sheet.rows.length > 0
            FileAction {
                text: sheet.selecting ? qsTr("Cancel selection") : qsTr("Select")
                onClicked: { sheet.selecting = !sheet.selecting; sheet.selection = [] }
            }
            FileAction {
                text: qsTr("Select all")
                visible: sheet.selecting
                onClicked: sheet.selection = sheet.rows.map(row => row.messageId)
            }
            FileAction {
                text: qsTr("Delete selected")
                visible: sheet.selecting && sheet.selection.length > 0
                onClicked: sheet.confirm(sheet.rows.filter(row => sheet.selection.includes(row.messageId)))
            }
            FileAction {
                text: qsTr("Clean all received files…")
                onClicked: sheet.confirm(sheet.rows.slice())
            }
        }
        Caption {
            Layout.fillWidth: true
            visible: sheet.notice.length > 0
            text: sheet.notice
        }
        Caption {
            Layout.fillWidth: true
            visible: !sheet.rows.length
            color: sheet.appWindow.hint
            text: qsTr("No received files in this conversation.")
        }
        ListView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 6
            model: sheet.rows
            ScrollBar.vertical: ScrollBar {}
            delegate: Rectangle {
                id: card
                required property var modelData
                readonly property bool available: sheet.linkedAccount
                    || !!(modelData.archivePath || modelData.localCopy || modelData.data)
                width: ListView.view.width
                height: item.implicitHeight + 20
                color: sheet.appWindow.canvas
                border.color: sheet.appWindow.divider
                radius: 8
                ColumnLayout {
                    id: item
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: 10
                    RowLayout {
                        Layout.fillWidth: true
                        CheckBox {
                            visible: sheet.selecting
                            checked: sheet.selection.includes(card.modelData.messageId)
                            Accessible.name: qsTr("Select %1").arg(card.modelData.name || qsTr("Attachment"))
                            onToggled: sheet.selection = checked ? [...sheet.selection, card.modelData.messageId]
                                : sheet.selection.filter(id => id !== card.modelData.messageId)
                        }
                        Caption {
                            Layout.fillWidth: true
                            text: card.modelData.name || qsTr("Attachment")
                            font.bold: true
                        }
                    }
                    Caption {
                        Layout.fillWidth: true
                        color: sheet.appWindow.hint
                        text: [attachments.displaySize(card.modelData), card.modelData.senderName, card.modelData.time]
                             .filter(value => !!value).join(" · ")
                    }
                    Flow {
                        Layout.fillWidth: true
                        Layout.preferredHeight: childrenRect.height
                        spacing: 5
                        FileAction {
                            text: qsTr("Open")
                            enabled: card.available
                            onClicked: {
                                const payload = sheet.payloadFor(card.modelData)
                                if (payload && payload.kind) {
                                    attachments.openInViewer(payload)
                                    sheet.notice = attachments.statusText
                                } else sheet.notice = qsTr("This file is unavailable.")
                            }
                        }
                        FileAction {
                            text: qsTr("Save as…")
                            enabled: card.available
                            onClicked: {
                                const payload = sheet.payloadFor(card.modelData)
                                if (payload && payload.kind) sheet.appWindow.saveAttachment(payload)
                                else sheet.notice = qsTr("This file is unavailable.")
                            }
                        }
                        FileAction {
                            text: qsTr("Delete file")
                            onClicked: sheet.confirm([card.modelData])
                        }
                    }
                }
            }
        }
    }
    Dialog {
        id: deletion
        anchors.centerIn: Overlay.overlay
        width: Math.min(sheet.width, 360)
        modal: true
        title: qsTr("Remove received files?")
        standardButtons: Dialog.Ok | Dialog.Cancel
        palette: sheet.palette
        contentItem: Caption {
            text: qsTr("Remove %1 received file(s) from this conversation on this device? Messages and separately saved copies will be kept.").arg(sheet.pending.length)
        }
        onAccepted: {
            if (!sheet.owner || sheet.key !== sheet.activeKey) return
            const files = sheet.pending
            const nearby = !sheet.linkedAccount && !sheet.roomWide && sheet.owner === lanMesh
            const ids = []
            for (const file of files) {
                if (nearby && file.streamed && !sheet.transferStore.removeConversationCopy(sheet.peerId, file))
                    continue
                ids.push(file.messageId)
            }
            const ok = ids.length > 0 && sheet.owner.forgetReceivedFiles(sheet.peerId, ids)
            sheet.notice = ok && ids.length === files.length ? qsTr("Received files removed.")
                : qsTr("Some files could not be removed.")
            sheet.pending = []
            sheet.selection = []
            sheet.selecting = false
        }
        onRejected: sheet.pending = []
    }
}
