pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs

Item {
    id: view
    required property var app
    required property var hub
    required property var relay
    required property var voiceClient
    required property var prefs
    property string roomId: ""
    property bool recording: false
    property int sharedFileRevision: 0
    Connections {
        target: view.relay
        function onExternalSharesChanged() { view.sharedFileRevision++ }
        function onRoomMessageMutationFinished(ok, roomWide) {
            if (!ok && roomWide) view.sendNotice = qsTr("The Room could not change this message. Older messages may be outside the edit window.")
        }
    }
    property bool sidebarRoomDirectory: false
    readonly property alias directoryHeader: workspaceHeader
    function openMentions() { roomMentions.open() }
    function closeMentions() { roomMentions.close() }
    readonly property bool mentionsOpen: roomMentions.opened
    property bool showingPeople: false
    property bool selectingPeopleChats: false
    property var selectedPeopleChats: []
    readonly property string roomStateKey: roomId.length ? "room:" + roomId : ""
    property bool loadingDraft: false
    readonly property string roomPeerKey: "roomPeer:" + roomId + ":"
    readonly property var sortedRoomPeers: app.sortedChats(relay.peers, roomPeerKey)
    onShowingPeopleChanged: if (!showingPeople) {
        selectingPeopleChats = false
        selectedPeopleChats = []
    }
    function selectPeopleChat(key) {
        const chosen = selectedPeopleChats.slice()
        const index = chosen.indexOf(key)
        if (index < 0) chosen.push(key)
        else chosen.splice(index, 1)
        selectedPeopleChats = chosen
    }
    function savePeoplePins(value) {
        app.setChatPins(selectedPeopleChats, value)
        selectedPeopleChats = []
    }
    function movePeoplePin(direction) {
        if (selectedPeopleChats.length !== 1) return
        app.moveChatPin(selectedPeopleChats[0], sortedRoomPeers.map(peer => roomPeerKey + peer.id), direction)
    }

    property bool refreshArmed: false
    property string sendNotice: ""
    onSendNoticeChanged: if (sendNotice.length) sendNoticeExpiry.restart(); else sendNoticeExpiry.stop()
    Timer { id: sendNoticeExpiry; interval: 6000; onTriggered: sendNotice = "" }
    property string pendingRoomSend: ""
    property string voiceDraftRoom: ""
    property string pendingVoiceSend: ""
    readonly property bool ownsRoomVoice: !!voiceDraftRoom.length && voiceDraftRoom === roomId
    readonly property bool recordingHere: ownsRoomVoice && attachments.recording
    readonly property bool voicePreviewActive: attachments.playbackKey === "@draft"
    readonly property bool roomVoiceLocked: ownsRoomVoice && (attachments.audioCaptureBusy || hasRoomVoiceDraft)
    property string fileDraftRoom: ""
    property string filePickerRoom: ""
    property var roomFiles: []
    readonly property int roomFileLimit: 5 * 1024 * 1024
    readonly property int roomBatchLimit: 20 * 1024 * 1024
    readonly property int roomFileCountLimit: 10
    readonly property bool canAttachRoom: visible && inRoom && !showingPeople
        && relay.state === "online" && !!relay.roomFilesSupported
    readonly property bool hasRoomFiles: fileDraftRoom === roomId && roomFiles.length > 0
    readonly property bool mayPickRoomFiles: canAttachRoom && !hasRoomFiles && !roomVoiceLocked
        && !attachments.fileStageBlockedByAudio() && !filePickerRoom.length && app.messageViewingAllowed
        && !options.opened && !confirmDelete.opened
    readonly property bool roomDropTarget: visible && inRoom && !showingPeople && !app.handheld
        && app.messageViewingAllowed && !options.opened && !confirmDelete.opened && !filePickerRoom.length
    readonly property bool canRecordRoomVoice: inRoom && relay.state === "online"
                                             && !!relay.roomVoiceNotes && !app.voiceBusy
                                             && !hasRoomFiles && !filePickerRoom.length
    readonly property bool hasRoomVoiceDraft: ownsRoomVoice
                                               && !!(attachments.voiceDraft && attachments.voiceDraft.kind)
    property string visibleDraftId: ""
    readonly property var current: roomId ? hub.roomList.find(r => r.id === roomId) || null : null
    readonly property bool inRoom: current !== null
    readonly property string roomName: current ? (current.title || current.room) : ""
    readonly property alias toastViewport: roomTimelineArea
    readonly property alias messageSelection: roomSelection
    readonly property int onlinePeople: (relay.peers || []).filter(p => p.online).length
    readonly property int unread: hub.roomList.reduce((total, room) => total + room.unread, 0)
    signal connectRequested(string page)
    signal roomRequested(string roomId)
    signal directoryRequested()
    signal dmRequested(string peerId)
    signal avatarRequested(var peer)
    signal inviteRequested(string roomId)
    signal leaveRequested(string roomId, string roomName, bool alreadyConfirmed)
    onRoomIdChanged: {
        pendingRoomSend = ""
        roomCommitDeadline.stop()
        discardRoomVoice()
        discardRoomFiles()
        filePickerRoom = ""
        loadingDraft = true
        visibleDraftId = roomId
        if (input) input.text = app.chatState(roomStateKey).draft || ""
        loadingDraft = false
        showingPeople = false
        sendNotice = ""
    }
    onVisibleChanged: if (!visible) {
        pendingRoomSend = ""
        roomCommitDeadline.stop()
        discardRoomVoice()
        discardRoomFiles()
        filePickerRoom = ""
    }
    property string pendingMentionMessage: ""
    property string pendingMentionRoom: ""
    function showMention(entry) {
        if (!entry.roomId || !entry.messageId || !app.switchRoom(entry.roomId)) return
        showingPeople = false
        pendingMentionMessage = entry.messageId
        pendingMentionRoom = entry.roomId
        mentionJump.restart()
    }
    Timer {
        id: mentionJump
        interval: 30
        onTriggered: {
            if (view.roomId !== view.pendingMentionRoom) return
            view.app.jumpConversationMessage(timeline, roomHistoryScroll.displayedRows, view.pendingMentionMessage)
            view.pendingMentionRoom = ""
            view.pendingMentionMessage = ""
        }
    }
    ConversationBrowser {
        id: roomSearch
        objectName: "roomConversationSearch"
        app: view.app
        rows: roomHistoryScroll.displayedRows
        onChosen: row => view.app.jumpConversationMessage(timeline, roomHistoryScroll.displayedRows, row.messageId)
    }
    function sharedPin(row) {
        return (relay.roomPins || []).some(pin => pin.message === row.messageId && pin.sender === row.activityAuthor)
    }
    RoomAdministration {
        id: roomAdmin
        app: view.app
        relay: view.relay
        roomName: view.current ? view.current.room : ""
        roomAddress: view.current ? view.current.address : ""
        roomTitle: view.current ? view.current.title : ""
    }
    ConversationBrowser {
        id: roomPins
        app: view.app
        mode: "pins"
        rows: roomHistoryScroll.displayedRows.filter(row => row.pinnedLocal || view.sharedPin(row))
        unpinLocal: row => view.relay.setMessagePinnedHere(row.messageId, false, true)
        canUnpinShared: row => view.sharedPin(row) && view.relay.roomAdministration
            && (view.relay.roomOwner || view.relay.roomModerator)
        unpinShared: row => view.relay.roomAdmin("unpin", {sender: row.activityAuthor, message: row.messageId})
        onChosen: row => view.app.jumpConversationMessage(timeline, roomHistoryScroll.displayedRows, row.messageId, true)
    }
    ConversationBrowser {
        id: roomMentions
        objectName: "roomMentions"
        app: view.app
        mode: "mentions"
        rows: view.hub.mentions
        onMentionsSeen: (roomId, ids) => view.hub.markMentionsSeen(roomId, ids)
        onChosen: row => {
            view.hub.markMentionsSeen(row.roomId, [row.messageId])
            view.showMention(row)
        }
    }
    function discardRoomFiles() {
        fileDraftRoom = ""
        roomFiles = []
    }
    function chooseRoomFiles() {
        if (!mayPickRoomFiles) return
        filePickerRoom = roomId
        sendNotice = ""
        Qt.inputMethod.hide()
        if (Qt.platform.os === "android") {
            if (!attachments.chooseChatFiles()) {
                filePickerRoom = ""
                sendNotice = qsTr("Could not open the file picker.")
            }
        } else {
            roomFilePicker.open()
        }
    }
    function acceptChatFiles(urls, error) {
        if (!filePickerRoom.length) return
        const destination = filePickerRoom
        filePickerRoom = ""
        if (error) sendNotice = error
        else if (urls.length) stageRoomFiles(urls, destination, false)
    }
    function stageIncomingText(plain) {
        if (!inRoom || !plain.length) return false
        if (input.text.length) {
            sendNotice = qsTr("This Room has a draft. Send or clear it first.")
            return false
        }
        input.text = plain
        return true
    }
    function pasteComposerPhoto() {
        const payload = attachments.prepareClipboardPhoto(4 * 1024 * 1024)
        if (!payload.kind && !payload.clipboardImage) return false
        if (!payload.kind) sendNotice = qsTr("Nearline could not read this clipboard image. Try attaching it as a file.")
        else if (!mayPickRoomFiles) sendNotice = qsTr("Reconnect to the room or send or discard the current attachment first.")
        else {
            fileDraftRoom = roomId
            roomFiles = [payload]
            sendNotice = ""
        }
        return true
    }
    function stageRoomFiles(urls, destination, dropped) {
        if (!destination.length || destination !== roomId || !canAttachRoom) {
            sendNotice = relay.roomFilesSupported
                ? qsTr("Reconnect to this room before attaching files.")
                : qsTr("This room’s server does not support public room attachments.")
            return false
        }
        if (hasRoomFiles || roomVoiceLocked || attachments.fileStageBlockedByAudio()) {
            sendNotice = qsTr("Send or discard the current attachment before selecting more files.")
            return false
        }
        if (!urls.length || urls.length > roomFileCountLimit) {
            sendNotice = qsTr("Choose up to %1 files at once. Nothing was attached.").arg(roomFileCountLimit)
            return false
        }
        const seen = new Set()
        for (const url of urls) {
            const key = String(url)
            if (seen.has(key) || (dropped && !attachments.isLocalDropFile(url))) {
                sendNotice = qsTr("Choose separate readable files, not folders or duplicates. Nothing was attached.")
                return false
            }
            seen.add(key)
        }
        const staged = []
        let total = 0
        for (const url of urls) {
            const payload = attachments.prepareFileWithLimit(url, Math.min(roomFileLimit, roomBatchLimit - total))
            if (!payload.kind) {
                sendNotice = "Choose readable, non-empty files up to 5 MiB each and 20 MiB in total. Nothing was attached."
                return false
            }
            total += payload.size
            staged.push(payload)
        }
        fileDraftRoom = destination
        roomFiles = staged
        sendNotice = ""
        return true
    }
    function sendRoomFiles() {
        if (!canAttachRoom || !hasRoomFiles) return false
        if (!relay.sendRoomFiles(roomFiles)) {
            sendNotice = qsTr("Could not queue these files. Check the room connection or try a smaller batch.")
            return false
        }
        discardRoomFiles()
        sendNotice = ""
        return true
    }
    function discardRoomVoice() {
        pendingVoiceSend = ""
        if (!voiceDraftRoom.length) return
        voiceDraftRoom = ""
        if (attachments.playbackKey === "@draft") attachments.clearPlayback()
        attachments.cancelRecording()
        attachments.clearVoiceDraft()
    }
    function stateLabel(state) {
        if (state === "online") return qsTr("Online")
        if (state === "offline") return qsTr("Host offline")
        if (state === "retrying") return qsTr("Reconnecting")
        if (state === "rejected") return qsTr("Invite declined")
        return qsTr("Connecting")
    }
    Timer {
        id: roomCommitDeadline
        interval: 1200
        onTriggered: {
            const destination = view.pendingRoomSend
            view.pendingRoomSend = ""
            if (destination.length && destination === view.roomId)
                view.sendNotice = qsTr("Finish composing with your keyboard, then tap Send again.")
        }
    }
    function sendFromComposer() {
        if (hasRoomFiles) {
            if (roomFiles.length > 1) roomBatchReview.present(roomFiles, roomId)
            else sendRoomFiles()
        } else if (recordingHere || hasRoomVoiceDraft) {
            if (!canRecordRoomVoice || pendingVoiceSend.length) return
            if (recordingHere) {
                pendingVoiceSend = roomId
                attachments.stopRecording()
            } else {
                sendRoomVoice()
            }
        } else {
            sendText()
        }
    }
    function finishPendingVoiceSend() {
        if (!pendingVoiceSend.length) return
        const destination = pendingVoiceSend
        pendingVoiceSend = ""
        if (visible && !showingPeople && destination === roomId && hasRoomVoiceDraft)
            sendRoomVoice()
    }
    function sendRoomVoice() {
        if (!attachments.voiceDraft.data) {
            sendNotice = qsTr("Save the long recording and attach it as a file.")
            return
        }
        if (canRecordRoomVoice && relay.sendRoomPayload(attachments.voiceDraft)) {
            discardRoomVoice()
            sendNotice = ""
        } else {
            sendNotice = qsTr("Could not send this voice note.")
        }
    }
    function sendText() {
        if (!input.enabled || !inRoom || !visible) return
        if (!input.preeditText.length) {
            if (pendingRoomSend.length) finishPendingRoomSend()
            else finishRoomSend(roomId)
            return
        }
        pendingRoomSend = roomId
        roomCommitDeadline.restart()
        Qt.inputMethod.commit()
        if (!input.preeditText.length) Qt.callLater(view.finishPendingRoomSend)
    }
    function finishPendingRoomSend() {
        if (!pendingRoomSend.length || input.preeditText.length) return
        const destination = pendingRoomSend
        pendingRoomSend = ""
        roomCommitDeadline.stop()
        finishRoomSend(destination)
    }
    property string replyDraftRoom: ""
    property var replyDraftMessage: null
    readonly property var activeReplyDraft: replyDraftRoom === roomId ? replyDraftMessage : null
    function chooseReply(row) {
        replyDraftRoom = roomId
        replyDraftMessage = row
        if (input.enabled) input.forceActiveFocus()
    }
    function clearReply() {
        replyDraftRoom = ""
        replyDraftMessage = null
    }
    function finishRoomSend(destination) {
        if (!input.enabled || !inRoom || !visible || destination !== roomId || input.preeditText.length) return
        const value = input.text.trim()
        if (!value.length) return
        const sent = activeReplyDraft ? relay.sendRoomReply(value, activeReplyDraft.messageId) : relay.sendRoomText(value)
        if (!sent) {
            sendNotice = relay.statusText || qsTr("Could not send. Check the room connection or shorten the message.")
            return
        }
        clearReply()
        loadingDraft = true
        roomEditing.clearSent()
        prefs.saveConversationDraft("room:" + destination, "")
        loadingDraft = false
        sendNotice = ""
    }
    Timer {
        interval: 10000
        repeat: true
        running: view.visible && Qt.application.state === Qt.ApplicationActive
        onTriggered: view.hub.refreshRooms()
    }
    component Ink: Label {
        color: view.app.ink
        textFormat: Text.PlainText
        font.pixelSize: 15
        elide: Text.ElideRight
    }
    component Quiet: Ink {
        color: view.app.hint
        font.pixelSize: 12
    }
    component RoomIconAction: ChatIconButton {
        base: view.app.raised
        ink: view.app.ink
        stroke: view.app.divider
        focusColor: view.app.accent
    }
    component Pill: Button {
        id: pill
        property bool emphatic: false
        implicitHeight: 44
        implicitWidth: Math.max(50, label.implicitWidth + 20)
        padding: 8
        opacity: enabled ? 1 : 0.53
        hoverEnabled: true
        background: Rectangle {
            radius: 11
            color: pill.emphatic ? view.app.accent : pill.down || pill.hovered ? view.app.tone : view.app.raised
            border.color: pill.visualFocus ? view.app.accent : view.app.divider
            border.width: pill.visualFocus ? 2 : 1
        }
        contentItem: Ink {
            id: label
            text: pill.text
            color: pill.emphatic ? view.app.accentInk : view.app.ink
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            font.pixelSize: 13
            font.weight: Font.DemiBold
        }
    }

    FileDropTarget {
        objectName: "roomFileDropTarget"
        anchors.fill: parent
        z: 5
        enabled: view.roomDropTarget
        accent: view.app.accent
        surface: view.app.sidebar
        hint: !view.relay.roomFilesSupported ? qsTr("This server does not support room attachments")
            : !view.canAttachRoom ? qsTr("Reconnect to attach files")
            : view.hasRoomFiles || view.roomVoiceLocked ? qsTr("Send or discard the current attachment first")
            : qsTr("Drop up to 5 files. They won’t send until you choose Send.")
        stageFiles: urls => view.stageRoomFiles(urls, view.roomId, true)
    }
    Connections {
        target: attachments
        function onChatFilesChosen(urls, error) { view.acceptChatFiles(urls, error) }
        function onRecordingFinalized() { view.finishPendingVoiceSend() }
    }
    FileDialog {
        id: roomFilePicker
        objectName: "roomFilePicker"
        title: qsTr("Choose room attachments")
        fileMode: FileDialog.OpenFiles
        onAccepted: {
            const destination = view.filePickerRoom
            view.filePickerRoom = ""
            if (destination.length) view.stageRoomFiles(selectedFiles, destination, false)
        }
        onRejected: view.filePickerRoom = ""
    }
    Shortcut {
        id: roomFileShortcut
        sequence: StandardKey.Open
        context: Qt.WindowShortcut
        enabled: !view.app.handheld && view.mayPickRoomFiles
        onActivated: view.chooseRoomFiles()
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: view.app.compact ? 7 : 12
        spacing: 4

        RowLayout {
            id: workspaceHeader
            objectName: "roomsWorkspaceHeader"
            Layout.fillWidth: true
            visible: view.inRoom || !view.sidebarRoomDirectory
            RoomIconAction {
                glyph: "back"
                visible: view.inRoom || view.app.compact
                objectName: "roomDirectoryBack"
                Accessible.name: view.inRoom ? qsTr("Back to Rooms") : qsTr("Back to the Nearby and Rooms sidebar")
                onClicked: view.inRoom ? view.directoryRequested() : view.app.goBack()
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2
                Quiet { text: view.inRoom ? (view.current.deviceHosted ? qsTr("LOCAL ROOM") : qsTr("PRIVATE INTERNET ROOM")) : qsTr("LOCAL AND ONLINE"); font.letterSpacing: 1.2; Layout.fillWidth: true }
                Ink { text: view.inRoom ? view.roomName : qsTr("Your rooms"); font.pixelSize: view.app.compact ? 20 : 26; font.weight: Font.DemiBold; Layout.fillWidth: true }
            }
            Pill {
                objectName: "roomWorkspaceInvite"
                visible: view.inRoom
                text: qsTr("Invite")
                emphatic: true
                enabled: view.inRoom && view.current.state !== "rejected"
                Accessible.name: qsTr("Invite to this room")
                onClicked: view.inviteRequested(view.roomId)
            }
        }

        Button {
            id: compactMentionsLink
            visible: !view.inRoom && !view.sidebarRoomDirectory
            objectName: "roomDirectoryMentionsButton"
            text: view.hub.unreadMentions === 1 ? qsTr("1 mention") : qsTr("%1 mentions").arg(view.hub.unreadMentions)
            implicitHeight: 40
            background: Rectangle { radius: 5; color: "transparent"; border.color: compactMentionsLink.visualFocus ? view.app.accent : "transparent" }
            contentItem: Label { text: compactMentionsLink.text; color: view.app.accent; font.underline: true; verticalAlignment: Text.AlignVCenter }
            onClicked: roomMentions.open()
        }

        Quiet {
            visible: view.inRoom || !view.sidebarRoomDirectory
            text: view.inRoom ? view.stateLabel(view.current.state) + "  ·  " + view.onlinePeople + " other" + (view.onlinePeople === 1 ? "" : "s") + " online"
                : view.hub.roomList.length + " joined" + (view.unread ? "  ·  " + view.unread + " unread" : "")
            Layout.fillWidth: true
            Layout.bottomMargin: 1
        }

        RowLayout {
            visible: view.inRoom
            Layout.fillWidth: true
            spacing: 6
            Pill {
                text: qsTr("Chat")
                emphatic: !view.showingPeople
                onClicked: view.showingPeople = false
                objectName: "roomChatTab"
            }
            Pill {
                text: qsTr("People")
                emphatic: view.showingPeople
                onClicked: view.showingPeople = true
                objectName: "roomPeopleTab"
            }
            Pill {
                text: view.voiceClient.groupActive ? qsTr("Join voice") : qsTr("Group voice")
                enabled: view.relay.state === "online" && view.relay.roomGroupCalls !== false
                         && !view.app.voiceBusy && !view.recording
                objectName: "joinRoomVoiceButton"
                onClicked: { Qt.inputMethod.hide(); view.voiceClient.joinGroup() }
            }
            Pill {
                visible: !!view.voiceClient.videoSupported
                enabled: view.relay.state === "online" && view.relay.roomGroupCalls !== false
                         && !view.app.voiceBusy && !view.recording
                text: view.voiceClient.groupVideoActive ? qsTr("Join video") : qsTr("Group video")
                objectName: "joinRoomVideoButton"
                onClicked: { Qt.inputMethod.hide(); view.voiceClient.joinGroupVideo() }
            }
            Pill {
                text: qsTr("More")
                Accessible.name: qsTr("Room options")
                objectName: "roomOptionsButton"
                onClicked: options.open()
            }
            Item { Layout.fillWidth: true }
        }

        Quiet {
            visible: view.inRoom && view.current.description.length > 0
            text: view.inRoom ? view.current.description : ""
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            maximumLineCount: 2
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: emptyCopy.implicitHeight + 20
            visible: {
                if (!view.inRoom) return !view.sidebarRoomDirectory && directory.count === 0
                if (view.showingPeople) return roomPeople.count === 0
                return !view.relay.roomChatSupported || timeline.count === 0
            }
            color: view.app.raised
            radius: 13
            border.color: view.app.divider
            Quiet {
                id: emptyCopy
                anchors.fill: parent
                anchors.margins: 10
                wrapMode: Text.Wrap
                verticalAlignment: Text.AlignVCenter
                text: !view.inRoom ? qsTr("Join with a private invite or create a room. Joined rooms appear here.") :
                    view.showingPeople ? qsTr("Nobody else is here yet. Share an invite to bring someone in.") :
                    !view.relay.roomChatSupported ? (view.relay.state === "online" ? qsTr("This server doesn’t support room chat yet. You can still message people directly.") : qsTr("Messages will appear when the room connects.")) :
                    qsTr("Say hello to everyone in the room. Open People for a direct chat or call.")
            }
        }

        MessageSelectionBar {
            id: roomSelection
            Layout.fillWidth: true
            app: view.app
            conversation: view.visible && view.inRoom && !view.showingPeople ? view.roomId : ""
            rows: view.relay.roomMessages
            deleteHere: id => view.relay.hideMessageHere(id, true)
            deleteEveryone: view.relay.roomMessageMutation ? id => view.relay.mutateRoomMessage(id, true, "", true) : null
            asynchronous: true
            Connections {
                target: view.relay
                function onMessageDeleteFinished(id, ok, roomWide) {
                    if (roomWide) roomSelection.complete(id, ok)
                }
            }
        }
        Item {
            id: roomTimelineArea
            Layout.fillWidth: true
            Layout.fillHeight: true

            ChatWallpaper {
                anchors.fill: parent
                preferences: view.prefs
                visible: view.inRoom && !view.showingPeople
            }

            Item {
                objectName: "roomDesktopEmpty"
                anchors.fill: parent
                visible: view.sidebarRoomDirectory && !view.inRoom
                Column {
                    anchors.centerIn: parent
                    width: Math.min(Math.max(0, parent.width - 30), 430)
                    spacing: 7
                    Ink {
                        width: parent.width
                        horizontalAlignment: Text.AlignHCenter
                        text: qsTr("Choose a room")
                        font.pixelSize: 24
                        font.weight: Font.DemiBold
                    }
                    Quiet {
                        width: parent.width
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.Wrap
                        text: view.hub.roomList.length > 0
                            ? qsTr("Select a room on the left to open its chat here.")
                            : qsTr("Join or create a room from the sidebar to start chatting.")
                    }
                }
            }

            ListView {
                id: directory
                objectName: "internetRoomDirectory"
                anchors.fill: parent
                visible: !view.inRoom && !view.sidebarRoomDirectory
                model: view.app.sortedRooms
                spacing: 7
                clip: true
                flickableDirection: Flickable.VerticalFlick
                boundsBehavior: Flickable.DragOverBounds
                onVerticalOvershootChanged: if (dragging && verticalOvershoot < -58) view.refreshArmed = true
                onDraggingChanged: if (!dragging && view.refreshArmed) {
                    view.refreshArmed = false
                    view.hub.refreshRooms()
                }
                ScrollBar.vertical: ScrollBar { LayoutMirroring.enabled: false; anchors.right: parent.right }
                delegate: Button {
                    id: roomCard
                    required property var modelData
                    width: ListView.view.width
                    height: 68
                    objectName: "internetRoomCard_" + modelData.id
                    Accessible.name: (modelData.title || modelData.room) + ", " + view.stateLabel(modelData.state)
                    Accessible.description: modelData.unread ? modelData.unread + qsTr(" unread messages. Open room.") : qsTr("Open room.")
                    onClicked: view.roomRequested(modelData.id)
                    TapHandler { acceptedButtons: Qt.RightButton; onTapped: roomCardMenu.openFor(roomCard, view) }
                    NLConversationMenu {
                        id: roomCardMenu
                        theme: view.app
                        NLConversationMenuItem { theme: view.app; text: qsTr("Mark as read"); onTriggered: view.app.markChatsRead(["room:" + roomCard.modelData.id]) }
                        NLConversationMenuItem { theme: view.app; text: qsTr("Mark as unread"); onTriggered: view.app.flagUnread("room:" + roomCard.modelData.id) }
                    }
                    hoverEnabled: true
                    background: Rectangle {
                        radius: 13
                        color: roomCard.down || roomCard.hovered ? view.app.tone : view.app.raised
                        border.color: roomCard.visualFocus ? view.app.accent : view.app.divider
                        border.width: roomCard.visualFocus ? 2 : 1
                    }
                    contentItem: RowLayout {
                        spacing: 10
                        Rectangle {
                            Layout.preferredWidth: 39
                            Layout.preferredHeight: 39
                            radius: 10
                            color: view.app.tone
                            Ink { anchors.centerIn: parent; text: "#"; color: view.app.accent; font.weight: Font.Bold }
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Ink { text: roomCard.modelData.title || roomCard.modelData.room; Layout.fillWidth: true; font.weight: Font.DemiBold }
                            Quiet { text: view.app.previewConversation(roomCard.modelData, "room:" + roomCard.modelData.id) || (roomCard.modelData.deviceHosted ? qsTr("Local room") : qsTr("Internet room")); maximumLineCount: 1; elide: Text.ElideRight; Layout.fillWidth: true }
                        }
                        Ink {
                            visible: !!view.app.chatState("room:" + roomCard.modelData.id).unread
                            text: "●"
                            Accessible.name: qsTr("Marked unread")
                        }
                        Ink {
                            visible: roomCard.modelData.unread > 0
                            text: roomCard.modelData.unread > 99 ? "99+" : String(roomCard.modelData.unread)
                            color: view.app.accent
                            font.weight: Font.Bold
                        }
                    }
                }
            }

            ListView {
                id: roomPeople
                anchors.fill: parent
                visible: view.inRoom && view.showingPeople
                model: view.sortedRoomPeers
                spacing: 6
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar { LayoutMirroring.enabled: false; anchors.right: parent.right }
                headerPositioning: ListView.OverlayHeader
                header: Rectangle {
                    width: roomPeople.width
                    height: view.selectingPeopleChats ? Math.max(45, peopleActions.childrenRect.height + 4) : 45
                    color: view.app.canvas
                    z: 2
                    Flow {
                        id: peopleActions
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        spacing: 4
                        RoomIconAction {
                            glyph: view.selectingPeopleChats ? "close" : "menu"
                            Accessible.name: view.selectingPeopleChats ? qsTr("End selection") : qsTr("Select conversations")
                            onClicked: {
                                view.selectedPeopleChats = []
                                view.selectingPeopleChats = !view.selectingPeopleChats
                            }
                        }
                        Pill { visible: view.selectingPeopleChats; enabled: view.selectedPeopleChats.length > 0; text: qsTr("Pin"); onClicked: view.savePeoplePins(true) }
                        Pill { visible: view.selectingPeopleChats; enabled: view.selectedPeopleChats.length > 0; text: qsTr("Unpin"); onClicked: view.savePeoplePins(false) }
                        Pill { visible: view.selectingPeopleChats; enabled: view.selectedPeopleChats.length === 1; text: "↑"; Accessible.name: qsTr("Move selected pin up"); onClicked: view.movePeoplePin(-1) }
                        Pill { visible: view.selectingPeopleChats; enabled: view.selectedPeopleChats.length === 1; text: "↓"; Accessible.name: qsTr("Move selected pin down"); onClicked: view.movePeoplePin(1) }
                        Pill { visible: view.selectingPeopleChats; text: qsTr("Select all"); onClicked: view.selectedPeopleChats = view.sortedRoomPeers.map(peer => view.roomPeerKey + peer.id) }
                        Pill { visible: view.selectingPeopleChats; enabled: view.selectedPeopleChats.length > 0; text: qsTr("Mark as read"); onClicked: { view.app.markChatsRead(view.selectedPeopleChats); view.selectedPeopleChats = [] } }
                        Pill { visible: view.selectingPeopleChats; enabled: view.selectedPeopleChats.length > 0; text: qsTr("Mark as unread"); onClicked: { for (const key of view.selectedPeopleChats) view.app.flagUnread(key); view.selectedPeopleChats = [] } }
                    }
                }
                delegate: RowLayout {
                    id: person
                    required property var modelData
                    readonly property bool pendingSharedFile: {
                        const updated = view.sharedFileRevision
                        return !!(view.relay && view.relay.externalSharingSupported
                                  && view.relay.externalShareState(person.modelData.id).pending)
                    }
                    width: ListView.view.width
                    height: 50
                    Button {
                        Layout.preferredWidth: 46
                        Layout.preferredHeight: 46
                        Accessible.name: qsTr("Open profile for ") + person.modelData.name
                        onClicked: view.avatarRequested(person.modelData)
                        background: Rectangle { radius: 11; color: view.app.tone; border.color: view.app.divider }
                        contentItem: Item {
                            Ink {
                                anchors.centerIn: parent
                                visible: !person.modelData.photo
                                text: view.app.initials(person.modelData.name)
                                font.weight: Font.Bold
                                color: view.app.accent
                            }
                            Image {
                                anchors.fill: parent
                                visible: !!person.modelData.photo
                                source: person.modelData.photo || ""
                                fillMode: Image.PreserveAspectFit
                            }
                        }
                    }
                    Pill {
                        id: personChat
                        readonly property string key: view.roomPeerKey + person.modelData.id
                        readonly property bool chosen: view.selectedPeopleChats.indexOf(key) >= 0
                        readonly property bool pinned: view.prefs.conversationPins.indexOf(key) >= 0
                        Layout.fillWidth: true
                        text: person.modelData.name
                        emphatic: chosen
                        onClicked: view.selectingPeopleChats
                            ? view.selectPeopleChat(key) : view.dmRequested(person.modelData.id)
                        contentItem: RowLayout {
                            spacing: 6
                            Ink { visible: view.selectingPeopleChats; text: personChat.chosen ? "☑" : "☐" }
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 0
                                Ink { text: personChat.text; font.weight: Font.DemiBold; Layout.fillWidth: true; color: personChat.chosen ? view.app.accentInk : view.app.ink }
                                Quiet {
                                    text: view.app.previewConversation(person.modelData, personChat.key)
                                        || (person.pendingSharedFile ? qsTr("Shared Files") : "")
                                    visible: text.length > 0
                                    maximumLineCount: 1
                                    elide: Text.ElideRight
                                    Layout.fillWidth: true
                                    color: personChat.chosen ? view.app.accentInk : view.app.hint
                                }
                            }
                            Ink { visible: !!view.app.chatState(personChat.key).unread; text: "●"; color: view.app.accent; Accessible.name: qsTr("Marked unread") }
                            Ink { visible: personChat.pinned; text: "◆"; color: personChat.chosen ? view.app.accentInk : view.app.accent }
                            Rectangle {
                                Layout.preferredHeight: 19
                                Layout.preferredWidth: Math.max(19, roomPeerUnread.implicitWidth + 8)
                                visible: person.modelData.unread > 0
                                radius: height / 2
                                color: personChat.chosen ? view.app.raised : view.app.accent
                                Ink {
                                    id: roomPeerUnread
                                    anchors.centerIn: parent
                                    text: person.modelData.unread > 99 ? "99+" : String(person.modelData.unread || 0)
                                    color: personChat.chosen ? view.app.ink : view.app.accentInk
                                    font.pixelSize: 11
                                    Accessible.ignored: true
                                }
                            }
                        }
                    }
                }
            }

            ListView {
                id: timeline
                readonly property var historyNavigation: roomHistoryScroll
                objectName: "roomChatTimeline"
                anchors.fill: parent
                visible: view.inRoom && !view.showingPeople
                opacity: roomHistoryScroll.canShowTimeline ? 1 : 0
                model: roomHistoryScroll.historyModel
                clip: true
                spacing: view.prefs.compactMessages ? 2 : 5
                topMargin: 4
                bottomMargin: 52
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar { LayoutMirroring.enabled: false; anchors.right: parent.right }
                delegate: Item {
                    id: message
                    required property var messageRowData
                    readonly property var modelData: messageRowData
                    readonly property bool pinned: !!modelData.pinnedLocal || view.sharedPin(modelData)
                    width: ListView.view.width
                    height: bubble.implicitHeight + roomDivider.height
                    UnreadDivider {
                        id: roomDivider
                        width: parent.width
                        ink: view.app.accent
                        visible: roomHistoryScroll.unreadBoundary.length > 0
                            && roomHistoryScroll.unreadBoundary === message.modelData.messageId
                    }
                    Rectangle {
                        id: bubble
                        anchors.top: roomDivider.bottom
                        height: implicitHeight
                        implicitHeight: contents.implicitHeight + 12
                        width: Math.min(message.width, Math.max(Math.min(message.width, 120), Math.min(message.width * .87, contents.implicitWidth + 22)))
                        anchors.left: message.modelData.outgoing ? undefined : parent.left
                        anchors.right: message.modelData.outgoing ? parent.right : undefined
                        radius: 12
                        color: message.modelData.outgoing ? view.app.tone : view.app.raised
                        border.width: 1
                        border.color: message.pinned ? view.app.accent : view.app.divider
                        Rectangle {
                            anchors.fill: parent
                            visible: roomHistoryScroll.highlightedMessageId === message.modelData.messageId
                            z: 3
                            radius: bubble.radius
                            color: Qt.rgba(view.app.accent.r, view.app.accent.g, view.app.accent.b, 0.18)
                            border.width: 2
                            border.color: view.app.accent
                        }
                        ColumnLayout {
                            id: contents
                            enabled: !roomSelection.active
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.top: parent.top
                            anchors.leftMargin: 8
                            anchors.rightMargin: 8
                            anchors.topMargin: 6
                            spacing: 2
                            RowLayout {
                                visible: message.pinned
                                Layout.fillWidth: true
                                spacing: 4
                                ConversationPin {
                                    ink: view.app.accent
                                    Layout.preferredWidth: 14
                                    Layout.preferredHeight: 14
                                }
                                Quiet {
                                    Layout.fillWidth: true
                                    text: qsTr("Pinned")
                                    color: view.app.accent
                                }
                            }
                            Quiet {
                                text: (message.modelData.outgoing ? qsTr("You") : (message.modelData.senderName || qsTr("Room member")))
                                    + ((view.prefs.showMessageTime !== false && message.modelData.time) ? "  ·  " + message.modelData.time : "")
                                    + (message.modelData.messageEdited ? "  ·  " + qsTr("Edited") : "")
                                    + (message.modelData.outgoing && view.app.formattedDelivery(message.modelData, false)
                                       ? "  ·  " + view.app.formattedDelivery(message.modelData, false) : "")
                                Accessible.name: (message.modelData.outgoing ? qsTr("You") : (message.modelData.senderName || qsTr("Room member")))
                                    + (message.modelData.outgoing && view.app.formattedDelivery(message.modelData, true)
                                       ? " · " + view.app.formattedDelivery(message.modelData, true) : "")
                                Layout.fillWidth: true
                                color: view.app.accent
                            }
                            ReplyQuote {
                                visible: !!message.modelData.replyTo
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                Layout.preferredWidth: visible ? 122 : 0
                                app: view.app
                                message: visible ? roomHistoryScroll.displayedRows.find(row => row.messageId === message.modelData.replyTo) || null : null
                                onNavigate: view.app.jumpConversationMessage(timeline, roomHistoryScroll.displayedRows, message.modelData.replyTo, true)
                            }
                            ExpandableMessageText {
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                app: view.app
                                historyController: roomHistoryScroll
                                messageId: message.modelData.messageId
                                bodyText: message.modelData.kind === "voice" || message.modelData.kind === "room-voice"
                                      ? qsTr("Voice note") : message.modelData.kind === "file"
                                      ? (message.modelData.name || qsTr("Attachment")) : (message.modelData.text || "")
                                textSize: view.prefs.chatFontSize || 15
                                likeMessage: ["text", "room-text"].includes(message.modelData.kind)
                                    && view.app.canQuickReact(true, message.modelData)
                                    ? () => view.app.quickMessageReaction(true, message.modelData, "👍") : null
                            }
                            Quiet {
                                readonly property string sizeLabel: attachments.displaySize(message.modelData)
                                visible: message.modelData.kind === "file" && (sizeLabel.length > 0 || !!message.modelData.fileRemoved)
                                text: message.modelData.fileRemoved
                                    ? qsTr("File removed from this device") + (sizeLabel ? " · " + sizeLabel : "")
                                    : sizeLabel
                                Layout.fillWidth: true
                            }
                            RowLayout {
                                visible: message.modelData.kind === "file"
                                Layout.fillWidth: true
                                Layout.minimumWidth: visible ? 146 : 0
                                Pill {
                                    visible: !!(message.modelData.data || message.modelData.archivePath)
                                    text: qsTr("Open")
                                    onClicked: {
                                        view.sendNotice = attachments.openInViewer(message.modelData) ? ""
                                            : (attachments.statusText || qsTr("Could not open this file."))
                                    }
                                }
                                Pill {
                                    visible: !!(message.modelData.data || message.modelData.archivePath)
                                    text: qsTr("Save as…")
                                    onClicked: view.app.saveAttachment(message.modelData)
                                }
                            }
                            Pill {
                                visible: !!message.modelData.canCancel
                                text: qsTr("Cancel send")
                                onClicked: view.relay.cancelQueuedMessage(message.modelData.messageId)
                            }
                            VoiceNoteControls {
                                visible: (message.modelData.kind === "voice" || message.modelData.kind === "room-voice")
                                         && !!(message.modelData.data || message.modelData.archivePath)
                                Layout.fillWidth: true
                                Layout.minimumWidth: visible ? 146 : 0
                                app: view.app
                                note: message.modelData.kind === "room-voice"
                                      ? Object.assign({}, message.modelData, {kind: "voice"}) : message.modelData
                                playbackId: "room-note:" + view.roomId + ":" + message.modelData.messageId
                                onMenuRequested: roomMessageMenu.openCentered()
                            }
                            MessageInteractions {
                                Layout.fillWidth: true
                                app: view.app
                                message: message.modelData
                                removeOwnReaction: view.app.canQuickReact(true, message.modelData)
                                    ? () => view.app.quickMessageReaction(true, message.modelData, "") : null
                            }
                        }
                    }
                    MessageMenuTrigger {
                        id: roomMessageMenu
                        z: 2
                        selection: roomSelection
                        focusColor: view.app.accent
                        anchors.fill: bubble
                        messageId: message.modelData.messageId || ""
                        onMenuRequested: (messageId, position) => view.app.openMessageMenu(true, messageId, position)
                    }
                    ChatReadTracker {
                        viewport: timeline
                        row: message
                        messageId: message.modelData.messageId || ""
                        leadingInset: roomDivider.height
                        eligible: !message.modelData.outgoing && !!message.modelData.homeUnread && roomHistoryScroll.canTrackRead
                                  && view.app.active && !view.showingPeople
                                  && !options.opened && !confirmDelete.opened && view.app.messageViewingAllowed
                        onViewed: roomHistoryScroll.reportViewed(messageId)
                    }
                }
            }
            ChatHistoryScroll {
                id: roomHistoryScroll
                history: timeline
                conversation: view.visible && view.inRoom && !view.showingPeople ? view.roomId : ""
                rows: view.relay.roomMessages
                foreground: view.app.active && Qt.application.state === Qt.ApplicationActive
                base: view.app.raised
                ink: view.app.accent
                stroke: view.app.divider
                focusColor: view.app.accent
                onClicked: roomAutoscroll.stop()
                onReadBatch: (targetConversation, ids) => {
                    if (targetConversation === view.roomId) view.relay.markVisibleRead("@room", ids)
                }
            }
            ChatAutoscroll {
                id: roomAutoscroll
                history: timeline
                conversation: roomHistoryScroll.displayedConversation
                windowActive: view.app.active
                accent: view.app.accent
                surface: view.app.sidebar
            }
        }

        AttachmentUploadStatus {
            Layout.fillWidth: true
            upload: view.relay ? view.relay.attachmentUpload : null
            destination: view.inRoom && !view.showingPeople ? "@room" : ""
            ink: view.app.hint
            accent: view.app.accent
            track: view.app.divider
        }
        Quiet {
            visible: text.length > 0
            text: view.sendNotice || (view.voiceDraftRoom === view.roomId && view.voiceDraftRoom.length ? attachments.statusText : "")
            Layout.fillWidth: true
            wrapMode: Text.Wrap
        }
        Pill {
            objectName: "roomMicrophoneSettingsButton"
            visible: view.inRoom && !view.showingPeople && view.voiceDraftRoom.length > 0
                     && view.voiceDraftRoom === view.roomId && attachments.microphoneNeedsSettings
            text: qsTr("Open microphone settings")
            Layout.fillWidth: true
            onClicked: attachments.openMicrophoneSettings()
        }
        RowLayout {
            visible: view.inRoom && !view.showingPeople && (view.recordingHere || view.hasRoomVoiceDraft)
            Layout.fillWidth: true
            spacing: 3
            RoomIconAction {
                objectName: "discardRoomVoiceButton"
                faceSize: 28
                glyph: view.recordingHere ? "close" : "trash"
                ink: view.app.discardInk
                Accessible.name: view.recordingHere ? qsTr("Cancel recording") : qsTr("Discard voice note")
                onClicked: view.discardRoomVoice()
            }
            Quiet {
                Layout.fillWidth: true
                text: view.recordingHere ? qsTr("Recording · %1").arg(view.app.formattedDuration(attachments.recordingSeconds))
                    : qsTr("Voice note")
            }
            RoomIconAction {
                visible: view.hasRoomVoiceDraft
                faceSize: 28
                glyph: view.voicePreviewActive && attachments.playbackState === "playing" ? "pause" : "play"
                Accessible.name: glyph === "pause" ? qsTr("Pause voice note preview") : qsTr("Play voice note preview")
                onClicked: attachments.play(attachments.voiceDraft)
            }
            Pill {
                visible: view.hasRoomVoiceDraft
                text: qsTr("Save as")
                onClicked: view.app.saveAttachment(attachments.voiceDraft)
            }
            RoomIconAction {
                visible: view.hasRoomVoiceDraft && view.voicePreviewActive
                faceSize: 28
                glyph: "stop"
                Accessible.name: qsTr("Stop voice note preview")
                onClicked: attachments.clearPlayback()
            }
        }
        RowLayout {
            visible: view.inRoom && !view.showingPeople && !!view.activeReplyDraft
            Layout.fillWidth: true
            ReplyQuote {
                Layout.fillWidth: true
                app: view.app
                message: view.activeReplyDraft
                onNavigate: view.app.jumpConversationMessage(timeline, roomHistoryScroll.displayedRows, view.activeReplyDraft.messageId, true)
            }
            RoomIconAction {
                glyph: "close"
                Accessible.name: qsTr("Cancel reply")
                onClicked: view.clearReply()
            }
        }
        RowLayout {
            objectName: "roomFileDraft"
            visible: view.inRoom && !view.showingPeople && view.hasRoomFiles
            Layout.fillWidth: true
            spacing: 4
            RoomIconAction {
                objectName: "discardRoomFilesButton"
                faceSize: 28
                glyph: "trash"
                ink: view.app.discardInk
                Accessible.name: qsTr("Discard attachment")
                onClicked: { view.discardRoomFiles(); view.sendNotice = "" }
            }
            Image {
                source: (view.roomFiles.length === 1 && view.roomFiles[0].clipboardPreview) || ""
                visible: source.toString().length > 0
                Layout.preferredWidth: 42
                Layout.preferredHeight: 36
                sourceSize: Qt.size(84, 72)
                fillMode: Image.PreserveAspectFit
                cache: false
            }
            Quiet {
                Layout.fillWidth: true
                elide: Text.ElideRight
                text: view.roomFiles.length === 1 ? view.roomFiles[0].name
                    : qsTr("%1 files staged").arg(view.roomFiles.length)
            }
            Pill {
                objectName: "expandStagedRoomFiles"
                text: "⌄"
                Accessible.name: qsTr("Review staged files")
                onClicked: roomBatchReview.present(view.roomFiles, view.roomId, true)
            }
        }
        Quiet {
            visible: view.inRoom && !view.showingPeople && view.relay.roomChatSupported
                && view.relay.state === "online" && !view.relay.roomFilesSupported
            text: qsTr("This room’s server does not yet support public attachments. You can still attach files in a direct chat.")
            Layout.fillWidth: true
            wrapMode: Text.Wrap
        }
        RowLayout {
            visible: view.inRoom && !view.showingPeople && view.relay.roomChatSupported
            Layout.fillWidth: true
            spacing: 3
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: Math.max(44, Math.min(120, input.implicitHeight) + 2)
                radius: 14
                color: view.app.raised
                border.color: input.activeFocus ? view.app.accent : view.app.divider
                border.width: input.activeFocus ? 2 : 1
                RowLayout {
                    anchors.fill: parent
                    anchors.margins: 1
                    spacing: 0
                    RoomIconAction {
                        objectName: "chooseRoomFilesButton"
                        visible: !!view.relay.roomFilesSupported && !view.hasRoomFiles && !view.roomVoiceLocked
                        enabled: view.mayPickRoomFiles
                        glyph: "clip"
                        Accessible.name: qsTr("Attach up to %1 files to this room").arg(view.roomFileCountLimit)
                        onClicked: view.chooseRoomFiles()
                    }
                    ScrollView {
                        id: inputScroll
                        Layout.fillWidth: true
                        Layout.preferredHeight: Math.min(120, input.implicitHeight)
                        clip: true
                        contentWidth: availableWidth
                        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                        ScrollBar.vertical.policy: ScrollBar.AsNeeded
                        function followCursor() {
                            if (!contentItem || !input) return
                            const y = input.cursorRectangle.y
                            const bottom = y + input.cursorRectangle.height + input.bottomPadding
                            if (y < contentItem.contentY) contentItem.contentY = Math.max(0, y - input.topPadding)
                            else if (bottom > contentItem.contentY + availableHeight) contentItem.contentY = Math.max(0, bottom - availableHeight)
                        }
                        TextArea {
                            id: input
                            textFormat: TextEdit.PlainText
                            wrapMode: TextEdit.Wrap
                            selectByKeyboard: true
                            onCursorRectangleChanged: inputScroll.followCursor()
                            persistentSelection: true
                            Keys.onShortcutOverride: event => {
                                if (event.matches(StandardKey.Paste)) event.accepted = true
                            }
                            Keys.onPressed: event => {
                                if (event.matches(StandardKey.Paste)) { roomEditing.paste(); event.accepted = true }
                                else if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
                                         && !(event.modifiers & Qt.ShiftModifier) && view.prefs.sendOnEnter) {
                                    event.accepted = true
                                    view.sendFromComposer()
                                }
                            }
                            ComposerEditingMenu {
                                id: roomEditing
                                field: input
                                app: view.app
                                pastePhoto: view.pasteComposerPhoto
                            }
                            onTextChanged: if (!view.loadingDraft && view.roomStateKey.length && view.roomId === view.visibleDraftId)
                                preferences.saveConversationDraft(view.roomStateKey, text)
                            objectName: "roomMessageInput"
                            implicitHeight: Math.max(42, contentHeight + topPadding + bottomPadding + 3)
                            leftPadding: 6
                            rightPadding: 6
                            placeholderText: view.relay.state === "online" ? qsTr("Message the room…") : qsTr("Waiting for connection…")
                            Accessible.name: qsTr("Room message")
                            enabled: view.relay.state === "online"

                            selectByMouse: true
                            color: view.app.ink
                            placeholderTextColor: view.app.hint

                            onPreeditTextChanged: {
                                if (view.pendingRoomSend.length && !preeditText.length)
                                    Qt.callLater(view.finishPendingRoomSend)
                            }
                            background: Item {}
                        }
                    }
                    RoomIconAction {
                        objectName: "recordRoomVoiceButton"
                        visible: !view.hasRoomVoiceDraft && !view.hasRoomFiles && !!view.relay.roomVoiceNotes
                        enabled: !view.pendingVoiceSend.length
                            && (view.recordingHere || (view.canRecordRoomVoice && !attachments.audioCaptureBusy))
                        glyph: view.recordingHere ? "stop" : "mic"
                        Accessible.name: view.recordingHere ? qsTr("Finish recording the room voice note")
                                                               : qsTr("Record a room voice note")
                        onClicked: {
                            if (view.recordingHere) {
                                attachments.stopRecording()
                            } else {
                                view.voiceDraftRoom = view.roomId
                                view.sendNotice = ""
                                Qt.inputMethod.hide()
                                attachments.startRecording()
                            }
                        }
                    }
                }
            }
            RoomIconAction {
                objectName: "sendRoomTextButton"
                glyph: "send"
                Accessible.name: view.recordingHere || view.hasRoomVoiceDraft ? qsTr("Send voice note")
                    : view.hasRoomFiles ? qsTr("Send attachment") : qsTr("Send message")
                base: view.app.accent
                stroke: view.app.accent
                ink: view.app.accentInk
                focusPolicy: view.app.handheld ? Qt.TabFocus : Qt.StrongFocus
                enabled: !view.pendingVoiceSend.length
                    && (view.hasRoomFiles ? view.canAttachRoom
                        : view.recordingHere || view.hasRoomVoiceDraft ? view.canRecordRoomVoice
                        : input.enabled && (input.text.trim().length > 0 || input.preeditText.trim().length > 0))
                onClicked: view.sendFromComposer()
            }
        }
    }

    AttachmentBatchReview {
        id: roomBatchReview
        app: view.app
        onFilesChanged: draft => {
            if (draft.owner !== view.roomId || !view.hasRoomFiles) return
            if (draft.files.length) view.roomFiles = draft.files
            else view.discardRoomFiles()
        }
        onConfirmed: draft => {
            if (view.visible && !view.showingPeople && draft.owner === view.roomId) view.sendRoomFiles()
        }
    }
    Popup {
        id: confirmDelete
        property string requestedRoom: ""
        property bool leaveAfter: false
        modal: true
        focus: true
        anchors.centerIn: Overlay.overlay
        width: Math.min(view.width - 22, 370)
        implicitHeight: confirmDeleteContent.implicitHeight + 2 * padding
        padding: 14
        background: Rectangle { radius: 15; color: view.app.sidebar; border.color: view.app.divider }
        contentItem: ColumnLayout {
            id: confirmDeleteContent
            spacing: 9
            Ink { text: confirmDelete.leaveAfter ? qsTr("Delete chat and leave?") : qsTr("Clear this room chat?"); font.pixelSize: 17; font.weight: Font.DemiBold; Layout.fillWidth: true }
            Quiet {
                text: confirmDelete.leaveAfter
                    ? qsTr("Remove this room from your list and clear its messages on this device. Other people’s copies and separately saved files are kept.")
                    : qsTr("Clear messages on this device only and cancel queued sends. You’ll stay in the room. Other people’s copies and separately saved files are kept.")
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            Item { Layout.fillHeight: true }
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                Pill { text: qsTr("Cancel"); onClicked: confirmDelete.close() }
                Pill {
                    text: confirmDelete.leaveAfter ? qsTr("Delete and leave") : qsTr("Clear chat")
                    emphatic: true
                    onClicked: {
                        const room = confirmDelete.requestedRoom
                        const leave = confirmDelete.leaveAfter
                        confirmDelete.close()
                        if (!view.inRoom || view.roomId !== room || (leave && !view.app.canNavigateCall())) return
                        if (attachments.playbackKey !== "@draft") attachments.clearPlayback()
                        if (!view.relay.clearRoomChat()) {
                            view.sendNotice = qsTr("Could not clear local room history.")
                            return
                        }
                        if (leave) view.leaveRequested(room, view.roomName, true)
                    }
                }
            }
        }
    }

    component RoomCheck: CheckBox {
        id: check
        Layout.fillWidth: true
        implicitHeight: Math.max(44, contentItem.implicitHeight + 10)
        spacing: 10
        indicator: Rectangle {
            width: 23
            height: 23
            radius: 5
            x: check.leftPadding
            y: Math.round((check.height - height) / 2)
            color: check.checked ? view.app.accent : view.app.raised
            border.width: check.visualFocus ? 2 : 1
            border.color: view.app.accent
            Text {
                anchors.centerIn: parent
                text: "✓"
                visible: check.checked
                color: view.app.accentInk
                font.pixelSize: 17
                font.bold: true
            }
        }
        contentItem: Ink {
            text: check.text
            leftPadding: check.indicator.width + check.spacing
            verticalAlignment: Text.AlignVCenter
            wrapMode: Text.Wrap
        }
    }

    Popup {
        id: options
        modal: true
        focus: true
        anchors.centerIn: Overlay.overlay
        width: Math.min(view.width - 22, 400)
        padding: 15
        background: Rectangle { radius: 15; color: view.app.sidebar; border.color: view.app.divider }
        onOpened: {
            roomNotificationMode.currentIndex = Math.max(0,
                ["all", "mentions", "muted"].indexOf(view.hub.notificationMode(view.roomId)))
            titleField.text = view.relay.roomTitle
            descField.text = view.relay.roomDescription
            voiceNotesOption.checked = !!view.relay.roomVoiceNotes
            groupCallsOption.checked = view.relay.roomGroupCalls !== false
        }
        contentItem: ColumnLayout {
            spacing: 9
            Ink { text: qsTr("Room options"); font.pixelSize: 19; Layout.fillWidth: true; font.weight: Font.Bold }
            Quiet {
                visible: view.relay.roomOwner
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("Only the creator can change the name, description, or room voice permissions.")
            }
            TextField { id: titleField; visible: view.relay.roomOwner; Layout.fillWidth: true; maximumLength: 64; placeholderText: qsTr("Display name"); color: view.app.ink; placeholderTextColor: view.app.hint; background: Rectangle { color: view.app.raised; radius: 8; border.color: view.app.divider } }
            TextField { id: descField; visible: view.relay.roomOwner; Layout.fillWidth: true; maximumLength: 250; placeholderText: qsTr("Room description"); color: view.app.ink; placeholderTextColor: view.app.hint; background: Rectangle { color: view.app.raised; radius: 8; border.color: view.app.divider } }
            RoomCheck {
                id: voiceNotesOption
                objectName: "roomVoiceNotesCheck"
                visible: view.relay.roomOwner
                text: qsTr("Allow voice notes in room chat")
            }
            RoomCheck {
                id: groupCallsOption
                objectName: "roomGroupCallsCheck"
                visible: view.relay.roomOwner
                text: qsTr("Allow group voice calls")
            }
            Pill {
                visible: view.relay.roomOwner
                text: qsTr("Save room settings")
                emphatic: true
                Layout.fillWidth: true
                enabled: view.relay.state === "online"
                onClicked: if (view.relay.updateRoomOptions(titleField.text.trim(), descField.text.trim(),
                                                            voiceNotesOption.checked, groupCallsOption.checked))
                               options.close()
            }
            Pill {
                text: qsTr("Room administration")
                Layout.fillWidth: true
                visible: view.relay.roomAdministration && (view.relay.roomOwner || view.relay.roomModerator)
                onClicked: { options.close(); roomAdmin.open() }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 4
                Pill {
                    text: qsTr("Search chat")
                    Layout.fillWidth: true
                    onClicked: { options.close(); view.showingPeople = false; roomSearch.open() }
                }
                Pill {
                    text: qsTr("Pinned messages")
                    Layout.fillWidth: true
                    onClicked: { options.close(); view.showingPeople = false; roomPins.open() }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                Quiet { text: qsTr("Notifications"); Layout.fillWidth: true }
                NLComboBox {
                    theme: view.app
                    id: roomNotificationMode
                    objectName: "roomNotificationMode"
                    Accessible.name: qsTr("Room notification preference")
                    model: [qsTr("All messages"), qsTr("Mentions only"), qsTr("Muted")]
                    onActivated: index => view.hub.setNotificationMode(view.roomId, ["all", "mentions", "muted"][index])
                }
            }
            Flow {
                Layout.fillWidth: true
                spacing: 4
                Pill {
                    text: qsTr("Mark as read")
                    onClicked: { view.app.markChatsRead([view.roomStateKey]); options.close() }
                }
                Pill {
                    text: qsTr("Mark as unread")
                    onClicked: { view.app.flagUnread(view.roomStateKey); options.close(); view.directoryRequested() }
                }
            }
            Pill {
                text: qsTr("Received files")
                Layout.fillWidth: true
                onClicked: {
                    options.close()
                    view.app.openConversationFiles(true)
                }
            }
            Pill {
                text: qsTr("Clear chat…")
                visible: view.relay.roomMessages.length > 0
                Layout.fillWidth: true
                onClicked: {
                    confirmDelete.requestedRoom = view.roomId
                    confirmDelete.leaveAfter = false
                    options.close()
                    confirmDelete.open()
                }
            }
            Pill {
                text: qsTr("Delete chat and leave…")
                Layout.fillWidth: true
                onClicked: {
                    confirmDelete.requestedRoom = view.roomId
                    confirmDelete.leaveAfter = true
                    options.close()
                    confirmDelete.open()
                }
            }
            Pill { text: qsTr("Leave room"); Layout.fillWidth: true; onClicked: { options.close(); view.leaveRequested(view.roomId, view.roomName, false) } }
            Pill { objectName: "closeRoomOptions"; text: qsTr("Done"); Layout.fillWidth: true; onClicked: options.close() }
        }
    }
}
