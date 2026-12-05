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
    }
    property bool showingPeople: false
    property bool refreshArmed: false
    property string sendNotice: ""
    property string pendingRoomSend: ""
    property string voiceDraftRoom: ""
    property string fileDraftRoom: ""
    property string filePickerRoom: ""
    property var roomFiles: []
    readonly property int roomFileLimit: 5 * 1024 * 1024
    readonly property int roomBatchLimit: 20 * 1024 * 1024
    readonly property int roomFileCountLimit: 5
    readonly property bool canAttachRoom: visible && inRoom && !showingPeople
        && relay.state === "online" && !!relay.roomFilesSupported
    readonly property bool hasRoomFiles: fileDraftRoom === roomId && roomFiles.length > 0
    readonly property bool mayPickRoomFiles: canAttachRoom && !hasRoomFiles && !voiceDraftRoom.length
        && !attachments.fileStageBlockedByAudio() && !filePickerRoom.length && app.messageViewingAllowed
        && !options.opened && !confirmDelete.opened
    readonly property bool roomDropTarget: visible && inRoom && !showingPeople && !app.handheld
        && app.messageViewingAllowed && !options.opened && !confirmDelete.opened && !filePickerRoom.length
    readonly property bool canRecordRoomVoice: inRoom && relay.state === "online"
                                             && !!relay.roomVoiceNotes && !app.voiceBusy
                                             && !hasRoomFiles && !filePickerRoom.length
    readonly property bool hasRoomVoiceDraft: voiceDraftRoom === roomId
                                               && !!(attachments.voiceDraft && attachments.voiceDraft.kind)
    property var roomDrafts: ({})
    property string visibleDraftId: ""
    readonly property var current: roomId ? hub.roomList.find(r => r.id === roomId) || null : null
    readonly property bool inRoom: current !== null
    readonly property string roomName: current ? (current.title || current.room) : ""
    readonly property int onlinePeople: (relay.peers || []).filter(p => p.online).length
    readonly property int onlineRooms: hub.roomList.filter(r => r.state === "online").length
    readonly property int unread: hub.roomList.reduce((total, room) => total + room.unread, 0)
    signal connectRequested(string page)
    signal roomRequested(string roomId)
    signal directoryRequested()
    signal dmRequested(string peerId)
    signal avatarRequested(var peer)
    signal inviteRequested(string roomId)
    signal leaveRequested(string roomId, string roomName, bool alreadyConfirmed)
    signal profileRequested()
    onRoomIdChanged: {
        pendingRoomSend = ""
        roomCommitDeadline.stop()
        discardRoomVoice()
        discardRoomFiles()
        filePickerRoom = ""
        if (input && visibleDraftId.length) roomDrafts[visibleDraftId] = input.text
        visibleDraftId = roomId
        if (input) input.text = roomDrafts[visibleDraftId] || ""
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
    function discardRoomFiles() {
        fileDraftRoom = ""
        roomFiles = []
    }
    function chooseRoomFiles() {
        if (!mayPickRoomFiles) return
        filePickerRoom = roomId
        sendNotice = ""
        Qt.inputMethod.hide()
        roomFilePicker.open()
    }
    function stageRoomFiles(urls, destination, dropped) {
        if (!destination.length || destination !== roomId || !canAttachRoom) {
            sendNotice = relay.roomFilesSupported
                ? "Reconnect to this room before attaching files."
                : "This room’s server does not support public room attachments."
            return false
        }
        if (hasRoomFiles || voiceDraftRoom.length || attachments.fileStageBlockedByAudio()) {
            sendNotice = "Send or discard the current attachment before selecting more files."
            return false
        }
        if (!urls.length || urls.length > roomFileCountLimit) {
            sendNotice = "Choose up to 5 files at once. Nothing was attached."
            return false
        }
        const seen = new Set()
        for (const url of urls) {
            const key = String(url)
            if (seen.has(key) || (dropped && !attachments.isLocalDropFile(url))) {
                sendNotice = "Choose separate readable files, not folders or duplicates. Nothing was attached."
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
            sendNotice = "Could not queue these files. Check the room connection or try a smaller batch."
            return false
        }
        discardRoomFiles()
        sendNotice = ""
        return true
    }
    function discardRoomVoice() {
        if (!voiceDraftRoom.length) return
        voiceDraftRoom = ""
        if (attachments.playbackKey === "@draft") attachments.clearPlayback()
        attachments.cancelRecording()
        attachments.clearVoiceDraft()
    }
    function stateLabel(state) {
        if (state === "online") return "Online"
        if (state === "offline") return "Host offline"
        if (state === "retrying") return "Reconnecting"
        if (state === "rejected") return "Invite declined"
        return "Connecting"
    }
    Timer {
        id: roomCommitDeadline
        interval: 1200
        onTriggered: {
            const destination = view.pendingRoomSend
            view.pendingRoomSend = ""
            if (destination.length && destination === view.roomId)
                view.sendNotice = "Finish composing with your keyboard, then tap Send again."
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
    function finishRoomSend(destination) {
        if (!input.enabled || !inRoom || !visible || destination !== roomId || input.preeditText.length) return
        const value = input.text.trim()
        if (!value.length) return
        if (!relay.sendRoomText(value)) {
            sendNotice = "Could not send. Check the room connection or shorten the message."
            return
        }
        input.clear()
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
        hint: !view.relay.roomFilesSupported ? "This server does not support room attachments"
            : !view.canAttachRoom ? "Reconnect to attach files"
            : view.hasRoomFiles || view.voiceDraftRoom.length ? "Send or discard the current attachment first"
            : "Drop up to 5 files. They won’t send until you choose Send."
        stageFiles: urls => view.stageRoomFiles(urls, view.roomId, true)
    }
    FileDialog {
        id: roomFilePicker
        objectName: "roomFilePicker"
        title: "Choose room attachments"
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
        anchors.margins: view.app.compact ? 14 : 22
        spacing: 10

        RowLayout {
            Layout.fillWidth: true
            Pill {
                text: view.inRoom ? "Back" : "Nearby"
                visible: view.inRoom || view.app.compact
                objectName: "roomDirectoryBack"
                Accessible.name: view.inRoom ? "Back to Rooms" : "Back to the Nearby and Rooms sidebar"
                onClicked: view.inRoom ? view.directoryRequested() : view.app.goBack()
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2
                Quiet { text: view.inRoom ? (view.current.deviceHosted ? "LOCAL ROOM" : "PRIVATE INTERNET ROOM") : "LOCAL AND ONLINE"; font.letterSpacing: 1.2; Layout.fillWidth: true }
                Ink { text: view.inRoom ? view.roomName : "Your rooms"; font.pixelSize: view.app.compact ? 20 : 26; font.weight: Font.DemiBold; Layout.fillWidth: true }
            }
            Pill {
                id: inviteOrJoin
                text: view.inRoom ? "Invite" : "Join / Create"
                objectName: "roomWorkspaceInviteOrJoin"
                emphatic: true
                enabled: !view.inRoom || view.current.state !== "rejected"
                Accessible.name: view.inRoom ? "Invite to this room" : "Join or create a room"
                onClicked: view.inRoom ? view.inviteRequested(view.roomId) : view.connectRequested("main")
            }
        }

        Quiet {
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
                text: "Chat"
                emphatic: !view.showingPeople
                onClicked: view.showingPeople = false
                objectName: "roomChatTab"
            }
            Pill {
                text: "People"
                emphatic: view.showingPeople
                onClicked: view.showingPeople = true
                objectName: "roomPeopleTab"
            }
            Pill {
                text: view.voiceClient.groupActive ? "Join voice" : "Group voice"
                enabled: view.relay.state === "online" && view.relay.roomGroupCalls !== false
                         && !view.app.voiceBusy && !view.recording
                objectName: "joinRoomVoiceButton"
                onClicked: { Qt.inputMethod.hide(); view.voiceClient.joinGroup() }
            }
            Pill {
                text: "More"
                Accessible.name: "Room options"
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
                if (!view.inRoom) return directory.count === 0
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
                text: !view.inRoom ? "Join with a private invite or create a room. Joined rooms appear here." :
                    view.showingPeople ? "Nobody else is here yet. Share an invite to bring someone in." :
                    !view.relay.roomChatSupported ? (view.relay.state === "online" ? "This server doesn’t support room chat yet. You can still message people directly." : "Messages will appear when the room connects.") :
                    "Say hello to everyone in the room. Open People for a direct chat or call."
            }
        }

        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true

            ListView {
                id: directory
                objectName: "internetRoomDirectory"
                anchors.fill: parent
                visible: !view.inRoom
                model: view.hub.roomList
                spacing: 7
                clip: true
                flickableDirection: Flickable.VerticalFlick
                boundsBehavior: Flickable.DragOverBounds
                onVerticalOvershootChanged: if (dragging && verticalOvershoot < -58) view.refreshArmed = true
                onDraggingChanged: if (!dragging && view.refreshArmed) {
                    view.refreshArmed = false
                    view.hub.refreshRooms()
                }
                ScrollBar.vertical: ScrollBar {}
                delegate: Button {
                    id: roomCard
                    required property var modelData
                    width: ListView.view.width
                    height: 68
                    objectName: "internetRoomCard_" + modelData.id
                    Accessible.name: (modelData.title || modelData.room) + ", " + view.stateLabel(modelData.state)
                    Accessible.description: modelData.unread ? modelData.unread + " unread messages. Open room." : "Open room."
                    onClicked: view.roomRequested(modelData.id)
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
                            Quiet { text: view.stateLabel(roomCard.modelData.state) + (roomCard.modelData.deviceHosted ? " · Device host" : " · HTTPS relay"); Layout.fillWidth: true }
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
                model: view.relay.peers
                spacing: 6
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar {}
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
                        Accessible.name: "Open profile for " + person.modelData.name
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
                        Layout.fillWidth: true
                        text: person.modelData.name + (person.pendingSharedFile ? " · Shared Files"
                            : person.modelData.online ? " · Online" : " · Offline")
                        emphatic: person.pendingSharedFile
                        onClicked: view.dmRequested(person.modelData.id)
                    }
                }
            }

            ListView {
                id: timeline
                objectName: "roomChatTimeline"
                anchors.fill: parent
                visible: view.inRoom && !view.showingPeople
                model: roomHistoryScroll.displayedRows
                clip: true
                spacing: 7
                bottomMargin: 58
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar {}
                delegate: Item {
                    id: message
                    required property var modelData
                    width: ListView.view.width
                    height: bubble.implicitHeight
                    Rectangle {
                        id: bubble
                        implicitHeight: contents.implicitHeight + 16
                        width: Math.min(message.width, Math.max(Math.min(message.width, 120), Math.min(message.width * .87, contents.implicitWidth + 22)))
                        anchors.left: message.modelData.outgoing ? undefined : parent.left
                        anchors.right: message.modelData.outgoing ? parent.right : undefined
                        radius: 12
                        color: message.modelData.outgoing ? view.app.tone : view.app.raised
                        border.color: view.app.divider
                        ColumnLayout {
                            id: contents
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.top: parent.top
                            anchors.margins: 8
                            spacing: 3
                            Quiet {
                                text: (message.modelData.outgoing ? "You" : (message.modelData.senderName || "Room member"))
                                    + ((view.prefs.showMessageTime !== false && message.modelData.time) ? "  ·  " + message.modelData.time : "")
                                    + (message.modelData.outgoing && view.app.formattedDelivery(message.modelData, false)
                                       ? "  ·  " + view.app.formattedDelivery(message.modelData, false) : "")
                                Accessible.name: (message.modelData.outgoing ? "You" : (message.modelData.senderName || "Room member"))
                                    + (message.modelData.outgoing && view.app.formattedDelivery(message.modelData, true)
                                       ? " · " + view.app.formattedDelivery(message.modelData, true) : "")
                                Layout.fillWidth: true
                                color: view.app.accent
                            }
                            Ink {
                                text: message.modelData.kind === "voice" || message.modelData.kind === "room-voice"
                                      ? "Voice note" : message.modelData.kind === "file"
                                      ? (message.modelData.name || "Attachment") : message.modelData.text
                                Layout.fillWidth: true
                                wrapMode: Text.Wrap
                                font.pixelSize: view.prefs.chatFontSize || 15
                            }
                            RowLayout {
                                visible: message.modelData.kind === "file"
                                Layout.fillWidth: true
                                Layout.minimumWidth: visible ? 146 : 0
                                Pill {
                                    visible: !!(message.modelData.data || message.modelData.archivePath)
                                    text: "Open"
                                    onClicked: {
                                        view.sendNotice = attachments.openInViewer(message.modelData) ? ""
                                            : (attachments.statusText || "Could not open this file.")
                                    }
                                }
                                Pill {
                                    visible: !!(message.modelData.data || message.modelData.archivePath)
                                    text: "Save as…"
                                    onClicked: view.app.saveAttachment(message.modelData)
                                }
                                Pill {
                                    visible: !!message.modelData.canCancel
                                    text: "Cancel"
                                    onClicked: view.relay.cancelQueuedAttachment(message.modelData.messageId)
                                }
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
                            }
                        }
                    }
                    MessageMenuTrigger {
                        id: roomMessageMenu
                        focusColor: view.app.accent
                        anchors.fill: bubble
                        messageId: message.modelData.messageId || ""
                        onMenuRequested: (messageId, position) => view.app.openMessageMenu(true, messageId, position)
                    }
                    ChatReadTracker {
                        viewport: timeline
                        row: message
                        messageId: message.modelData.messageId || ""
                        eligible: !message.modelData.outgoing
                                  && view.app.active && !view.showingPeople
                                  && !options.opened && !confirmDelete.opened && view.app.messageViewingAllowed
                                  && !!view.relay.messageActivitySupported && view.relay.state === "online"
                        onViewed: view.relay.markMessageSeen(messageId, true)
                    }
                }
            }
            ChatHistoryScroll {
                id: roomHistoryScroll
                history: timeline
                conversation: view.roomId
                rows: view.relay.roomMessages
                base: view.app.raised
                ink: view.app.accent
                stroke: view.app.divider
                focusColor: view.app.accent
                onClicked: roomAutoscroll.stop()
            }
            ChatAutoscroll {
                id: roomAutoscroll
                history: timeline
                windowActive: view.app.active
                accent: view.app.accent
                surface: view.app.sidebar
            }
        }

        Pill {
            visible: !view.inRoom
            text: "My profile  ·  " + view.onlineRooms + (view.onlineRooms === 1 ? " room online" : " rooms online")
            Layout.fillWidth: true
            onClicked: view.profileRequested()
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
            text: "Open microphone settings"
            Layout.fillWidth: true
            onClicked: attachments.openMicrophoneSettings()
        }
        RowLayout {
            visible: view.inRoom && !view.showingPeople && (view.canRecordRoomVoice || view.voiceDraftRoom.length > 0)
            Layout.fillWidth: true
            Pill {
                text: attachments.recording ? "Stop · " + view.app.formattedDuration(attachments.recordingSeconds) : "Voice"
                Accessible.name: attachments.recording ? "Finish recording the room voice note" : "Record a room voice note"
                visible: !view.hasRoomVoiceDraft
                enabled: view.canRecordRoomVoice || attachments.recording
                onClicked: {
                    if (attachments.recording) {
                        attachments.stopRecording()
                    } else {
                        view.voiceDraftRoom = view.roomId
                        view.sendNotice = ""
                        Qt.inputMethod.hide()
                        attachments.startRecording()
                    }
                }
            }
            Pill {
                visible: view.hasRoomVoiceDraft
                text: attachments.playbackKey === "@draft" && attachments.playbackState === "playing" ? "Pause" : "Preview"
                onClicked: attachments.play(attachments.voiceDraft)
            }
            Pill {
                visible: view.voiceDraftRoom.length > 0
                text: "Discard"
                onClicked: view.discardRoomVoice()
            }
            Item { Layout.fillWidth: true }
            Pill {
                visible: view.hasRoomVoiceDraft
                text: "Send voice"
                emphatic: true
                enabled: view.canRecordRoomVoice
                onClicked: {
                    if (view.relay.sendRoomPayload(attachments.voiceDraft))
                        view.discardRoomVoice()
                    else view.sendNotice = "Could not send this voice note."
                }
            }
        }
        ColumnLayout {
            objectName: "roomFileDraft"
            visible: view.inRoom && !view.showingPeople && view.hasRoomFiles
            Layout.fillWidth: true
            spacing: 4
            Quiet {
                Layout.fillWidth: true
                elide: Text.ElideRight
                text: view.roomFiles.length === 1 ? view.roomFiles[0].name
                    : view.roomFiles.length + " files · " + view.roomFiles.map(file => file.name).join(", ")
            }
            RowLayout {
                Layout.fillWidth: true
                Pill {
                    objectName: "discardRoomFilesButton"
                    text: "Discard"
                    onClicked: { view.discardRoomFiles(); view.sendNotice = "" }
                }
                Item { Layout.fillWidth: true }
                Pill {
                    objectName: "sendRoomFilesButton"
                    text: view.roomFiles.length === 1 ? "Send file" : "Send files"
                    emphatic: true
                    enabled: view.canAttachRoom && view.hasRoomFiles
                    onClicked: view.sendRoomFiles()
                }
            }
        }
        Quiet {
            visible: view.inRoom && !view.showingPeople && view.relay.roomChatSupported
                && view.relay.state === "online" && !view.relay.roomFilesSupported
            text: "This room’s server does not yet support public attachments. You can still attach files in a direct chat."
            Layout.fillWidth: true
            wrapMode: Text.Wrap
        }
        RowLayout {
            visible: view.inRoom && !view.showingPeople && view.relay.roomChatSupported
            Layout.fillWidth: true
            Pill {
                objectName: "chooseRoomFilesButton"
                visible: !!view.relay.roomFilesSupported && !view.hasRoomFiles
                enabled: view.mayPickRoomFiles
                text: "＋ File"
                Accessible.name: "Attach up to five files to this room"
                ToolTip.visible: hovered && !view.app.handheld
                ToolTip.text: "Attach files · " + roomFileShortcut.nativeText
                onClicked: view.chooseRoomFiles()
            }
            TextField {
                id: input
                objectName: "roomMessageInput"
                Layout.fillWidth: true
                Layout.preferredHeight: 44
                leftPadding: 11
                rightPadding: 11
                placeholderText: view.relay.state === "online" ? "Message the room…" : "Waiting for connection…"
                enabled: view.relay.state === "online"
                maximumLength: 2000
                selectByMouse: true
                color: view.app.ink
                placeholderTextColor: view.app.hint
                onAccepted: if (view.prefs.sendOnEnter) view.sendText()
                onPreeditTextChanged: {
                    if (view.pendingRoomSend.length && !preeditText.length)
                        Qt.callLater(view.finishPendingRoomSend)
                }
                background: Rectangle { radius: 10; color: view.app.raised; border.color: input.activeFocus ? view.app.accent : view.app.divider }
            }
            Pill {
                text: "Send"
                emphatic: true
                objectName: "sendRoomTextButton"
                focusPolicy: view.app.handheld ? Qt.TabFocus : Qt.StrongFocus
                enabled: input.enabled && (input.text.trim().length > 0 || input.preeditText.trim().length > 0)
                onClicked: view.sendText()
            }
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
            Ink { text: confirmDelete.leaveAfter ? "Delete chat and leave?" : "Clear this room chat?"; font.pixelSize: 17; font.weight: Font.DemiBold; Layout.fillWidth: true }
            Quiet {
                text: confirmDelete.leaveAfter
                    ? "Remove this room from your list and clear its messages on this device. Other people’s copies and separately saved files are kept."
                    : "Clear messages on this device only and cancel queued sends. You’ll stay in the room. Other people’s copies and separately saved files are kept."
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            Item { Layout.fillHeight: true }
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                Pill { text: "Cancel"; onClicked: confirmDelete.close() }
                Pill {
                    text: confirmDelete.leaveAfter ? "Delete and leave" : "Clear chat"
                    emphatic: true
                    onClicked: {
                        const room = confirmDelete.requestedRoom
                        const leave = confirmDelete.leaveAfter
                        confirmDelete.close()
                        if (!view.inRoom || view.roomId !== room || (leave && !view.app.canNavigateCall())) return
                        if (attachments.playbackKey !== "@draft") attachments.clearPlayback()
                        if (!view.relay.clearRoomChat()) {
                            view.sendNotice = "Could not clear local room history."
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
            titleField.text = view.relay.roomTitle
            descField.text = view.relay.roomDescription
            voiceNotesOption.checked = !!view.relay.roomVoiceNotes
            groupCallsOption.checked = view.relay.roomGroupCalls !== false
        }
        contentItem: ColumnLayout {
            spacing: 9
            Ink { text: "Room options"; font.pixelSize: 19; Layout.fillWidth: true; font.weight: Font.Bold }
            Quiet {
                visible: view.relay.roomOwner
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: "Only the creator can change the name, description, or room voice permissions."
            }
            TextField { id: titleField; visible: view.relay.roomOwner; Layout.fillWidth: true; maximumLength: 64; placeholderText: "Display name"; color: view.app.ink; placeholderTextColor: view.app.hint; background: Rectangle { color: view.app.raised; radius: 8; border.color: view.app.divider } }
            TextField { id: descField; visible: view.relay.roomOwner; Layout.fillWidth: true; maximumLength: 250; placeholderText: "Room description"; color: view.app.ink; placeholderTextColor: view.app.hint; background: Rectangle { color: view.app.raised; radius: 8; border.color: view.app.divider } }
            RoomCheck {
                id: voiceNotesOption
                objectName: "roomVoiceNotesCheck"
                visible: view.relay.roomOwner
                text: "Allow voice notes in room chat"
            }
            RoomCheck {
                id: groupCallsOption
                objectName: "roomGroupCallsCheck"
                visible: view.relay.roomOwner
                text: "Allow group voice calls"
            }
            Pill {
                visible: view.relay.roomOwner
                text: "Save room settings"
                emphatic: true
                Layout.fillWidth: true
                enabled: view.relay.state === "online"
                onClicked: if (view.relay.updateRoomOptions(titleField.text.trim(), descField.text.trim(),
                                                            voiceNotesOption.checked, groupCallsOption.checked))
                               options.close()
            }
            Pill {
                text: "Clear chat…"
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
                text: "Delete chat and leave…"
                Layout.fillWidth: true
                onClicked: {
                    confirmDelete.requestedRoom = view.roomId
                    confirmDelete.leaveAfter = true
                    options.close()
                    confirmDelete.open()
                }
            }
            Pill { text: "Leave room"; Layout.fillWidth: true; onClicked: { options.close(); view.leaveRequested(view.roomId, view.roomName, false) } }
            Pill { objectName: "closeRoomOptions"; text: "Done"; Layout.fillWidth: true; onClicked: options.close() }
        }
    }
}
