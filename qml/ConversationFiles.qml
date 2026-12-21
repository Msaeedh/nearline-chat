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
    onNoticeChanged: if (notice.length) noticeExpiry.restart(); else noticeExpiry.stop()
    Timer { id: noticeExpiry; interval: 6000; onTriggered: notice = "" }
    property bool linkedAccount: false
    readonly property var rows: {
        if (!owner || key !== activeKey) return []
        const items = (roomWide ? owner.roomMessages : owner.messages) || []
        if (linkedAccount) return items.filter(row => row.kind === "file" && row.direction === "incoming"
                && row.from_account === peerId && row.attachmentAvailable)
            .map(row => ({
                messageId: row.id,
                name: row.name || row.filename,
                size: Number(row.size),
                receivedAt: Number(row.created_at) * 1000,
                time: row.created_at ? Qt.formatDateTime(new Date(row.created_at * 1000), Qt.locale().dateTimeFormat(Locale.ShortFormat)) : ""
            })).reverse()
        return items.filter(row => row.kind === "file" && !row.outgoing && !row.fileRemoved
            && row.delivery !== "canceled" && (!row.streamed || row.delivery === "received"
                || row.delivery === "failed" || row.delivery === "sending"))
            .slice().reverse()
    }
    readonly property var downloaded: rows.filter(row => row.delivery !== "failed" && row.delivery !== "sending")
    readonly property var shownRows: statusPicker.currentIndex === 1 ? downloaded
        : statusPicker.currentIndex === 2 ? rows.filter(row => row.delivery === "failed") : rows
    function bytes(row) { return Number(row.size || row._fileSize || 0) }
    function selectCleanup(index) {
        const cap = Date.now() - 30 * 24 * 60 * 60 * 1000
        if (index < 0) return
        const matched = downloaded.filter(row => index === 0
            ? Number(row.receivedAt) > 0 && Number(row.receivedAt) < cap : bytes(row) >= 10 * 1024 * 1024)
        if (!matched.length) {
            notice = qsTr("No downloaded files match that filter in this conversation.")
            return
        }
        // Preview the exact rows first; nothing is deleted until confirmed.
        statusPicker.currentIndex = 1
        selecting = true
        selection = matched.map(row => row.messageId)
        notice = qsTr("%1 file(s) selected for review.").arg(matched.length)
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
        statusPicker.currentIndex = 0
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
            visible: sheet.downloaded.length > 0
            FileAction {
                text: sheet.selecting ? qsTr("Cancel selection") : qsTr("Select")
                onClicked: { sheet.selecting = !sheet.selecting; sheet.selection = [] }
            }
            FileAction {
                text: qsTr("Select all")
                visible: sheet.selecting
                onClicked: sheet.selection = sheet.downloaded.map(row => row.messageId)
            }
            FileAction {
                text: qsTr("Delete selected")
                visible: sheet.selecting && sheet.selection.length > 0
                onClicked: sheet.confirm(sheet.downloaded.filter(row => sheet.selection.includes(row.messageId)))
            }
            FileAction {
                text: qsTr("Clean all received files…")
                onClicked: sheet.confirm(sheet.downloaded.slice())
            }
        }
        RowLayout {
            Layout.fillWidth: true
            visible: sheet.rows.length > 0
            NLComboBox {
                theme: sheet.appWindow
                id: statusPicker
                Layout.fillWidth: true
                model: [qsTr("All downloads"), qsTr("Downloaded"), qsTr("Failed to download")]
                Accessible.name: qsTr("Download status filter")
            }
            NLComboBox {
                theme: sheet.appWindow
                Layout.fillWidth: true
                visible: sheet.downloaded.length > 0
                model: [qsTr("Older than 30 days"), qsTr("At least 10 MiB")]
                displayText: qsTr("Select by age or size")
                Accessible.name: qsTr("Select downloads by age or size")
                onActivated: index => sheet.selectCleanup(index)
            }
        }
        Caption {
            Layout.fillWidth: true
            visible: sheet.notice.length > 0
            text: sheet.notice
        }
        Caption {
            Layout.fillWidth: true
            visible: !sheet.shownRows.length
            color: sheet.appWindow.hint
            text: !sheet.rows.length ? qsTr("No received files in this conversation.")
                : qsTr("No downloads match this filter.")
        }
        ListView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 6
            model: sheet.shownRows
            ScrollBar.vertical: ScrollBar { LayoutMirroring.enabled: false; anchors.right: parent.right }
            delegate: Rectangle {
                id: card
                required property var modelData
                readonly property bool failed: modelData.delivery === "failed"
                readonly property bool running: modelData.delivery === "sending"
                readonly property bool available: !failed && !running && (sheet.linkedAccount
                    || !!(modelData.archivePath || modelData.localCopy || modelData.data))
                readonly property bool canRetry: failed && modelData.streamed && !modelData.sharedFile
                    && !sheet.linkedAccount && !sheet.roomWide && sheet.owner === lanMesh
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
                            visible: sheet.selecting && card.available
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
                    Caption {
                        Layout.fillWidth: true
                        color: card.failed ? sheet.appWindow.discardInk : sheet.appWindow.hint
                        text: (card.failed ? qsTr("Failed to download")
                                  : card.running ? qsTr("Downloading…") : qsTr("Downloaded"))
                              + (card.failed && card.modelData.transferResult ? " · " + card.modelData.transferResult : "")
                    }
                    Flow {
                        Layout.fillWidth: true
                        Layout.preferredHeight: childrenRect.height
                        spacing: 5
                        FileAction {
                            text: qsTr("Retry ⟲")
                            visible: card.canRetry
                            onClicked: {
                                const started = sheet.transferStore.retryIncoming(sheet.peerId, card.modelData.messageId)
                                sheet.notice = started ? "" : sheet.transferStore.message || qsTr("This download cannot be retried.")
                            }
                        }
                        FileAction {
                            visible: card.available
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
                            visible: card.available && sheet.appWindow.nativeFileChooser
                            text: qsTr("Open with…")
                            onClicked: {
                                const payload = sheet.payloadFor(card.modelData)
                                if (payload && payload.kind) {
                                    attachments.openWith(payload)
                                    sheet.notice = attachments.statusText
                                } else sheet.notice = qsTr("This file is unavailable.")
                            }
                        }
                        FileAction {
                            readonly property string quickLabel: attachments.quickSaveLabel(card.modelData)
                            visible: card.available && quickLabel.length > 0
                            text: quickLabel
                            onClicked: {
                                const payload = sheet.payloadFor(card.modelData)
                                if (payload && payload.kind) attachments.quickSave(payload)
                                else sheet.notice = qsTr("This file is unavailable.")
                            }
                        }
                        FileAction {
                            visible: card.available
                            text: qsTr("Save as…")
                            enabled: card.available
                            onClicked: {
                                const payload = sheet.payloadFor(card.modelData)
                                if (payload && payload.kind) sheet.appWindow.saveAttachment(payload)
                                else sheet.notice = qsTr("This file is unavailable.")
                            }
                        }
                        FileAction {
                            visible: card.available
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
        // Popup sizing follows the wrapped text at the explicit dialog width.
        // Do not feed the dialog's implicit content size back into the text.
        contentWidth: Math.max(1, width - leftPadding - rightPadding)
        contentHeight: deleteCopy.contentHeight
        contentItem: Caption {
            id: deleteCopy
            width: deletion.contentWidth
            readonly property string total: attachments.displaySize({size: sheet.pending.reduce((sum, item) => sum + sheet.bytes(item), 0)})
            text: qsTr("Remove %1 received file(s) from this conversation on this device? Messages and separately saved copies will be kept.")
                .arg(sheet.pending.length) + (total.length ? "\n" + qsTr("File size: %1").arg(total) : "")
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
