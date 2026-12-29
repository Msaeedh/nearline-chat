pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: pane
    objectName: "unifiedAccountConversationPane"
    required property var theme
    required property var hub
    required property var preferences
    property var group: null
    property bool active: false
    readonly property string conversationId: group ? String(group.conversationId || "") : ""
    readonly property var rows: group ? group.messages || [] : []
    property string draftId: ""
    property bool restoringDraft: false
    property string notice: ""
    onNoticeChanged: if (notice.length) noticeExpiry.restart()
    Timer { id: noticeExpiry; interval: 10000; repeat: false; onTriggered: pane.notice = "" }
    property var readRequested: ({})
    property var expandedMessages: ({})
    property string replySelectionKey: ""
    readonly property var rowsByKey: {
        const map = Object.create(null)
        for (const row of rows) if (row.sourceRecordKey) map[row.sourceRecordKey] = row
        return map
    }
    function quoteFor(key) {
        const row = rowsByKey[key]
        if (!row || row.messageDeleted || row.hiddenLocal || row.fileRemoved) return null
        // The text shown is a brief preview of the current original record,
        // never the text of a different sender with the same bare UUID.
        return Object.assign({},row,{text:String(row.text || "").slice(0,200)})
    }
    function replyAllowed(row) {
        return !!row && row.kind === "text" && !row.pendingOnly && !row.messageDeleted && !row.hiddenLocal
            && !!row.canReplyFromAccount
    }
    function selectReply(row) {
        if (!replyAllowed(row)) return
        replySelectionKey = String(row.sourceRecordKey)
        composer.forceActiveFocus()
    }
    readonly property var selectedReply: replySelectionKey.length ? rowsByKey[replySelectionKey] || null : null

    function toggleMessageExpansion(messageId) {
        const index = rows.findIndex(row => row.sourceRecordKey === messageId)
        const item = index >= 0 ? timeline.itemAtIndex(index) : null
        const offset = item ? item.y - timeline.contentY : 0
        const current = conversationId
        const next = Object.assign({},expandedMessages)
        if (next[messageId]) delete next[messageId]
        else next[messageId] = true
        expandedMessages = next
        // Keep the toggled bubble at the same viewport offset after polish.
        if (item) Qt.callLater(() => {
            if (current !== conversationId || index < 0 || !rows[index] || rows[index].sourceRecordKey !== messageId) return
            const target = timeline.itemAtIndex(index)
            if (target) timeline.contentY = Math.max(timeline.originY,Math.min(timeline.originY+Math.max(0,timeline.contentHeight-timeline.height),target.y-offset))
        })
    }
    property string highlightedKey: ""
    property string mutationKey: ""
    property string mutationConversation: ""
    property int mutationRevision: -1
    property bool mutationDelete: false
    property string mutationError: ""
    readonly property var mutationRow: mutationKey.length && mutationConversation === conversationId
        ? rows.find(row => row.sourceRecordKey === mutationKey) || null : null
    function mutationAllowed(row) {
        return !!row && row.kind === "text" && row.outgoing && !row.messageDeleted && !row.pendingOnly
            && !row.accountMutationPending && !row.routedMutationPending
            && (!!row.canRouteMutation || !!row.localMutationEnabled)
    }
    function beginMutation(row, remove) {
        if (!mutationAllowed(row)) return
        mutationKey = String(row.sourceRecordKey)
        mutationConversation = conversationId
        mutationRevision = Number(row.accountMutationRevision || 0)
        mutationDelete = remove
        mutationError = ""
        mutationEditor.text = remove ? "" : String(row.text || "")
        mutationPopup.open()
        if (!remove) mutationEditor.forceActiveFocus()
    }
    function submitMutation() {
        const row = mutationRow
        if (!mutationAllowed(row) || Number(row.accountMutationRevision || 0) !== mutationRevision) {
            mutationError = qsTr("This message changed or is no longer available. Open it again.")
            return
        }
        if (!mutationDelete && (mutationEditor.preeditText.length || !mutationEditor.text.trim().length)) return
        const result = hub.mutateExperimentalUnified(mutationConversation,mutationKey,
            mutationDelete ? "" : mutationEditor.text,mutationDelete,mutationRevision)
        if (!result) {
            mutationError = qsTr("Could not queue this change. Check the linked device and message size.")
            return
        }
        mutationPopup.close()
        notice = result === "unchanged" ? qsTr("No change") : qsTr("Change queued. It will update after the original device confirms it.")
    }

    readonly property var pinnedRows: rows.filter(row => row.accountPinKnown && row.accountPinned)
        .map(row => Object.assign({},row,{messageId:row.sourceRecordKey,pinnedLocal:!!row.pinEnabled,pinnedShared:false}))
    signal back()
    signal openAttachment(var row)

    function persistDraft() {
        if (composer && draftId.length && !restoringDraft)
            preferences.saveConversationDraft("accountChat:" + draftId, composer.text)
    }
    onConversationIdChanged: {
        persistDraft()
        restoringDraft = true
        draftId = conversationId
        const state = preferences.conversationState["accountChat:" + draftId] || ({})
        if (composer) composer.text = state.draft || ""
        restoringDraft = false
        notice = ""
        replySelectionKey = ""
        readRequested = ({})
        highlightedKey = ""
        if (pinnedBrowser) pinnedBrowser.close()
        if (mutationPopup) mutationPopup.close()
        Qt.callLater(() => timeline.positionViewAtEnd())
    }
    function send() {
        if (!conversationId.length || !composer.text.trim().length || composer.preeditText.length) return
        if (replySelectionKey.length && !replyAllowed(selectedReply)) {
            notice = qsTr("The original message is no longer available for a reply.")
            return
        }
        const result = replySelectionKey.length
            ? hub.sendExperimentalUnifiedReply(conversationId,replySelectionKey,composer.text)
            : hub.sendExperimentalUnified(conversationId, composer.text)
        if (!result) {
            notice = qsTr("This synced conversation has no verified send route, or the message exceeds the development limit.")
            return
        }
        composer.clear()
        replySelectionKey = ""
        persistDraft()
        notice = qsTr("Message queued. Delivery will be confirmed when the recipient acknowledges it.")
        Qt.callLater(() => timeline.positionViewAtEnd())
    }
    function reactTo(row, emoji) {
        if (!row.reactionEnabled || row.reactionPending || !conversationId.length) return
        if (!hub.reactExperimentalUnified(conversationId,String(row.sourceRecordKey || ""),emoji))
            notice = qsTr("Reaction could not be queued.")
    }
    function pinTo(row, pinned) {
        if (!row.pinEnabled || row.pinPending || !conversationId.length) return false
        const ok = hub.pinExperimentalUnified(conversationId,String(row.sourceRecordKey || ""),pinned)
        if (!ok) notice = qsTr("Pin change could not be queued.")
        return ok
    }
    function openPinned() { pinnedBrowser.open() }
    function jumpOriginal(row) {
        const key = String(row.sourceRecordKey || "")
        const index = rows.findIndex(message => message.sourceRecordKey === key)
        if (index < 0) { notice = qsTr("This pinned message is no longer available."); return }
        highlightedKey = key
        Qt.callLater(() => timeline.positionViewAtIndex(index,ListView.Center))
        highlightExpiry.restart()
    }
    Timer { id: highlightExpiry; interval: 2000; repeat: false; onTriggered: pane.highlightedKey = "" }
    ConversationBrowser {
        id: pinnedBrowser
        objectName: "unifiedPinnedBrowser"
        app: pane.theme
        mode: "pins"
        localUnpinLabel: qsTr("Unpin")
        rows: pane.pinnedRows
        unpinLocal: row => pane.pinTo(row,false)
        onChosen: row => pane.jumpOriginal(row)
        onClosed: pane.scheduleRead()
    }
    Popup {
        id: mutationPopup
        objectName: "unifiedMutationPopup"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(380,parent ? Math.max(100,parent.width - 24) : 380)
        modal: true
        focus: true
        padding: 12
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        onClosed: {
            pane.mutationKey = ""
            pane.mutationConversation = ""
            pane.mutationRevision = -1
            pane.mutationError = ""
            mutationEditor.clear()
        }
        background: Rectangle { radius: 12; color: pane.theme.sidebar; border.color: pane.theme.divider }
        contentItem: ColumnLayout {
            spacing: 8
            LayoutMirroring.enabled: !!pane.theme.rtl
            LayoutMirroring.childrenInherit: true
            Label {
                Layout.fillWidth: true
                color: pane.theme.ink; font.bold: true
                text: pane.mutationDelete ? qsTr("Delete for everyone?") : qsTr("Edit message")
            }
            Label {
                Layout.fillWidth: true
                visible: pane.mutationDelete
                text: qsTr("The original device will request deletion for everyone when it is available.")
                color: pane.theme.ink; wrapMode: Text.Wrap
            }
            ScrollView {
                visible: !pane.mutationDelete
                Layout.fillWidth: true
                Layout.preferredHeight: 145
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                TextArea {
                    id: mutationEditor
                    objectName: "unifiedMutationEditor"
                    color: pane.theme.ink
                    selectionColor: pane.theme.accent
                    selectedTextColor: pane.theme.accentInk
                    wrapMode: TextEdit.Wrap
                    Accessible.name: qsTr("Edited message")
                    background: Rectangle { radius: 8; color: pane.theme.raised; border.color: pane.theme.divider }
                }
            }
            Label {
                Layout.fillWidth: true
                color: pane.theme.hint; wrapMode: Text.Wrap
                visible: !!pane.mutationError
                text: pane.mutationError
            }
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                NLButton {
                    text: qsTr("Cancel")
                    base: pane.theme.raised; ink: pane.theme.ink; stroke: pane.theme.divider; focusColor: pane.theme.accent
                    onClicked: mutationPopup.close()
                }
                NLButton {
                    objectName: "unifiedMutationConfirm"
                    text: pane.mutationDelete ? qsTr("Confirm deletion") : qsTr("Save edit")
                    base: pane.mutationDelete ? pane.theme.raised : pane.theme.accent
                    ink: pane.mutationDelete ? pane.theme.ink : pane.theme.accentInk
                    stroke: pane.mutationDelete ? pane.theme.divider : pane.theme.accent
                    focusColor: pane.theme.accent
                    enabled: pane.mutationDelete || !!mutationEditor.text.trim().length
                    onClicked: pane.submitMutation()
                }
            }
        }
    }
    function readVisible() {
        if (!active || !conversationId.length || pinnedBrowser.opened) return
        // ListView instantiates only visible/cached delegates. Do not scan
        // every archived message each time read visibility changes.
        for (const item of timeline.contentItem.children) {
            if (!item.modelData || !item.visible || item.y + item.height <= timeline.contentY || item.y >= timeline.contentY + timeline.height) continue
            const row = item.modelData
            const key = String(row.sourceRecordKey || "")
            if (!row.outgoing && row.homeUnread && key.length && !readRequested[key]
                    && hub.readExperimentalUnified(conversationId,key)) readRequested[key] = true
        }
    }
    // Visibility-driven debounce: no idle periodic polling or background work.
    function scheduleRead() { if (active && visible && !pinnedBrowser.opened) readDebounce.restart() }
    onRowsChanged: scheduleRead()
    onActiveChanged: scheduleRead()
    onVisibleChanged: scheduleRead()
    Timer { id: readDebounce; interval: 110; repeat: false; onTriggered: pane.readVisible() }
    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 51
            color: pane.theme.sidebar
            RowLayout {
                anchors.fill: parent
                anchors.margins: 8
                NLButton { text: qsTr("Back"); base: pane.theme.raised; ink: pane.theme.ink; stroke: pane.theme.divider; focusColor: pane.theme.accent; onClicked: pane.back() }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 2
                    Label {
                        Layout.fillWidth: true
                        text: pane.group ? pane.group.name || "" : ""
                        color: pane.theme.ink
                        elide: Text.ElideRight
                        font.bold: true
                    }
                    Label {
                        Layout.fillWidth: true
                        text: qsTr("Synced conversation · development")
                        color: pane.theme.hint
                        font.pixelSize: 11
                    }
                }
                ChatIconButton {
                    id: unifiedMenu
                    objectName: "unifiedChatMenu"
                    glyph: "menu"
                    base: pane.theme.raised; ink: pane.theme.ink; stroke: pane.theme.divider; focusColor: pane.theme.accent
                    Accessible.name: qsTr("Conversation options")
                    onClicked: groupMenu.openFor(unifiedMenu,pane)
                    NLConversationMenu {
                        id: groupMenu
                        theme: pane.theme
                        NLConversationMenuItem {
                            objectName: "unifiedPinnedMenuItem"
                            theme: pane.theme
                            text: qsTr("Pinned messages")
                            onTriggered: pane.openPinned()
                        }
                    }
                }
            }
        }
        ListView {
            id: timeline
            objectName: "unifiedAccountTimeline"
            Layout.fillWidth: true
            Layout.fillHeight: true
            model: pane.rows
            clip: true
            spacing: 7
            onContentYChanged: pane.scheduleRead()
            onHeightChanged: pane.scheduleRead()
            onCountChanged: pane.scheduleRead()
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { LayoutMirroring.enabled: false }
            delegate: Item {
                id: messageRow
                required property var modelData
                required property int index
                width: timeline.width
                height: bubble.implicitHeight + 10
                Rectangle {
                    id: bubble
                    width: Math.min(messageRow.width-24, 560, Math.max(100, (messageText.visible ? messageText.implicitWidth : attachmentLabel.implicitWidth) + 32))
                    implicitHeight: messageContent.implicitHeight + 16
                    anchors.right: messageRow.modelData.outgoing ? parent.right : undefined
                    anchors.left: messageRow.modelData.outgoing ? undefined : parent.left
                    anchors.margins: 8
                    color: messageRow.modelData.outgoing ? pane.theme.tone : pane.theme.raised
                    radius: 11
                    border.color: pane.highlightedKey === messageRow.modelData.sourceRecordKey ? pane.theme.accent : pane.theme.divider
                    border.width: pane.highlightedKey === messageRow.modelData.sourceRecordKey ? 3 : 1
                    objectName: "unifiedMessageBubble_" + messageRow.index
                    TapHandler {
                        enabled: !!messageRow.modelData.reactionEnabled
                        onDoubleTapped: pane.reactTo(messageRow.modelData, "👍")
                    }
                    ColumnLayout {
                        id: messageContent
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.margins: 8
                        spacing: 4
                        ReplyQuote {
                            id: quoteBubble
                            objectName: "unifiedReplyQuote_" + messageRow.index
                            app: pane.theme
                            visible: !!messageRow.modelData.accountReplyTo || !!messageRow.modelData.replyTo
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            message: visible && !!messageRow.modelData.replyAvailable
                                ? pane.quoteFor(String(messageRow.modelData.replyTargetSourceRecordKey || "")) : null
                            onNavigate: if (quoteBubble.message) pane.jumpOriginal(quoteBubble.message)
                        }
                        ExpandableMessageText {
                            id: messageText
                            visible: messageRow.modelData.kind === "text" && !messageRow.modelData.messageDeleted
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            app: pane.theme
                            historyController: pane
                            messageId: String(messageRow.modelData.sourceRecordKey || "")
                            bodyText: messageRow.modelData.text || ""
                            suffix: messageRow.modelData.messageEdited ? " · " + qsTr("Edited") : ""
                            textSize: pane.preferences.chatFontSize || 15
                        }
                        Label {
                            id: attachmentLabel
                            visible: !messageText.visible
                            Layout.fillWidth: true
                            color: pane.theme.ink
                            textFormat: Text.PlainText
                            wrapMode: Text.Wrap
                            text: messageRow.modelData.messageDeleted ? qsTr("Message deleted") : (messageRow.modelData.name || qsTr("Attachment"))
                        }
                        NLButton {
                            base: pane.theme.raised
                            ink: pane.theme.ink
                            stroke: pane.theme.divider
                            focusColor: pane.theme.accent
                            visible: messageRow.modelData.kind !== "text" && !messageRow.modelData.messageDeleted
                                && !messageRow.modelData.fileRemoved
                            text: qsTr("Open")
                            onClicked: pane.openAttachment(messageRow.modelData)
                        }
                        RowLayout {
                            visible: !!messageRow.modelData.myReaction || !!messageRow.modelData.peerReaction || !!messageRow.modelData.reactionPending || !!messageRow.modelData.reactionFailed
                            Layout.fillWidth: true
                            spacing: 4
                            NLButton {
                                objectName: "unifiedOwnReaction_" + messageRow.index
                                visible: !!messageRow.modelData.myReaction
                                enabled: !!messageRow.modelData.reactionEnabled
                                text: messageRow.modelData.myReaction || ""
                                implicitHeight: 28
                                font.pixelSize: 12
                                leftPadding: 8; rightPadding: 8; topPadding: 2; bottomPadding: 2
                                base: pane.theme.tone; ink: pane.theme.ink; stroke: pane.theme.accent; focusColor: pane.theme.accent
                                Accessible.name: qsTr("Remove your reaction")
                                onClicked: pane.reactTo(messageRow.modelData, "")
                            }
                            Label {
                                visible: !!messageRow.modelData.peerReaction
                                text: messageRow.modelData.peerReaction || ""
                                color: pane.theme.ink
                                Accessible.name: qsTr("Other person's reaction")
                            }
                            Label {
                                visible: !!messageRow.modelData.reactionPending || !!messageRow.modelData.reactionFailed
                                Layout.fillWidth: true
                                color: pane.theme.hint
                                font.pixelSize: 11
                                wrapMode: Text.Wrap
                                text: messageRow.modelData.reactionPending
                                    ? (messageRow.modelData.pendingReactionEmoji || qsTr("Removing reaction")) + " · " + qsTr("Pending")
                                    : qsTr("Reaction not applied")
                            }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 4
                            ConversationPin {
                                visible: !!messageRow.modelData.accountPinned
                                ink: pane.theme.accent
                                Layout.preferredWidth: 14
                                Layout.preferredHeight: 14
                            }
                            Label {
                                visible: !!messageRow.modelData.pinPending || !!messageRow.modelData.pinFailed
                                text: messageRow.modelData.pinPending ? qsTr("Pin change pending") : qsTr("Pin change not applied")
                                color: pane.theme.hint
                                font.pixelSize: 11
                            }
                            Item { Layout.fillWidth: true }
                            Label {
                                visible: !!messageRow.modelData.accountMutationPending || !!messageRow.modelData.routedMutationPending
                                    || ["conflict","revoked","superseded"].includes(messageRow.modelData.routedMutationStatus)
                                text: messageRow.modelData.routedMutationStatus === "conflict" ? qsTr("Change conflicted")
                                    : ["revoked","superseded"].includes(messageRow.modelData.routedMutationStatus) ? qsTr("Change not applied")
                                    : messageRow.modelData.routedMutationStatus === "origin-queued" || messageRow.modelData.accountMutationPending
                                        ? qsTr("Change awaiting confirmation") : qsTr("Change pending")
                                color: pane.theme.hint; font.pixelSize: 11
                            }
                            Label {
                                objectName: "unifiedDelivery_" + messageRow.index
                                color: pane.theme.hint
                                font.pixelSize: 11
                                text: messageRow.modelData.pendingOnly
                                    ? (messageRow.modelData.delivery === "revoked" || messageRow.modelData.delivery === "conflict"
                                        ? qsTr("Not delivered") : messageRow.modelData.delivery === "origin-queued" ? qsTr("Queued on linked device") : qsTr("Queued · waiting for original device"))
                                    : (messageRow.modelData.time || "") + (messageRow.modelData.outgoing
                                        ? (messageRow.modelData.delivery === "queued" ? " · " + qsTr("Queued")
                                            : messageRow.modelData.delivery === "sent" ? " · ✓"
                                            : messageRow.modelData.delivery === "read" ? " · ✓✓" : "") : "")
                            }
                            ChatIconButton {
                                id: messagePinMenu
                                objectName: "unifiedPinMenu_" + messageRow.index
                                visible: !!messageRow.modelData.pinEnabled || pane.mutationAllowed(messageRow.modelData) || pane.replyAllowed(messageRow.modelData)
                                Layout.preferredWidth: pane.theme.handheld ? 44 : 32
                                Layout.preferredHeight: pane.theme.handheld ? 44 : 32
                                faceSize: 26; glyph: "menu"
                                base: pane.theme.raised; ink: pane.theme.ink; stroke: pane.theme.divider; focusColor: pane.theme.accent
                                Accessible.name: qsTr("Message options")
                                onClicked: pinMenu.openFor(messagePinMenu,pane)
                                NLConversationMenu {
                                    id: pinMenu
                                    theme: pane.theme
                                    NLConversationMenuItem {
                                        objectName: "unifiedPinAction_" + messageRow.index
                                        theme: pane.theme
                                        visible: !!messageRow.modelData.pinEnabled
                                        text: messageRow.modelData.accountPinned ? qsTr("Unpin") : qsTr("Pin")
                                        onTriggered: pane.pinTo(messageRow.modelData,!messageRow.modelData.accountPinned)
                                    }
                                    NLConversationMenuItem {
                                        objectName: "unifiedReplyAction_" + messageRow.index
                                        theme: pane.theme
                                        visible: pane.replyAllowed(messageRow.modelData)
                                        text: qsTr("Reply")
                                        onTriggered: pane.selectReply(messageRow.modelData)
                                    }
                                    NLConversationMenuItem {
                                        objectName: "unifiedEditAction_" + messageRow.index
                                        theme: pane.theme
                                        visible: pane.mutationAllowed(messageRow.modelData)
                                        text: qsTr("Edit message")
                                        onTriggered: pane.beginMutation(messageRow.modelData,false)
                                    }
                                    NLConversationMenuItem {
                                        objectName: "unifiedDeleteAction_" + messageRow.index
                                        theme: pane.theme
                                        visible: pane.mutationAllowed(messageRow.modelData)
                                        text: qsTr("Delete for everyone")
                                        onTriggered: pane.beginMutation(messageRow.modelData,true)
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: footer.implicitHeight + 16
            color: pane.theme.sidebar
            ColumnLayout {
                id: footer
                anchors.fill: parent
                anchors.margins: 8
                spacing: 4
                Label {
                    visible: pane.notice.length > 0
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    text: pane.notice
                    color: pane.theme.hint
                }
                RowLayout {
                    visible: !!pane.replySelectionKey
                    Layout.fillWidth: true
                    ReplyQuote {
                        id: composerQuote
                        objectName: "unifiedComposerReplyQuote"
                        Layout.fillWidth: true
                        app: pane.theme
                        message: pane.quoteFor(pane.replySelectionKey)
                        onNavigate: if (composerQuote.message) pane.jumpOriginal(composerQuote.message)
                    }
                    NLButton {
                        objectName: "unifiedCancelReply"
                        text: qsTr("Cancel")
                        base: pane.theme.raised; ink: pane.theme.ink; stroke: pane.theme.divider; focusColor: pane.theme.accent
                        onClicked: pane.replySelectionKey = ""
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    TextArea {
                        id: composer
                        objectName: "unifiedAccountComposer"
                        Layout.fillWidth: true
                        Layout.maximumHeight: 120
                        placeholderText: qsTr("Message")
                        color: pane.theme.ink
                        placeholderTextColor: pane.theme.hint
                        selectionColor: pane.theme.accent
                        selectedTextColor: pane.theme.accentInk
                        wrapMode: TextEdit.Wrap
                        background: Rectangle { color: pane.theme.raised; radius: 8; border.color: pane.theme.divider }
                        onTextChanged: pane.persistDraft()
                        Keys.onReturnPressed: event => {
                            if (!(event.modifiers & Qt.ShiftModifier)) { pane.send(); event.accepted = true }
                        }
                    }
                    NLButton {
                        objectName: "unifiedAccountSend"
                        base: pane.theme.accent
                        ink: pane.theme.accentInk
                        stroke: pane.theme.accent
                        focusColor: pane.theme.accent
                        filled: true
                        text: qsTr("Send")
                        enabled: pane.conversationId.length > 0 && composer.text.trim().length > 0
                        onClicked: pane.send()
                    }
                }
            }
        }
    }
}
