pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import QtQml.Models
import "ThemePresets.js" as Themes

ApplicationWindow {
    id: win
    objectName: "nearlineMain"
    width: 1120
    height: 760
    readonly property bool handheld: Qt.platform.os === "android" || Qt.platform.os === "ios"
    minimumWidth: handheld ? 320 : 840
    minimumHeight: handheld ? 120 : 520
    visible: !launchInTray
    title: qsTr("Nearline Chat")

    readonly property bool compact: handheld || width < 730
    readonly property bool rtl: preferences.language === "fa"
    readonly property var wallpaperPreferences: preferences
    LayoutMirroring.enabled: rtl
    LayoutMirroring.childrenInherit: true
    readonly property bool mainNavigationAvailable: !needsProfile && (!compact || !conversationPageOpen)
        && (!compact || !mobileConversation) && !settings.opened && !localFiles.opened
        && !helpAbout.opened && !noticeSheet.opened && !nameSheet.opened
    readonly property int directFileCountLimit: 10
    readonly property bool needsProfile: lanMesh.displayName.length === 0
    property int homeTab: 0
    property string rememberedDesktopRoom: ""
    property string rememberedDesktopPeer: ""
    onHomeTabChanged: { moveHomeChatId = ""; selectingHomeChats = false; selectedHomeChats = []; if (peopleList) peopleList.cancelReorder() }
    property bool selectingHomeChats: false
    property var selectedHomeChats: []
    property string moveHomeChatId: ""
    onSelectingHomeChatsChanged: if (!selectingHomeChats) moveHomeChatId = ""
    onSelectedHomeChatsChanged: if (moveHomeChatId.length && (selectedHomeChats.length !== 1 || selectedHomeChats[0] !== "peer:" + moveHomeChatId)) moveHomeChatId = ""
    readonly property bool canStartHomeMove: homeTab === 0 && selectedHomeChats.length === 1
        && selectedHomeChats[0].startsWith("peer:") && !unifiedByPeer[selectedHomeChats[0].slice(5)]
        && !!nearbyDisplayById[selectedHomeChats[0].slice(5)]
    readonly property bool homeMoveHasDestination: {
        if (!canStartHomeMove) return false
        const source = selectedHomeChats[0].slice(5)
        const pins = preferences.conversationPins
        return sortedNearby.some(peer => peer.id !== source && pins.includes("peer:" + peer.id) === pins.includes("peer:" + source))
    }


    readonly property var pairedNearbyIds: (localPairing.devices || []).map(device => device.device_id)
    readonly property var knownLinkedIds: (localPairing.knownDevices || localPairing.devices || []).map(device => device.device_id)
    readonly property var ownNearbyDevices: (deviceCompanion.devices || [])
    readonly property var ownConversationDevices: ownNearbyDevices.filter(device =>
        device.localSessionAvailable || !!nearbyById[device.device_id])
    // Device IDs still address their individual chats and linked tools. Only
    // fold the public list on a reciprocally verified live profile claim.
    // Developer-gated grouping is only for the public Nearby chat list.
    // The full physical-peer map below remains unchanged for Device Tools.
    readonly property var unifiedGroups: lanMesh.experimentalUnifiedGroups || []
    readonly property var unifiedByPeer: {
        const result = Object.create(null)
        for (const group of unifiedGroups)
            for (const peer of group.transportPeerIds) result[peer] = group
        return result
    }
    readonly property var nearbyDisplayPeers: lanMesh.peers.filter(peer => {
        if (knownLinkedIds.includes(peer.id)) return false
        const group = unifiedByPeer[peer.id]
        return group ? group.representative === peer.id : !shownLinkedOwner(peer)
    }).map(peer => {
        const group = unifiedByPeer[peer.id]
        if (!group) return peer
        const message = group.messages.length ? group.messages[group.messages.length - 1] : ({})
        return Object.assign({}, peer, { name: group.name || peer.name, unread: group.unread,
            online: group.online, lastActivity: group.lastActivity, lastKind: message.kind || "", lastText: message.text || "" })
    })
    readonly property var nearbyDisplayById: {
        const byId = Object.create(null)
        for (const peer of nearbyDisplayPeers) byId[peer.id] = peer
        return byId
    }
    readonly property var sortedNearby: sortedChats(nearbyDisplayPeers, "peer:")
    readonly property int nearbyOnlineContactCount: lanMesh.peers.filter(peer => peer.online && !shownLinkedOwner(peer)).length
    function shownLinkedOwner(peer) {
        const ownerId = peer.linkedProfileOwner || ""
        if (!ownerId || ownerId === peer.id || pairedNearbyIds.includes(ownerId)) return ""
        const owner = nearbyById[ownerId]
        return owner && owner.online && !(owner.linkedProfileOwner || "") ? ownerId : ""
    }
    function linkedNearbyChats(ownerId) {
        return lanMesh.peers.filter(peer => !knownLinkedIds.includes(peer.id) && shownLinkedOwner(peer) === ownerId)
    }
    readonly property var nearbyById: {
        const byId = Object.create(null)
        for (const peer of lanMesh.peers) byId[peer.id] = peer
        return byId
    }
    ListModel { id: nearbyRows }
    onSortedNearbyChanged: Qt.callLater(updateNearbyRows)
    function nearbyOrdering() {
        const saved = preferences.nearbyManualOrder
        if (!saved.ids || !saved.ids.length) return sortedNearby.map(peer => peer.id)
        const visible = new Set(sortedNearby.map(peer => peer.id))
        const ids = saved.ids.filter(id => visible.has(id))
        const newIds = sortedNearby.filter(peer => !ids.includes(peer.id))
        // Promote only conversations whose actual message activity advanced.
        const advanced = sortedNearby.filter(peer => ids.includes(peer.id)
            && Number(peer.lastActivity || 0) > Number((saved.activity || {})[peer.id] || 0))
        const promoted = newIds.filter(peer => Number(peer.lastActivity || 0) > Number(saved.placedAt || 0)).concat(advanced)
            .sort((a,b) => (b.lastActivity || 0) - (a.lastActivity || 0)).map(peer => peer.id)
        const pins = preferences.conversationPins
        const ordered = promoted.concat(ids.filter(id => !promoted.includes(id)),
            newIds.filter(peer => !promoted.includes(peer.id)).map(peer => peer.id))
        // Pinned chats remain in their own section.
        return ordered.filter(id => pins.includes("peer:" + id)).concat(ordered.filter(id => !pins.includes("peer:" + id)))
    }
    function persistNearbyOrder(ids, placement) {
        const saved = preferences.nearbyManualOrder
        const activity = Object.assign({}, saved.activity || {})
        for (const peer of sortedNearby) activity[peer.id] = Number(peer.lastActivity || 0)
        // Keep unavailable entries so an offline conversation can return.
        const others = (saved.ids || []).filter(id => !ids.includes(id))
        preferences.nearbyManualOrder = {ids: ids.concat(others), activity: activity, placedAt: placement ? Date.now() : Number(saved.placedAt || 0)}
    }
    function reorderNearby(from, to) {
        if (from < 0 || to < 0 || from >= nearbyRows.count || to >= nearbyRows.count || from === to) return false
        const source = nearbyRows.get(from).nearbyPeerId
        const dest = nearbyRows.get(to).nearbyPeerId
        const pins = preferences.conversationPins
        if (pins.includes("peer:" + source) !== pins.includes("peer:" + dest)) return false
        nearbyRows.move(from, to, 1)
        return true
    }
    function beginHomeMove() {
        if (!homeMoveHasDestination || peopleList.dragId.length) return
        moveHomeChatId = selectedHomeChats[0].slice(5)
    }
    function canMoveHomeChatTo(id) {
        if (!moveHomeChatId.length || id === moveHomeChatId || !nearbyDisplayById[id]) return false
        const pins = preferences.conversationPins
        return pins.includes("peer:" + moveHomeChatId) === pins.includes("peer:" + id)
    }
    function moveHomeChatTo(id) {
        if (!canMoveHomeChatTo(id)) return false
        let from = -1, to = -1
        for (let i=0; i<nearbyRows.count; ++i) {
            const rowId = nearbyRows.get(i).nearbyPeerId
            if (rowId === moveHomeChatId) from = i
            if (rowId === id) to = i
        }
        if (!reorderNearby(from,to)) return false
        moveHomeChatId = ""
        saveNearbyRows()
        updateNearbyRows()
        return true
    }
    function saveNearbyRows() {
        let ids = []
        for (let i=0; i<nearbyRows.count; ++i) ids.push(nearbyRows.get(i).nearbyPeerId)
        persistNearbyOrder(ids, true)
        const pins = preferences.conversationPins.slice()
        const ordered = ids.map(id => "peer:" + id).filter(key => pins.includes(key))
        let next = 0
        preferences.conversationPins = pins.map(key => ordered.includes(key) ? ordered[next++] : key)
    }
    function updateNearbyRows() {
        if (!peopleList || peopleList.dragId.length) return
        const order = nearbyOrdering()
        // Only change the model for membership or ordering. Replacing the
        // array model on every heartbeat recreates delegates and reloads avatars.
        const wanted = new Set(order)
        for (let i = nearbyRows.count - 1; i >= 0; --i) {
            if (!wanted.has(nearbyRows.get(i).nearbyPeerId)) nearbyRows.remove(i)
        }
        for (let i = 0; i < order.length; ++i) {
            const id = order[i]
            let current = i
            while (current < nearbyRows.count && nearbyRows.get(current).nearbyPeerId !== id) ++current
            if (current === nearbyRows.count) nearbyRows.insert(i, {nearbyPeerId: id})
            else if (current !== i) nearbyRows.move(current, i, 1)
        }
        if (preferences.nearbyManualOrder.ids && preferences.nearbyManualOrder.ids.length) persistNearbyOrder(order)
    }
    readonly property var sortedRooms: sortedChats(rooms.roomList, "room:")
    function sortedChats(rows, kind) {
        const pins = preferences.conversationPins
        const conversations = (rows || []).slice()
        return conversations.sort((a, b) => {
            const ai = pins.indexOf(kind + a.id), bi = pins.indexOf(kind + b.id)
            if (ai >= 0 || bi >= 0) return (ai < 0 ? pins.length : ai) - (bi < 0 ? pins.length : bi)
            return (b.lastActivity || 0) - (a.lastActivity || 0)
        })
    }
    function previewChat(item) {
        if (item.lastKind === "voice") return qsTr("Voice message")
        if (item.lastKind === "file") return item.lastText || qsTr("File")
        return (item.lastText || "").replace(/\s+/g, " ").trim()
    }
    function chatState(key) { return preferences.conversationState[key] || ({}) }
    function previewConversation(item, key) {
        const draft = chatState(key).draft || ""
        return draft.length ? qsTr("Draft: %1").arg(draft.replace(/\s+/g, " ").trim()) : previewChat(item)
    }
    function markChatsRead(keys) {
        for (const key of keys) {
            let ok = false
            if (key.startsWith("peer:")) {
                const group = unifiedByPeer[key.slice(5)]
                if (group) {
                    for (const row of group.messages)
                        if (row.homeUnread) lanMesh.readExperimentalUnified(group.conversationId, row.sourceRecordKey)
                } else ok = lanMesh.markChatRead(key.slice(5))
            }
            else if (key.startsWith("roomPeer:")) {
                const parts = key.split(":")
                if (parts.length === 3) ok = rooms.markChatRead(parts[1], parts[2])
            } else if (key.startsWith("room:")) ok = rooms.markChatRead(key.slice(5), "@room")
            else if (key.startsWith("account:")) ok = accountClient.markRead(key.slice(8))
            if (ok) preferences.setConversationFlag(key, "unread", false)
        }
    }
    function markAllConversationsRead() {
        for (const item of lanMesh.peers)
            if (!pairedNearbyIds.includes(item.id) && !unifiedByPeer[item.id]) lanMesh.markChatRead(item.id)
        for (const group of unifiedGroups)
            for (const row of group.messages)
                if (row.homeUnread) lanMesh.readExperimentalUnified(group.conversationId, row.sourceRecordKey)
        rooms.markAllChatsRead()
        if (accountClient.authenticated) accountClient.markAllChatsRead()
        for (const key of Object.keys(preferences.conversationState))
            preferences.setConversationFlag(key, "unread", false)
    }
    function flagUnread(key) {
        if (key.length) preferences.setConversationFlag(key, "unread", true)
    }
    function enterConversationState(key) {
        if (key.length && chatState(key).unread) preferences.setConversationFlag(key, "unread", false)
    }
    function toggleMute(key) {
        preferences.setConversationFlag(key, "muted", !chatState(key).muted)
    }
    function chooseHomeChat(key) {
        const chosen = selectedHomeChats.slice()
        const index = chosen.indexOf(key)
        if (index < 0) chosen.push(key)
        else chosen.splice(index, 1)
        selectedHomeChats = chosen
    }
    function setChatPins(keys, makePinned) {
        const pins = preferences.conversationPins.slice()
        for (const key of keys) {
            const index = pins.indexOf(key)
            if (makePinned && index < 0) pins.push(key)
            if (!makePinned && index >= 0) pins.splice(index, 1)
        }
        preferences.conversationPins = pins
    }
    function saveSelectedPins(makePinned) {
        setChatPins(selectedHomeChats, makePinned)
        selectedHomeChats = []
    }
    function moveChatPin(key, visible, direction) {
        const pins = preferences.conversationPins.slice()
        const index = pins.indexOf(key)
        if (index < 0) return
        const step = direction < 0 ? -1 : 1
        for (let next = index + step; next >= 0 && next < pins.length; next += step) {
            if (visible.indexOf(pins[next]) < 0) continue
            pins[index] = pins[next]
            pins[next] = key
            preferences.conversationPins = pins
            return
        }
    }
    function moveSelectedPin(direction) {
        if (selectedHomeChats.length !== 1) return
        const visible = (homeTab === 0 ? sortedNearby : sortedRooms).map(item =>
            (homeTab === 0 ? "peer:" : "room:") + item.id)
        moveChatPin(selectedHomeChats[0], visible, direction)
    }
    property bool internetMode: false
    property string openRoomId: ""
    property bool internetDirect: false
    readonly property bool roomWorkspaceVisible: internetMode && !internetDirect
    readonly property bool conversationPageOpen: roomWorkspaceVisible ? !!openRoomId.length
        : ((compact ? mobileConversation : selected) || internetDirect)
    readonly property bool sidebarVisible: !compact || (!roomWorkspaceVisible && !mobileConversation)
    property var forwardLocations: []
    property bool replayingNavigation: false
    property string myDevicesChat: ""
    readonly property bool navigationAvailable: !nameSheet.opened && !inviteSheet.opened
        && !noticeSheet.opened && !leaveRoomSheet.opened && !deleteChatSheet.opened
        && !peerProfileSheet.opened && !roomQrScanner.opened && !helpAbout.opened && !messageReaction.opened
    readonly property bool canGoBack: navigationAvailable
        && (settings.opened || mainNavigation.visible || deviceConnections.opened || roomWorkspace.mentionsOpen
            || privateTasks.opened || deviceSchedules.opened || linkedScheduleSheet.opened
            || localPairingSheet.opened || internetMode || mobileConversation || selected)
    readonly property bool canGoForward: !handheld && navigationAvailable && !mainNavigation.visible
        && !settings.opened && !deviceConnections.opened && forwardLocations.length > 0
    onOpenRoomIdChanged: rooms.setViewedRoom(internetMode ? openRoomId : "")
    onActiveRoomChanged: {
        if (openRoomId.length && (!activeRoom || activeRoom.id !== openRoomId))
            openRoomId = ""
    }
    property bool lanPaused: false
    onLanPausedChanged: lanMesh.active = !lanPaused && !needsProfile
    readonly property bool nearbyRefreshing: nearbyRefreshFeedback.running
    function requestNearbyRefresh(resume) {
        if (needsProfile || nearbyRefreshing || (lanPaused && !resume)) return
        if (lanPaused) lanPaused = false
        // Discovery is asynchronous: this gives short feedback while nearby
        // devices answer, rather than claiming the scan has already finished.
        nearbyRefreshFeedback.restart()
        lanMesh.refresh()
    }
    Timer { id: nearbyRefreshFeedback; interval: 1100 }
    readonly property var relay: rooms.active
    readonly property var mesh: internetMode ? relay : lanMesh
    readonly property var activeRoom: rooms.roomList.find(room => room.active) || null
    readonly property string roomTitle: activeRoom ? activeRoom.room : qsTr("Rooms")
    readonly property int roomUnread: rooms.roomList.reduce((total, room) => total + room.unread, 0)
    readonly property string roomDraftKey: internetMode ? (activeRoom ? activeRoom.id : "internet") : "nearby"
    readonly property string conversationKey: activePeerId ? roomDraftKey + ":" + activePeerId : ""
    readonly property string directChatStateKey: !activePeerId ? ""
        : internetMode ? "roomPeer:" + roomDraftKey + ":" + activePeerId : "peer:" + activePeerId
    readonly property bool voiceBusy: voice.state === "incoming" || voice.state === "outgoing" || voice.state === "active"
    property string callNavigationNotice: ""
    onRoomDraftKeyChanged: scheduleConversationContext()
    onVoiceBusyChanged: if (!voiceBusy) callNavigationNotice = ""
    readonly property bool relayReady: relay.state === "online"
    readonly property bool relayBusy: relay.state === "connecting" || relay.state === "retrying"
    readonly property string relayLabel: relayReady ? qsTr("Connected") : relay.state === "offline" ? qsTr("Host offline") : relayBusy ? qsTr("Connecting…") :
                                          relay.state === "rejected" ? qsTr("Connection declined") : qsTr("Not connected")
    // adjustResize is primary. If a keyboard overlaps an unresized Qt window, compensate
    // only for the actual intersection in window coordinates, not its full height.
    readonly property real keyboardLift: Qt.platform.os === "android" && Qt.inputMethod.visible
        ? keyboardOverlap(Qt.inputMethod.keyboardRectangle, win.contentItem.height) : 0
    function keyboardOverlap(rect, windowHeight) {
        if (rect.height <= 0 || rect.width <= 0 || rect.y <= 0) return 0
        return Math.max(0, Math.min(rect.height, windowHeight - rect.y))
    }
    readonly property bool typingOnPhone: Qt.platform.os === "android" && Qt.inputMethod.visible
    readonly property var themePreset: Themes.presets[preferences.themeMode] || null
    readonly property bool dark: !Themes.isLight(preferences.themeMode)
    readonly property bool hacker: preferences.themeMode === "hacker"
    readonly property string choice: preferences.paletteName
    readonly property color accent: themePreset ? Themes.accent(themePreset, choice, dark) : hacker
        ? (choice === "ember" ? "#ffb46f" : choice === "iris" ? "#cbb0ff" : "#00ff00")
        : dark ? (choice === "ember" ? "#ffc298" : choice === "iris" ? "#d6c1ff" : "#a8e7c1")
               : (choice === "ember" ? "#8c431f" : choice === "iris" ? "#62439e" : "#206443")
    readonly property color accentInk: themePreset ? Themes.accentInk(themePreset, choice, dark) : hacker ? "#000000"
        : dark ? (choice === "ember" ? "#382016" : choice === "iris" ? "#261a39" : "#152c22")
               : "#ffffff"
    readonly property color tone: themePreset ? themePreset.tone : hacker
        ? (choice === "ember" ? "#312213" : choice === "iris" ? "#252038" : "#0b280d")
        : dark ? (choice === "ember" ? "#382620" : choice === "iris" ? "#30263d" : "#21362d")
               : (choice === "ember" ? "#f5e1d5" : choice === "iris" ? "#eee4f9" : "#dcefe1")
    readonly property color canvas: themePreset ? themePreset.canvas : hacker ? "#000000" : dark ? "#111917" : "#f7f5ee"
    readonly property color sidebar: themePreset ? themePreset.sidebar : hacker ? "#010f00" : dark ? "#18221e" : "#fbfaf5"
    readonly property color raised: themePreset ? themePreset.raised : hacker ? "#091b0a" : dark ? "#202d27" : "#ffffff"
    readonly property color divider: themePreset ? themePreset.divider : hacker ? "#28542b" : dark ? "#36453d" : "#d7dcd3"
    readonly property color ink: themePreset ? themePreset.ink : hacker ? "#ebffeb" : dark ? "#f0f3e9" : "#1d2b24"
    readonly property color hint: themePreset ? themePreset.hint : hacker ? "#9dc39f" : dark ? "#adbbb1" : "#536259"
    readonly property color offlineDot: dark ? "#9ba9a1" : "#697970"
    readonly property string activePeerId: mesh.selectedPeerId || ""
    readonly property bool selected: activePeerId.length > 0
    readonly property var activeUnifiedGroup: !internetMode && !myDevicesChat.length
        ? (unifiedByPeer[activePeerId] || null) : null
    readonly property var peerData: mesh.peers
    readonly property var messageData: mesh.messages
    readonly property bool selectedOnline: {
        const people = peerData || []
        for (let i = 0; i < people.length; ++i)
            if (people[i].id === win.activePeerId) return !!people[i].online
        return false
    }

    readonly property bool someoneNearby: {
        const people = peerData || []
        for (let i = 0; i < people.length; ++i)
            if (people[i].online) return true
        return false
    }
    property bool mobileConversation: false
    property string composerNotice: ""
    onComposerNoticeChanged: if (composerNotice.length) composerNoticeExpiry.restart(); else composerNoticeExpiry.stop()
    Timer { id: composerNoticeExpiry; interval: 6000; onTriggered: composerNotice = "" }
    property var fileBatch: []
    readonly property int fileBatchCount: fileBatch.length
    readonly property var fileDraft: fileBatch.length ? fileBatch[0] : null
    property string filePickFor: ""
    property string attachmentOwner: ""
    property string pendingVoiceSend: ""
    readonly property bool ownsDirectAttachment: !!attachmentOwner.length && attachmentOwner === conversationKey
    readonly property bool voicePreviewActive: attachments.playbackKey === "@draft"
    readonly property color discardInk: dark ? "#ff9d91" : "#a12527"
    property var savePayload: null
    readonly property var activeAttachment: fileDraft ||
          ((attachments.voiceDraft && attachments.voiceDraft.kind) ? attachments.voiceDraft : null)
    readonly property bool canAttach: selected
    readonly property var headerPeer: (peerData || []).find(p => p.id === activePeerId) || null
    readonly property string nearbyHeaderPhotoKey: !internetMode && headerPeer && headerPeer.hasPhoto
        ? activePeerId : ""
    readonly property url nearbyHeaderPhoto: nearbyHeaderPhotoKey.length && headerPeer.photo ? headerPeer.photo : ""
    // A room may accept messages for a known member even while its roster is
    // briefly stale. Nearby offline text uses the local outbox instead.
    readonly property bool messageViewingAllowed: !settings.opened && !noticeSheet.opened
        && !peerProfileSheet.opened && !inviteSheet.opened && !localFiles.opened
        && !helpAbout.opened && !nameSheet.opened && !leaveRoomSheet.opened && !deleteChatSheet.opened
        && !conversationFiles.opened && !incomingShare.opened && !savePayload && !accountSheet.opened
        && !roomQrScanner.opened && !mainNavigation.opened && !deviceConnections.opened
        && !directSelection.confirming && !(roomWorkspace.messageSelection && roomWorkspace.messageSelection.confirming)
    readonly property bool directFileDropTarget: !handheld && selected && !roomWorkspaceVisible
        && messageViewingAllowed && !messageReaction.opened && !saveFileDialog.visible && !filePickFor
    readonly property bool canSendText: selected && (!internetMode || relayReady)
    onKeyboardLiftChanged: ensureSettingVisible()
    onHeightChanged: if (typingOnPhone) ensureSettingVisible()
    onActivePeerIdChanged: scheduleConversationContext()
    onInternetModeChanged: scheduleConversationContext()
    function scheduleConversationContext() {
        Qt.callLater(updateConversationContext)
    }
    function updateConversationContext() {
        mobileConversation = activePeerId.length > 0
        if (composer && draftPeer !== directChatStateKey) {
            attachments.clearPlayback()
            directAutoscroll.stop()
            restoreDraft()
        }
        if (attachmentOwner && attachmentOwner !== conversationKey) clearAttachment()
    }
    Component.onCompleted: {
        updateNearbyRows()
        if (needsProfile) {
            lanMesh.active = false
            openName(true)
        } else {
            rooms.setDisplayName(lanMesh.displayName)
            checkPendingInvite()
        }
        if (activePeerId) {
            mobileConversation = true
            restoreDraft()
        }
    }
    property bool windowsStartupPromptShown: false
    Dialog {
        id: windowsStartupPrompt
        title: qsTr("Receive messages after you sign in?")
        modal: true
        anchors.centerIn: parent
        standardButtons: Dialog.Yes | Dialog.No
        palette.window: win.raised
        palette.windowText: win.ink
        palette.text: win.ink
        palette.button: win.sidebar
        palette.buttonText: win.ink
        background: Rectangle { radius: 11; color: win.raised; border.color: win.divider }
        Label {
            width: Math.min(290, win.width - 80)
            wrapMode: Text.WordWrap
            color: win.ink
            text: qsTr("Nearline can start in the system tray when you sign in to Windows. You can change this later in Alerts settings.")
        }
        onAccepted: notices.setWindowsStartAtSignIn(true)
        onRejected: notices.setWindowsStartAtSignIn(false)
    }
    Timer {
        interval: 650
        running: Qt.platform.os === "windows" && canHostInTray && win.active && !win.needsProfile
                 && !nameSheet.visible && !notices.windowsStartupChoiceMade && !win.windowsStartupPromptShown
        onTriggered: {
            win.windowsStartupPromptShown = true
            windowsStartupPrompt.open()
        }
    }
    onClosing: function(event) {
        if (Qt.platform.os === "android" && mainNavigation.visible) {
            event.accepted = false
            mainNavigation.close()
            return
        }
        if (canHostInTray && (deviceHost.active || (notices.backgroundDelivery && !win.needsProfile)
                || deviceCompanion.playbackState !== "idle" || deviceCompanion.microphoneState !== "idle")) {
            event.accepted = false
            hide()
            return
        }
        if (Qt.platform.os === "android" && (compact || settings.opened || deviceConnections.opened) && canGoBack) {
            event.accepted = false
            goBack()
        } else if (Qt.platform.os === "android"
                && ((notices.backgroundDelivery && !win.needsProfile) || deviceCompanion.playbackState === "audioListening")
                && notices.moveAppToBackground(deviceCompanion.playbackState === "audioListening")) {
            event.accepted = false
        }
    }
    property string draftPeer: ""
    property bool restoringDraft: false
    color: canvas
    font.family: win.hacker ? (Qt.platform.os === "windows" ? "Consolas" : "monospace") : Qt.platform.os === "windows" ? "Segoe UI" : Qt.platform.os === "android" ? "Roboto" : "DejaVu Sans"

    function showPeerProfile(peer, nearby) {
        if (!peer || !peer.id) return
        peerProfileSheet.nearby = nearby === undefined ? !win.internetMode : nearby
        peerProfileSheet.peerDetails = peer
        peerProfileSheet.photoSource = peer.photo || ""
        peerProfileSheet.loading = peerProfileSheet.nearby && peer.online && !!peer.hasPhoto && !String(peer.photo || "").length
        peerProfileSheet.open()
        if (peerProfileSheet.loading) lanMesh.requestProfilePhoto(peer.id)
    }
    Timer {
        interval: 450
        repeat: true
        running: Qt.platform.os === "android" && Qt.application.state === Qt.ApplicationActive
                 && !win.needsProfile
        onTriggered: {
            if (typeof notices.takeOpenedCallRoom !== "function") return
            const roomId = notices.takeOpenedCallRoom()
            if (!roomId || !rooms.roomList.some(room => room.id === roomId)) return
            if (win.voiceBusy && (!win.activeRoom || roomId !== win.activeRoom.id)) return
            win.switchRoom(roomId)
        }
    }
    Connections {
        target: lanMesh
        function onProfilePhotoReady(peerId, photo) {
            if (peerProfileSheet.opened && peerProfileSheet.peerDetails.id === peerId) {
                peerProfileSheet.photoSource = photo
                peerProfileSheet.loading = false
            }
        }
        function onPeersChanged() {
            if (!peerProfileSheet.opened || !peerProfileSheet.nearby) return
            const current = lanMesh.peers.find(p => p.id === peerProfileSheet.peerDetails.id)
            if (current) {
                peerProfileSheet.peerDetails = current
                peerProfileSheet.photoSource = current.photo || ""
                if (!current.online || !current.hasPhoto || String(current.photo || "").length)
                    peerProfileSheet.loading = false
            } else {
                const previous = peerProfileSheet.peerDetails
                peerProfileSheet.peerDetails = {id: previous.id, name: previous.name,
                    deviceType: previous.deviceType || "", online: false, lanAddress: "",
                    appVersion: previous.appVersion, lastSeenMs: previous.lastSeenMs,
                    connectionStatus: win.lanPaused ? "paused" : "offline"}
                peerProfileSheet.loading = false
            }
        }
    }

    Connections {
        target: win.relay
        function onPeersChanged() {
            if (!peerProfileSheet.opened || peerProfileSheet.nearby || !win.relay) return
            const current = win.relay.peers.find(p => p.id === peerProfileSheet.peerDetails.id)
            if (!current) return
            peerProfileSheet.peerDetails = current
            peerProfileSheet.photoSource = current.photo || ""
        }
    }

    function nearbyStatus(code) {
        switch (code) {
        case "direct": return qsTr("Direct connection")
        case "checking": return qsTr("Checking connection")
        case "unreachable": return qsTr("Direct connection unavailable")
        case "no-ack": return qsTr("Delivery not confirmed")
        case "identity-changed": return qsTr("Device could not be verified. Connection blocked.")
        case "upgrade-required": return qsTr("Other device must update Nearline")
        case "paused": return qsTr("Discovery paused")
        case "nearby": return qsTr("Nearby")
        default: return qsTr("Offline")
        }
    }

    function observedNearbyDuration(milliseconds) {
        if (milliseconds < 0) return qsTr("Not currently online")
        const minutes = Math.floor(milliseconds / 60000)
        if (!minutes) return qsTr("Less than a minute")
        const hours = Math.floor(minutes / 60)
        if (!hours) return qsTr("%n min", "", minutes)
        if (!(minutes % 60)) return qsTr("%n h", "", hours)
        return qsTr("%1 h %2 min").arg(hours).arg(minutes % 60)
    }

    function initials(name) {
        const chunks = (name || "?").trim().split(/\s+/)
        if (!chunks[0]) return "?"
        return (Array.from(chunks[0])[0] + (chunks.length > 1 ? Array.from(chunks[chunks.length - 1])[0] : "")).toUpperCase()
    }
    function canNavigateCall() {
        if (!voiceBusy) return true
        callNavigationNotice = qsTr("End or decline the current call before switching networks or rooms.")
        if (settings.opened) settings.close()
        if (noticeSheet.opened) noticeSheet.close()
        return false
    }
    function selectHomeTab(index) {
        if (index < 0 || index > 1) return false
        if (compact) { homeTab = index; return true }
        const wantsRooms = index === 1
        if (internetMode === wantsRooms) { homeTab = index; return true }
        if (!canNavigateCall()) return false
        if (internetMode) rememberedDesktopRoom = openRoomId
        else rememberedDesktopPeer = activePeerId
        if (!chooseNetwork(wantsRooms)) return false
        if (wantsRooms && rememberedDesktopRoom
                && rooms.roomList.some(room => room.id === rememberedDesktopRoom))
            return switchRoom(rememberedDesktopRoom)
        if (!wantsRooms && rememberedDesktopPeer
                && lanMesh.peers.some(peer => peer.id === rememberedDesktopPeer))
            enterPeer(rememberedDesktopPeer)
        return true
    }
    function chooseNetwork(useInternet) {
        if (internetMode === useInternet) {
            if (!compact) homeTab = useInternet ? 1 : 0
            return true
        }
        if (!canNavigateCall()) return false
        clearForwardNavigation()
        stash()
        clearAttachment()
        Qt.inputMethod.hide()
        internetMode = useInternet
        if (!compact) homeTab = useInternet ? 1 : 0
        internetDirect = false
        mobileConversation = false
        if (!useInternet) lanMesh.selectPeer("")
        openRoomId = ""
        rooms.setViewedRoom("")
        return true
    }
    function openScheduledPage(action) {
        if (!canNavigateCall() || settings.opened || deviceConnections.opened || win.needsProfile)
            return false
        if (mainNavigation.visible) mainNavigation.close()
        if (deviceSchedules.opened) deviceSchedules.close()
        if (linkedScheduleSheet.opened) linkedScheduleSheet.close()
        if (action === "todo") { privateTasks.open(); return true }
        if (action === "downloads") { localFiles.openDownloads(); return true }
        if (action.startsWith("room:")) {
            const id = action.slice(5)
            return rooms.roomList.some(room => room.id === id) && switchRoom(id)
        }
        if (action.startsWith("chat:")) {
            const id = action.slice(5)
            if (!lanMesh.peers.some(peer => peer.id === id) || !chooseNetwork(false)) return false
            enterNearby(id)
            return true
        }
        if (action.startsWith("task:")) {
            return privateTasks.openScheduledTask(action.slice(5))
        }
        if (action === "rooms") return openRooms()
        if (action !== "nearby" || !chooseNetwork(false)) return false
        mobileConversation = false
        homeTab = 0
        return true
    }
    function openRooms() {
        return chooseNetwork(true) && showRoomDirectory()
    }
    function openRoomConnection(page) {
        if (!canNavigateCall()) return
        settings.openRoomConnection(page)
    }
    function navigationLocation() {
        return {internet: internetMode, direct: !internetMode || internetDirect, peer: activePeerId,
                room: openRoomId, tab: homeTab}
    }
    function clearForwardNavigation() {
        if (!replayingNavigation && forwardLocations.length) forwardLocations = []
    }
    function goBack() {
        if (!canGoBack) return false
        if (settings.opened) { settings.navigateBack(); return true }
        if (mainNavigation.visible) {
            mainNavigation.close()
            return true
        }
        if (linkedScheduleSheet.opened) { linkedScheduleSheet.close(); return true }
        if (deviceSchedules.opened) { deviceSchedules.close(); return true }
        if (privateTasks.opened) { privateTasks.close(); return true }
        if (localPairingSheet.opened) { localPairingSheet.back(); return true }
        if (roomWorkspace.mentionsOpen) { roomWorkspace.closeMentions(); return true }
        if (deviceConnections.opened) {
            deviceConnections.back()
            return true
        }
        const previous = navigationLocation()
        replayingNavigation = true
        try {
            if (internetDirect) {
                leaveConversation()
            } else if (internetMode) {
                if (!(openRoomId.length ? showRoomDirectory() : chooseNetwork(false))) return false
            } else {
                const returnToMyDevices = myDevicesChat.length > 0 && activePeerId === myDevicesChat
                leaveConversation()
                if (returnToMyDevices) localPairingSheet.open()
            }
        } finally {
            replayingNavigation = false
        }
        if (!handheld) forwardLocations = forwardLocations.concat(previous)

        return true
    }
    function goForward() {
        if (!canGoForward || !canNavigateCall()) return false
        const destination = forwardLocations[forwardLocations.length - 1]
        forwardLocations = forwardLocations.slice(0, -1)
        replayingNavigation = true
        try {
            localPairingSheet.close()
            if (destination.internet && destination.room) {
                if (!switchRoom(destination.room)) return false
                if (destination.direct && destination.peer) enterPeer(destination.peer)
            } else if (destination.internet) {
                if (!openRooms()) return false
            } else if (chooseNetwork(false)) {
                homeTab = compact ? destination.tab : 0
                if (destination.peer) enterPeer(destination.peer)
            } else return false
            return true
        } finally {
            replayingNavigation = false
        }
    }
    function enterNearby(peerId) {
        if (accountSheet.docked && accountSheet.opened) accountSheet.close()
        if (chooseNetwork(false)) enterPeer(peerId)
    }
    function switchRoom(roomId) {
        clearForwardNavigation()
        if (accountSheet.docked && accountSheet.opened) accountSheet.close()
        if (!(activeRoom && roomId === activeRoom.id && internetMode)) {
            if (!canNavigateCall()) return false
            stash()
            clearAttachment()
            if (!rooms.activate(roomId) || !chooseNetwork(true)) return false
        }
        internetDirect = false
        mobileConversation = false
        openRoomId = roomId
        if (!compact) rememberedDesktopRoom = roomId
        enterConversationState("room:" + roomId)
        rooms.setViewedRoom(roomId)
        Qt.inputMethod.hide()
        return true
    }
    function showRoomDirectory() {
        if (!canNavigateCall()) return false
        stash()
        clearAttachment()
        internetDirect = false
        mobileConversation = false
        openRoomId = ""
        rooms.setViewedRoom("")
        Qt.inputMethod.hide()
        return true
    }
    function createSettingsRoom(address) {
        if (!canNavigateCall() || !chooseNetwork(true)) return false
        Qt.inputMethod.hide()
        return rooms.create(address, lanMesh.displayName)
    }
    function requestLeave(roomId, roomName) {
        if (activeRoom && roomId === activeRoom.id && !canNavigateCall()) return
        leaveRoomSheet.roomId = roomId
        leaveRoomSheet.roomName = roomName
        leaveRoomSheet.open()
    }
    function leaveRoom(roomId) {
        const roomPrefix = "roomPeer:" + roomId + ":"
        for (const key of Object.keys(preferences.conversationState)) {
            if (key !== "room:" + roomId && !key.startsWith(roomPrefix)) continue
            preferences.saveConversationDraft(key, "")
            preferences.setConversationFlag(key, "unread", false)
        }
        if (draftPeer.startsWith(roomPrefix)) draftPeer = ""
        clearAttachment()
        rooms.leave(roomId)
    }
    function openNotices() {
        Qt.inputMethod.hide()
        noticeSheet.open()
    }
    function joinSettingsRoom(address, room, key) {
        if (!canNavigateCall()) return false
        stash()
        return invites.validDeviceHostAddress(address)
            ? rooms.joinLocalVerified(address, room, key, lanMesh.displayName)
            : rooms.join(address, room, key, lanMesh.displayName)
    }
    function finishSettingsJoin() {
        if (!chooseNetwork(true)) return false
        const destination = rooms.roomList.find(room => room.active)
        return destination ? switchRoom(destination.id) : true
    }
    function showSettings(page) {
        settings.openCategory(page === 0 ? -1 : page)
    }
    function ensureSettingVisible() {
        if (settings) settings.ensureFieldVisible()
    }

    function enterPeer(peerId) {
        myDevicesChat = ""
        clearForwardNavigation()
        if (accountSheet.docked && accountSheet.opened) accountSheet.close()
        stash()
        mesh.selectPeer(peerId)
        if (internetMode && activePeerId === peerId) internetDirect = true
        if ((internetMode || compact) && activePeerId === peerId) {
            mobileConversation = true
            Qt.inputMethod.hide()
        }
    }
    function leaveConversation() {
        myDevicesChat = ""
        stash()
        mobileConversation = false
        internetDirect = false
        mesh.selectPeer("")
        Qt.inputMethod.hide()
    }
    function stash() {
        if (!restoringDraft && draftPeer && composer) preferences.saveConversationDraft(draftPeer, composer.text)
    }
    property string pendingComposerSend: ""
    Timer {
        id: composerCommitDeadline
        interval: 1200
        onTriggered: {
            const destination = win.pendingComposerSend
            win.pendingComposerSend = ""
            if (destination.length && destination === win.conversationKey)
                win.composerNotice = qsTr("Finish composing with your keyboard, then tap Send again.")
        }
    }
    function restoreDraft() {
        pendingComposerSend = ""
        composerCommitDeadline.stop()
        stash()
        restoringDraft = true
        draftPeer = directChatStateKey
        composer.text = chatState(draftPeer).draft || ""
        restoringDraft = false
        enterConversationState(draftPeer)
        composerNotice = ""
    }
    function sendCurrent() {
        if (!canSendText) return
        if (!composer.preeditText.length) {
            if (pendingComposerSend.length) finishPendingComposer()
            else finishSend(conversationKey)
            return
        }
        // Some Android keyboards commit asynchronously. Wait for the end of
        // preedit and never send just the already committed prefix.
        pendingComposerSend = conversationKey
        composerCommitDeadline.restart()
        Qt.inputMethod.commit()
        if (!composer.preeditText.length) Qt.callLater(win.finishPendingComposer)
    }
    function finishPendingComposer() {
        if (!pendingComposerSend.length || composer.preeditText.length) return
        const destination = pendingComposerSend
        pendingComposerSend = ""
        composerCommitDeadline.stop()
        finishSend(destination)
    }
    property string replyDraftContext: ""
    property var replyDraftMessage: null
    readonly property var activeReplyDraft: replyDraftContext === conversationKey ? replyDraftMessage : null
    function chooseDirectReply(row) {
        replyDraftContext = conversationKey
        replyDraftMessage = row
        if (composer.enabled) composer.forceActiveFocus()
    }
    function clearDirectReply() {
        replyDraftContext = ""
        replyDraftMessage = null
    }
    function finishSend(destination) {
        if (!canSendText || destination !== conversationKey || composer.preeditText.length) return
        const text = composer.text.trim()
        if (!text.length) return
        const sent = activeReplyDraft ? mesh.sendReply(text, activeReplyDraft.messageId) : mesh.send(text)
        if (sent) {
            clearDirectReply()
            restoringDraft = true
            directEditing.clearSent()
            preferences.saveConversationDraft(directChatStateKey, "")
            restoringDraft = false
            composerNotice = ""
        } else {
            composerNotice = mesh.statusText || qsTr("This message could not be sent.")
        }
    }
    function openNearbySharedFiles(id, name) { localFiles.openNearby(id, name) }
    function openMySharedFiles() { localFiles.openOwn() }
    function openLocalDownloads() { localFiles.openDownloads() }
    readonly property bool nativeFileChooser: Qt.platform.os === "windows" || Qt.platform.os === "android"
    function clearAttachment() {
        pendingVoiceSend = ""
        fileBatch = []
        filePickFor = ""
        attachmentOwner = ""
        if (attachments.playbackKey === "@draft") attachments.clearPlayback()
        attachments.cancelRecording()
        attachments.clearVoiceDraft()
    }
    function chooseFile() {
        if (!canAttach || attachments.fileStageBlockedByAudio() || activeAttachment || filePickFor) return
        filePickFor = conversationKey
        composerNotice = ""
        Qt.inputMethod.hide()
        if (Qt.platform.os === "android") {
            if (!attachments.chooseChatFiles()) {
                filePickFor = ""
                composerNotice = qsTr("Could not open the file picker.")
            }
        } else {
            openFileDialog.open()
        }
    }
    function acceptChatFiles(urls, error) {
        if (!filePickFor.length) return
        const destination = filePickFor
        filePickFor = ""
        if (error) composerNotice = error
        else if (urls.length) stageAttachmentFiles(urls, destination, false)
    }
    function pasteComposerPhoto() {
        const payload = attachments.prepareClipboardPhoto(4 * 1024 * 1024)
        if (!payload.kind && !payload.clipboardImage) return false
        if (!payload.kind) composerNotice = qsTr("Nearline could not read this clipboard image. Try attaching it as a file.")
        else if (!canAttach || activeAttachment || filePickFor.length || attachments.fileStageBlockedByAudio())
            composerNotice = qsTr("Send or discard the current attachment first.")
        else {
            attachmentOwner = conversationKey
            fileBatch = [payload]
            composerNotice = ""
        }
        return true
    }
    function stageAttachmentFiles(urls, destination, dropped) {
        if (!canAttach || destination !== conversationKey || !destination.length) {
            composerNotice = qsTr("Open a conversation before attaching files.")
            return false
        }
        if (activeAttachment || attachments.fileStageBlockedByAudio()) {
            composerNotice = qsTr("Send or discard the current attachment first.")
            return false
        }
        if (!urls.length || urls.length > directFileCountLimit) {
            composerNotice = qsTr("Choose up to %1 files at a time.").arg(directFileCountLimit)
            return false
        }
        const streamed = !internetMode && (!selectedOnline || lanMesh.localTransferAvailable(activePeerId))
        const staged = []
        const used = {}
        let remaining = 50000000
        for (let i = 0; i < urls.length; ++i) {
            const url = urls[i]
            const key = String(url)
            if (used[key] || (dropped && !attachments.isLocalDropFile(url))) {
                composerNotice = qsTr("Drop readable local files only, without folders or duplicates.")
                return false
            }
            used[key] = true
            const payload = streamed ? localTransfers.draft(url) : attachments.prepareFileWithLimit(url, remaining)
            if (!payload.kind) {
                composerNotice = streamed ? qsTr("Could not read one of the files.")
                    : qsTr("Choose readable files totaling no more than 50 MB.")
                return false
            }
            if (!streamed) remaining -= payload.size
            staged.push(payload)
        }
        attachmentOwner = destination
        fileBatch = staged
        composerNotice = ""
        return true
    }
    function stageDroppedFiles(urls) {
        return directFileDropTarget && stageAttachmentFiles(urls, conversationKey, true)
    }
    function tapRecord() {
        if (attachments.recording) {
            attachments.stopRecording()
            return
        }
        if (!canAttach || activeAttachment || voiceBusy || attachments.audioCaptureBusy) return
        attachmentOwner = conversationKey
        composerNotice = ""
        Qt.inputMethod.hide()
        attachments.startRecording()
    }
    function sendFromComposer() {
        if (ownsDirectAttachment && (attachments.recording || activeAttachment)) {
            if (!canAttach || pendingVoiceSend.length) return
            if (attachments.recording) {
                pendingVoiceSend = conversationKey
                attachments.stopRecording()
            } else if (fileBatch.length > 1) {
                directBatchReview.present(fileBatch, conversationKey)
            } else {
                sendAttachment()
            }
        } else {
            sendCurrent()
        }
    }
    function finishDirectVoiceSend() {
        if (!pendingVoiceSend.length) return
        const destination = pendingVoiceSend
        pendingVoiceSend = ""
        if (!roomWorkspaceVisible && destination === conversationKey && ownsDirectAttachment
            && activeAttachment && activeAttachment.kind === "voice")
            sendAttachment()
    }
    function sendAttachment() {
        if (!canAttach || !activeAttachment || attachmentOwner !== conversationKey) return
        if (activeAttachment.kind === "voice" && !activeAttachment.data) {
            composerNotice = qsTr("Save the long recording and attach it as a file.")
            return
        }
        const destination = conversationKey
        const staged = fileBatch.length ? fileBatch : [activeAttachment]
        let sent = 0
        let failure = ""
        for (let i = 0; i < staged.length; ++i) {
            if (conversationKey !== destination) break
            const item = staged[i]
            if (!(item.localSource ? localTransfers.offer(activePeerId, item.localSource) : mesh.sendPayload(item))) {
                failure = item.localSource ? localTransfers.message : mesh.statusText
                break
            }
            sent++
        }
        if (conversationKey !== destination) return
        if (sent === staged.length) {
            clearAttachment()
            composerNotice = ""
        } else if (fileBatch.length) {
            fileBatch = staged.slice(sent)
            composerNotice = failure || (sent > 0
                ? qsTr("%1 started. %2 still staged; try Send again shortly.").arg(sent).arg(fileBatch.length)
                : mesh.statusText || qsTr("Could not start the transfers."))
        } else {
            composerNotice = mesh.statusText || qsTr("This attachment could not be sent.")
        }
    }
    function saveAttachment(payload) {
        if (savePayload) return
        if (Qt.platform.os === "android") {
            if (!attachments.chooseSaveDestination(payload.name || "", "chat")) {
                composerNotice = qsTr("Could not open Save As.")
                return
            }
            savePayload = payload
        } else {
            savePayload = payload
            const proposed = attachments.suggestedSaveUrl(payload.name || "", saveFileDialog.currentFolder)
            saveFileDialog.selectedFile = proposed
            saveFileDialog.open()
        }
    }
    function openConversationFiles(roomWide) {
        if (roomWide && openRoomId.length) conversationFiles.show(win.relay, "@room", openRoomId, true)
        else if (!roomWide && selected) conversationFiles.show(win.mesh, activePeerId, conversationKey, false)
    }
    function formattedDuration(seconds) {
        return Math.floor(seconds / 60) + ":" + String(seconds % 60).padStart(2, "0")
    }
    function formattedDelivery(row, accessible) {
        const state = row.delivery || ""
        if (state === "read" || (row.seenBy || []).length || row.seenCount > 0)
            return accessible ? qsTr("Seen") : "✓✓"
        if (state === "sent" || state === "accepted") return accessible ? qsTr("Sent") : "✓"
        if (state === "preparing") return qsTr("Preparing offline copy")
        if (state === "queued") return qsTr("Queued")
        if (state === "waiting") return qsTr("Waiting for approval")
        if (state === "sending") return qsTr("Sending…")
        if (state === "failed") return qsTr("Not sent")
        if (state === "canceled") return qsTr("Canceled")
        return state
    }
    component LabelText: Label {
        textFormat: Text.PlainText
        color: win.ink
        font.pixelSize: 14
        elide: Text.ElideRight
    }
    component SmallText: LabelText {
        color: win.hint
        font.pixelSize: 12
    }
    component CountBadge: Rectangle {
        id: countBadge
        property int count: 0
        visible: count > 0
        implicitWidth: Math.max(19, countLabel.implicitWidth + 8)
        implicitHeight: 19
        radius: height / 2
        color: win.accent
        Accessible.ignored: true
        LabelText {
            id: countLabel
            anchors.centerIn: parent
            color: win.accentInk
            font.pixelSize: 11
            font.weight: Font.DemiBold
            text: countBadge.count > 99 ? "99+" : String(countBadge.count)
        }
    }
    component BadgeText: LabelText {
        color: win.accent
        font.pixelSize: 11
        font.weight: Font.DemiBold
        font.letterSpacing: 1.3
    }
    component Action: NLButton {
        base: win.raised
        ink: win.ink
        stroke: win.divider
        focusColor: win.accent
    }
    component AppIconAction: ChatIconButton {
        base: win.raised
        ink: win.ink
        stroke: win.divider
        focusColor: win.accent
    }
    component DrawerAction: Action {
        id: drawerAction
        property string glyph: ""
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        leftPadding: 10
        rightPadding: 10
        topPadding: 6
        bottomPadding: 6
        Accessible.name: text

        contentItem: RowLayout {
            spacing: 9
            Loader {
                active: drawerAction.glyph.length > 0
                visible: active
                Layout.preferredWidth: 20
                Layout.preferredHeight: 20
                sourceComponent: drawerAction.glyph === "shared" ? drawerSharedIcon : drawerLineIcon
            }
            LabelText {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                text: drawerAction.text
                font: drawerAction.font
                elide: Text.ElideRight
                verticalAlignment: Text.AlignVCenter
            }
        }
        Component { id: drawerSharedIcon; SharedAreaIcon { ink: win.accent } }
        Component { id: drawerLineIcon; NavigationIcon { glyph: drawerAction.glyph; ink: win.accent } }
    }
    component AccentAction: Action {
        base: win.accent
        ink: win.accentInk
        filled: true
    }
    component Avatar: Rectangle {
        id: avatar
        property string person: "?"
        property url photo
        property bool live: false
        property bool roundPhoto: false
        property string photoObjectName: ""
        property int side: 42
        implicitWidth: side
        implicitHeight: side
        radius: roundPhoto ? side / 2 : side * 0.29
        color: win.tone
        border.color: win.divider
        Accessible.ignored: true
        Text {
            anchors.centerIn: parent
            visible: avatar.roundPhoto ? !circularAvatar.imageReady : avatarImage.status !== Image.Ready
            text: win.initials(parent.person)
            color: win.accent
            font.family: win.font.family
            font.pixelSize: parent.side * 0.31
            font.weight: Font.DemiBold
        }
        Image {
            id: avatarImage
            anchors.fill: parent
            source: avatar.photo
            visible: !avatar.roundPhoto
            cache: true
            retainWhileLoading: true
            fillMode: Image.PreserveAspectFit
            onStatusChanged: circularAvatar.requestPaint()
        }
        Canvas {
            id: circularAvatar
            objectName: avatar.photoObjectName
            property url pendingPhoto: avatar.roundPhoto ? avatar.photo : ""
            property url cachedPhoto: ""
            property bool imageReady: false
            anchors.fill: parent
            visible: avatar.roundPhoto
            onPendingPhotoChanged: updateImage()
            onAvailableChanged: updateImage()
            onImageLoaded: {
                imageReady = String(cachedPhoto).length > 0 && isImageLoaded(cachedPhoto)
                requestPaint()
            }
            function updateImage() {
                if (!available) return
                if (String(cachedPhoto) !== String(pendingPhoto)) {
                    if (String(cachedPhoto).length) unloadImage(cachedPhoto)
                    cachedPhoto = pendingPhoto
                }
                if (String(cachedPhoto).length) {
                    if (!isImageLoaded(cachedPhoto) && !isImageLoading(cachedPhoto))
                        loadImage(cachedPhoto)
                    // The same photo may already have been loaded by a Home row.
                    // Canvas does not emit imageLoaded again for a cache hit.
                    imageReady = isImageLoaded(cachedPhoto)
                } else imageReady = false
                requestPaint()
            }
            onPaint: {
                const ctx = getContext("2d")
                ctx.clearRect(0, 0, width, height)
                if (!imageReady) return
                const w = avatarImage.sourceSize.width
                const h = avatarImage.sourceSize.height
                const side = Math.min(w, h)
                if (side <= 0) return
                ctx.save()
                ctx.beginPath()
                ctx.arc(width / 2, height / 2, Math.min(width, height) / 2 - 0.5, 0, 2 * Math.PI)
                ctx.clip()
                ctx.drawImage(cachedPhoto, (w - side) / 2, (h - side) / 2, side, side, 0, 0, width, height)
                ctx.restore()
            }
        }
        Rectangle {
            visible: parent.live
            width: 11
            height: 11
            radius: width / 2
            color: win.accent
            border.color: win.sidebar
            border.width: 2
            anchors.right: parent.right
            anchors.bottom: parent.bottom
        }
    }
    component PaletteAction: Action {
        id: option
        required property string key
        required property color swatch
        Layout.fillWidth: true
        objectName: "palette_" + key
        checkable: true
        autoExclusive: true
        checked: win.choice === key
        base: checked ? win.tone : win.raised
        stroke: checked ? win.accent : win.divider
        Accessible.name: text + " palette"
        onClicked: preferences.paletteName = key
        contentItem: RowLayout {
            spacing: 5
            Rectangle { Layout.preferredWidth: 10; Layout.preferredHeight: 10; radius: 5; color: option.swatch; Accessible.ignored: true }
            LabelText { Layout.fillWidth: true; text: option.text; font.weight: Font.DemiBold; font.pixelSize: 13 }
        }
    }
    component SmallDot: Rectangle {
        property bool live: true
        width: 7
        height: 7
        radius: width / 2
        color: live ? win.accent : win.offlineDot
        Accessible.ignored: true
    }

    Item {
        id: appShell
        visible: !deviceConnections.opened
        enabled: !win.needsProfile && !deviceConnections.opened
        anchors.fill: parent
        anchors.leftMargin: win.compact ? 0 : 14
        anchors.rightMargin: win.compact ? 0 : 14
        anchors.topMargin: win.compact ? 0 : 8
        anchors.bottomMargin: win.keyboardLift + (win.compact ? 0 : 12)

        ColumnLayout {
            anchors.fill: parent
            spacing: win.compact ? 0 : 8

            RowLayout {
                Layout.fillWidth: true
                objectName: "mainAppToolbar"
                visible: !win.compact || !win.conversationPageOpen
                Layout.preferredHeight: 47
                Layout.leftMargin: win.compact ? 5 : 0
                Layout.rightMargin: win.compact ? 5 : 0
                spacing: 4
                // The drawer opener stays on the physical left in Persian too.
                LayoutMirroring.enabled: false
                LayoutMirroring.childrenInherit: true

                AppIconAction {
                    objectName: "mainNavigationButton"
                    visible: win.mainNavigationAvailable
                    glyph: "nav"
                    Accessible.name: qsTr("Open navigation menu")
                    onClicked: mainNavigation.open()
                }
                Button {
                    objectName: "openHelpAbout"
                    Accessible.name: qsTr("Nearline Help and About")
                    Layout.preferredWidth: 44
                    Layout.preferredHeight: 44
                    hoverEnabled: true
                    padding: 6
                    onClicked: { Qt.inputMethod.hide(); helpAbout.open() }
                    background: Rectangle {
                        color: parent.hovered || parent.visualFocus ? win.tone : "transparent"
                        border.color: parent.visualFocus ? win.accent : "transparent"
                        radius: 11
                    }
                    contentItem: Image {
                        source: "nearline-launcher.png"
                        fillMode: Image.PreserveAspectFit
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 1
                    LabelText { text: "Nearline"; font.pixelSize: 18; font.weight: Font.DemiBold; Layout.fillWidth: true }
                    SmallText {
                        text: !win.internetMode ? (win.hacker ? qsTr("[LAN] Nearby chat") : qsTr("Nearby chat"))
                              : !win.openRoomId.length ? qsTr("Local and Internet rooms")
                              : (win.activeRoom && win.activeRoom.deviceHosted ? qsTr("Local room") : qsTr("Internet room")) + " · " + win.relayLabel
                        Layout.fillWidth: true
                    }
                }

                RowLayout {
                    visible: !win.compact
                    spacing: 7
                    SmallDot { live: win.internetMode ? win.relayReady : !win.lanPaused }
                    SmallText {
                        text: !win.internetMode ? qsTr("NEARBY NETWORK")
                              : !win.openRoomId.length ? qsTr("ROOMS")
                              : win.activeRoom && win.activeRoom.deviceHosted ? qsTr("PRIVATE DEVICE HOST") : qsTr("PRIVATE RELAY ROOM")
                        font.letterSpacing: 0.9
                    }
                }
                ToolButton {
                    id: noticesBadge
                    objectName: "notificationsButton"
                    Layout.preferredWidth: 46
                    Layout.preferredHeight: 44
                    Accessible.name: notices.unreadCount > 0
                        ? qsTr("%1 unread notifications").arg(notices.unreadCount) : qsTr("Notifications")
                    ToolTip.visible: hovered
                    ToolTip.text: Accessible.name
                    onClicked: win.openNotices()
                    background: Rectangle {
                        color: noticesBadge.hovered || noticesBadge.visualFocus ? win.tone : "transparent"
                        border.color: noticesBadge.visualFocus ? win.accent : "transparent"
                        radius: 12
                    }
                    contentItem: Item {
                        Canvas {
                            anchors.centerIn: parent
                            visible: !notices.unreadCount
                            width: 20
                            height: 20
                            readonly property color ink: win.ink
                            onInkChanged: requestPaint()
                            onPaint: {
                                const ctx = getContext("2d")
                                ctx.clearRect(0, 0, width, height)
                                ctx.strokeStyle = ink
                                ctx.lineWidth = 1.5
                                ctx.lineJoin = "round"
                                ctx.beginPath()
                                ctx.moveTo(4, 14); ctx.lineTo(6, 11); ctx.lineTo(6, 8)
                                ctx.bezierCurveTo(6, 3, 14, 3, 14, 8)
                                ctx.lineTo(14, 11); ctx.lineTo(16, 14); ctx.closePath()
                                ctx.moveTo(8, 16); ctx.quadraticCurveTo(10, 19, 12, 16)
                                ctx.stroke()
                            }
                            Accessible.ignored: true
                        }
                        CountBadge { anchors.centerIn: parent; count: notices.unreadCount }
                    }
                }
            }

            Rectangle {
                objectName: "callControls"
                visible: win.internetMode && win.voiceBusy
                Layout.fillWidth: true
                Layout.preferredHeight: callInfo.implicitHeight + 12
                color: win.tone
                radius: win.compact ? 0 : 14
                ColumnLayout {
                    id: callInfo
                    anchors.fill: parent
                    anchors.margins: 6
                    spacing: 5
                    RowLayout {
                        Layout.fillWidth: true
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            LabelText {
                                Layout.fillWidth: true
                                text: voice.state === "incoming" ? (voice.videoCall ? qsTr("Incoming video call") : qsTr("Incoming voice call")) :
                                      voice.state === "outgoing" ? qsTr("Calling…") :
                                      voice.videoCall ? (voice.mode === "group" ? qsTr("Group video") : qsTr("Video call")) :
                                      voice.mode === "group" ? qsTr("Group voice") : qsTr("Voice call")
                                font.weight: Font.DemiBold
                            }
                            SmallText {
                                Layout.fillWidth: true
                                text: voice.mode === "group" ? win.roomTitle + " · " + (voice.participants.length + 1) + " in call" :
                                      (voice.peerName || win.roomTitle)
                            }
                        }
                        AccentAction { text: qsTr("Accept"); visible: voice.state === "incoming"; objectName: "acceptCallButton"; enabled: !attachments.recording; onClicked: voice.accept() }
                        Action { text: qsTr("Decline"); visible: voice.state === "incoming"; objectName: "declineCallButton"; onClicked: voice.decline() }
                        Action {
                            text: voice.muted ? qsTr("Unmute") : qsTr("Mute")
                            visible: voice.state === "active"
                            objectName: "muteCallButton"
                            onClicked: voice.setMuted(!voice.muted)
                        }
                        Action {
                            text: voice.state === "outgoing" ? qsTr("Cancel")
                                  : voice.videoCall ? qsTr("End call") : qsTr("Leave")
                            base: voice.videoCall ? "#ab1a32" : win.raised
                            ink: voice.videoCall ? "#ffffff" : win.ink
                            filled: voice.videoCall
                            visible: voice.state !== "incoming"
                            objectName: "leaveCallButton"
                            onClicked: voice.leave()
                        }
                    }
                    RowLayout {
                        visible: voice.videoCall && voice.state === "active"
                        Layout.fillWidth: true
                        Action {
                            text: voice.cameraOn ? qsTr("Camera off") : qsTr("Camera on")
                            objectName: "callCameraToggle"
                            onClicked: voice.setCameraOn(!voice.cameraOn)
                        }
                        Action {
                            text: qsTr("Switch camera")
                            objectName: "callSwitchCamera"
                            visible: voice.cameraCanSwitch
                            onClicked: voice.switchCamera()
                        }
                        Item { Layout.fillWidth: true }
                    }
                    ColumnLayout {
                        visible: voice.presentationAvailable
                        Layout.fillWidth: true
                        spacing: 4
                        RowLayout {
                            visible: voice.canPresentWindow && voice.presentationStage === "off"
                            Layout.fillWidth: true
                            Action {
                                objectName: "roomPresentationChoose"
                                text: qsTr("Choose window")
                                onClicked: {
                                    voice.refreshPresentationWindows()
                                    if (voice.presentationWindows.length) presentationPicker.popup.open()
                                }
                            }
                            NLComboBox {
                                id: presentationPicker
                                visible: voice.presentationWindows.length > 0
                                objectName: "roomPresentationWindowPicker"
                                Layout.fillWidth: true
                                theme: win
                                model: voice.presentationWindows
                                currentIndex: -1
                                displayText: currentIndex < 0 ? qsTr("Allow one window") : currentText
                                Accessible.name: qsTr("Choose the presentation window")
                                onActivated: index => voice.previewPresentationWindow(index)
                            }
                        }
                        SmallText {
                            Layout.fillWidth: true
                            visible: voice.presentationStage !== "off"
                            text: voice.presentationStage === "preview"
                                  ? qsTr("Private preview. Share only the audience window, not Presenter View.")
                                  : voice.presenterName.length ? qsTr("%1 is presenting").arg(voice.presenterName)
                                  : qsTr("Your presentation")
                            wrapMode: Text.Wrap
                        }
                        SmallText {
                            Layout.fillWidth: true
                            visible: voice.presentationStatus.length > 0
                            text: voice.presentationStatus
                            wrapMode: Text.Wrap
                        }
                        Rectangle {
                            Layout.fillWidth: true
                            Layout.preferredHeight: win.compact ? 140 : 205
                            visible: voice.presentationStage !== "off"
                            color: "#171717"
                            radius: 8
                            Image {
                                anchors.fill: parent
                                anchors.margins: 4
                                cache: false
                                source: voice.presentationImage
                                fillMode: Image.PreserveAspectFit
                            }
                            LabelText {
                                anchors.centerIn: parent
                                visible: String(voice.presentationImage).length === 0
                                color: "#ffffff"
                                text: voice.presentationStage === "paused" ? qsTr("Presentation paused")
                                    : qsTr("Waiting for the selected window…")
                            }
                        }
                        RowLayout {
                            visible: voice.canPresentWindow && voice.presentationStage !== "off"
                            Layout.fillWidth: true
                            AccentAction {
                                objectName: "roomPresentationGoLive"
                                visible: voice.presentationStage === "preview"
                                enabled: String(voice.presentationImage).length > 0
                                text: qsTr("Go live")
                                onClicked: voice.goLivePresentation()
                            }
                            Action {
                                objectName: "roomPresentationPause"
                                visible: voice.presentationStage === "live"
                                text: qsTr("Pause")
                                onClicked: voice.pausePresentation()
                            }
                            Action {
                                objectName: "roomPresentationResume"
                                visible: voice.presentationStage === "paused"
                                text: qsTr("Resume")
                                onClicked: voice.resumePresentation()
                            }
                            Action {
                                objectName: "roomPresentationStop"
                                text: voice.presentationStage === "preview" ? qsTr("Cancel preview") : qsTr("Stop presenting")
                                onClicked: voice.stopPresentation()
                            }
                            Item { Layout.fillWidth: true }
                        }
                    }
                    GridLayout {
                        visible: voice.videoCall && voice.state === "active" && voice.presentationStage === "off"
                        Layout.fillWidth: true
                        columns: voice.remoteVideo.length > 1 ? 2 : 1
                        Repeater {
                            model: voice.remoteVideo.length
                            delegate: Rectangle {
                                required property int index
                                readonly property var participant: voice.remoteVideo[index] || ({})
                                Layout.fillWidth: true
                                Layout.preferredHeight: win.compact ? 100 : 150
                                color: win.raised
                                radius: 8
                                Image {
                                    anchors.fill: parent
                                    anchors.margins: 4
                                    source: parent.participant.source || ""
                                    cache: false
                                    fillMode: Image.PreserveAspectFit
                                }
                                SmallText {
                                    anchors.centerIn: parent
                                    visible: !(parent.participant.source && String(parent.participant.source).length)
                                    text: (parent.participant.name || "") + " · " + qsTr("Camera off")
                                }
                                Image {
                                    anchors.right: parent.right
                                    anchors.bottom: parent.bottom
                                    anchors.margins: 8
                                    width: 64
                                    height: 48
                                    visible: parent.index === 0 && voice.cameraOn
                                    source: voice.localVideo
                                    cache: false
                                    fillMode: Image.PreserveAspectFit
                                }
                            }
                        }
                    }
                    SmallText {
                        Layout.fillWidth: true
                        visible: text.length > 0
                        wrapMode: Text.WordWrap
                        text: win.callNavigationNotice || voice.statusText
                    }
                    Action {
                        Layout.alignment: Qt.AlignRight
                        visible: voice.state === "active"
                                 && (voice.microphoneNeedsSettings || voice.canRetryMicrophone)
                        text: voice.microphoneNeedsSettings ? qsTr("Open microphone settings") : qsTr("Try microphone again")
                        onClicked: voice.microphoneNeedsSettings ? voice.openMicrophoneSettings() : voice.retryMicrophone()
                    }
                    SmallText {
                        Layout.fillWidth: true
                        visible: voice.mode === "group" && voice.state === "active" && voice.participants.length > 0
                        wrapMode: Text.WordWrap
                        text: voice.participants.map(person => person.name).join(" · ")
                    }
                }
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                color: win.canvas
                border.color: win.divider
                border.width: 1
                radius: win.compact ? 0 : 21
                clip: true

                RowLayout {
                    anchors.fill: parent
                    anchors.margins: 1
                    spacing: 0

                    Rectangle {
                        id: peoplePane
                        objectName: "peoplePane"
                        visible: win.sidebarVisible
                        Layout.fillHeight: true
                        Layout.fillWidth: win.compact
                        Layout.preferredWidth: win.compact ? -1 : Math.max(258, Math.min(330, win.width * 0.27))
                        color: win.sidebar
                        clip: true

                        ColumnLayout {
                            anchors.fill: parent
                            anchors.margins: 9
                            spacing: win.height < 630 ? 4 : 7

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 6
                                Rectangle {
                                    Layout.fillWidth: true
                                    Layout.preferredHeight: 42
                                    radius: height / 2
                                    color: win.canvas
                                    border.color: win.divider
                                    RowLayout {
                                        anchors.fill: parent
                                        anchors.margins: 3
                                        spacing: 1
                                        Repeater {
                                            model: [qsTr("Nearby"), qsTr("Rooms")]
                                            delegate: Button {
                                                id: homeSegment
                                                required property int index
                                                required property string modelData
                                                objectName: index === 0 ? "homeNearbyTab" : "homeRoomsTab"
                                                Layout.fillWidth: true
                                                Layout.fillHeight: true
                                                text: modelData
                                                readonly property bool selectedSegment: win.homeTab === index
                                                Accessible.description: selectedSegment ? qsTr("Selected") : ""
                                                onClicked: win.selectHomeTab(index)
                                                contentItem: LabelText {
                                                    text: homeSegment.text
                                                    color: homeSegment.selectedSegment ? win.accentInk : win.ink
                                                    font.weight: Font.DemiBold
                                                    horizontalAlignment: Text.AlignHCenter
                                                    verticalAlignment: Text.AlignVCenter
                                                }
                                                background: Rectangle {
                                                    radius: height / 2
                                                    color: homeSegment.selectedSegment ? win.accent : (homeSegment.hovered ? win.tone : "transparent")
                                                    border.color: homeSegment.visualFocus ? win.hint : "transparent"
                                                }
                                            }
                                        }
                                    }
                                }

                            }
                            Flow {
                                id: homePinActions
                                objectName: "homePinActions"
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                Layout.preferredWidth: 0
                                visible: win.selectingHomeChats
                                spacing: 4
                                Action { width: Math.min(implicitWidth, homePinActions.width); objectName: "homePinSelected"; visible: !win.moveHomeChatId.length; text: qsTr("Pin"); enabled: win.selectedHomeChats.length > 0; onClicked: win.saveSelectedPins(true) }
                                Action { width: Math.min(implicitWidth, homePinActions.width); objectName: "homeUnpinSelected"; visible: !win.moveHomeChatId.length; text: qsTr("Unpin"); enabled: win.selectedHomeChats.length > 0; onClicked: win.saveSelectedPins(false) }
                                Action {
                                    objectName: "homeMoveToPosition"
                                    width: Math.min(implicitWidth,homePinActions.width)
                                    visible: win.canStartHomeMove && !win.moveHomeChatId.length
                                    text: qsTr("Move to position…")
                                    enabled: win.homeMoveHasDestination
                                    onClicked: win.beginHomeMove()
                                }
                                Action { objectName: "homeEndSelection"; width: Math.min(implicitWidth, homePinActions.width); text: qsTr("Cancel"); onClicked: { if (win.moveHomeChatId.length) { win.moveHomeChatId = ""; return } win.selectedHomeChats = []; win.selectingHomeChats = false; peopleList.cancelReorder() } }
                            }
                            SmallText {
                                objectName: "homeMovePositionHint"
                                visible: !!win.moveHomeChatId.length
                                Layout.fillWidth: true
                                wrapMode: Text.WordWrap
                                text: qsTr("Tap a new position in the same pinned section.")
                                color: win.accent
                            }
                            Flow {
                                id: homeReadActions
                                objectName: "homeReadActions"
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                Layout.preferredWidth: 0
                                visible: win.selectingHomeChats && !win.moveHomeChatId.length
                                spacing: 4
                                Action {
                                    width: Math.min(implicitWidth, homeReadActions.width)
                                    text: qsTr("Select all")
                                    onClicked: win.selectedHomeChats = (win.homeTab === 0 ? win.sortedNearby.filter(peer => !win.unifiedByPeer[peer.id]) : win.sortedRooms)
                                        .map(row => (win.homeTab === 0 ? "peer:" : "room:") + row.id)
                                }
                                Action {
                                    width: Math.min(implicitWidth, homeReadActions.width)
                                    text: qsTr("Mark as read")
                                    enabled: win.selectedHomeChats.length > 0
                                    onClicked: { win.markChatsRead(win.selectedHomeChats); win.selectedHomeChats = [] }
                                }
                                Action {
                                    width: Math.min(implicitWidth, homeReadActions.width)
                                    text: qsTr("Mark as unread")
                                    enabled: win.selectedHomeChats.length > 0
                                    onClicked: { for (const key of win.selectedHomeChats) win.flagUnread(key); win.selectedHomeChats = [] }
                                }
                                Action { width: Math.min(implicitWidth, homeReadActions.width); text: qsTr("Mark all as read"); onClicked: win.markAllConversationsRead() }
                            }
                            RowLayout {
                                Layout.fillWidth: true
                                visible: !win.selectingHomeChats && (!win.compact || !win.conversationPageOpen)
                                spacing: 4
                                Action {
                                    objectName: "homeMyDevices"
                                    Layout.fillWidth: true
                                    text: qsTr("My Devices")
                                    onClicked: localPairingSheet.open()
                                }
                            }
                            SwipeView {
                                id: homePages
                                objectName: "homePages"
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                clip: true
                                // Keep the content order and swipe direction independent of RTL mirroring.
                                LayoutMirroring.enabled: false
                                LayoutMirroring.childrenInherit: false
                                currentIndex: win.homeTab
                                onCurrentIndexChanged: if (win.compact && currentIndex >= 0 && win.homeTab !== currentIndex) win.homeTab = currentIndex
                                interactive: win.compact && !win.selectingHomeChats
                                Item {
                                    objectName: "homeNearbyPage"
                                    LayoutMirroring.enabled: win.rtl
                                    LayoutMirroring.childrenInherit: true
                                    ColumnLayout {
                                        anchors.fill: parent
                                        spacing: 5
                                            ColumnLayout {
                                                Layout.fillWidth: true
                                                visible: !win.selectingHomeChats && win.ownConversationDevices.length > 0
                                                spacing: 3
                                                BadgeText { text: qsTr("My Device Chats"); Layout.fillWidth: true }
                                                ListView {
                                                    id: connectedList
                                                    Layout.fillWidth: true
                                                    Layout.preferredHeight: Math.min(contentHeight, win.compact ? 100 : 138)
                                                    clip: true
                                                    spacing: 3
                                                    model: win.ownConversationDevices
                                                    ScrollBar.vertical: ScrollBar { LayoutMirroring.enabled: false; anchors.right: parent.right; policy: ScrollBar.AsNeeded }
                                                    delegate: Action {
                                                        required property var modelData
                                                        width: connectedList.width - 6
                                                        text: localPairingSheet.rowName(modelData) + (localPairingSheet.rowOnline(modelData) ? "" : qsTr(" · Offline"))
                                                        Accessible.description: qsTr("Open linked-device chat")
                                                        enabled: !!win.nearbyById[localPairingSheet.rowId(modelData)]
                                                        onClicked: win.enterNearby(localPairingSheet.rowId(modelData))
                                                    }
                                                }
                                            }
                                            RowLayout {
                                                visible: !win.selectingHomeChats
                                                Layout.fillWidth: true
                                                spacing: 6
                                                ColumnLayout {
                                                    Layout.fillWidth: true
                                                    spacing: 2
                                                    BadgeText { text: qsTr("DISCOVERY"); Layout.fillWidth: true }
                                                    LabelText { text: qsTr("Nearby"); font.pixelSize: 22; font.weight: Font.DemiBold; Layout.fillWidth: true }
                                                }
                                                Action {
                                                    objectName: "resumeNearbyDiscovery"
                                                    visible: win.lanPaused
                                                    text: qsTr("Resume")
                                                    Accessible.description: qsTr("Scan for nearby devices on this network")
                                                    onClicked: win.requestNearbyRefresh(true)
                                                }
                                            }
                                            Item {
                                                objectName: "nearbyRadarPanel"
                                                visible: !win.selectingHomeChats && !win.typingOnPhone
                                                readonly property bool tight: win.height < 630
                                                readonly property int contacts: win.nearbyOnlineContactCount
                                                id: nearbyRadarPanel
                                                Layout.fillWidth: true
                                                Layout.preferredHeight: tight ? 54 : 67
                                                RowLayout {
                                                    anchors.fill: parent
                                                    anchors.leftMargin: 3
                                                    anchors.rightMargin: 3
                                                    spacing: 9
                                                    Radar {
                                                        id: nearbyRadar
                                                        objectName: "nearbyRadar"
                                                        Layout.preferredWidth: nearbyRadarPanel.tight ? 44 : 52
                                                        Layout.preferredHeight: Layout.preferredWidth
                                                        accent: win.accent
                                                        ink: win.canvas
                                                        surface: win.tone
                                                        contacts: nearbyRadarPanel.contacts
                                                        scanning: !win.lanPaused && lanMesh.localLinkAvailable
                                                        motion: !preferences.reduceMotion
                                                    }
                                                    ColumnLayout {
                                                        Layout.fillWidth: true
                                                        spacing: 3
                                                        BadgeText { text: qsTr("LOCAL RADAR"); Layout.fillWidth: true }
                                                        LabelText {
                                                            objectName: "nearbyRadarStatus"
                                                            text: !lanMesh.localLinkAvailable ? qsTr("No local network") :
                                                                win.lanPaused ? qsTr("Discovery paused") :
                                                                win.nearbyRefreshing ? qsTr("Refreshing Nearby…") :
                                                                nearbyRadarPanel.contacts === 0 ? qsTr("Scanning…") :
                                                                nearbyRadarPanel.contacts === 1 ? "1 device found" :
                                                                nearbyRadarPanel.contacts + " devices found"
                                                            font.pixelSize: 16
                                                            font.weight: Font.DemiBold
                                                            Layout.fillWidth: true
                                                        }
                                                        SmallText {
                                                            visible: !nearbyRadarPanel.tight || !lanMesh.localLinkAvailable
                                                            text: !lanMesh.localLinkAvailable ? qsTr("Connect to Wi-Fi or Ethernet for Nearby.") :
                                                                win.lanPaused ? qsTr("Tap Resume to scan") : qsTr("Same Wi-Fi or LAN")
                                                            Layout.fillWidth: true
                                                            wrapMode: Text.WordWrap
                                                        }
                                                    }
                                                }
                                            }

                                            SmallText {
                                                objectName: "nearbyVpnNotice"
                                                visible: !win.selectingHomeChats && lanMesh.vpnDetected
                                                Layout.fillWidth: true
                                                wrapMode: Text.WordWrap
                                                text: qsTr("VPN may block Nearby. Turn off the VPN or add Nearline to its bypass list.")
                                            }

                                            Item {
                                                Layout.fillWidth: true
                                                Layout.fillHeight: true
                                                Layout.minimumHeight: 48
                                                Layout.preferredHeight: 170
                                                ListView {
                                                    id: peopleList
                                                    objectName: "peerList"
                                                    anchors.fill: parent
                                                    model: nearbyRows
                                                    clip: true
                                                    spacing: 1
                                                    property string dragId: ""
                                                    property real dragY: 0
                                                    property var originalOrder: []
                                                    // Selection actions occupy space above the list. Keep the
                                                    // selected row reachable even on compact Windows layouts.
                                                    property string revealSelectedId: ""
                                                    function revealSelectedRow() {
                                                        if (!revealSelectedId.length || dragId.length) return
                                                        for (let i=0; i<nearbyRows.count; ++i) {
                                                            if (nearbyRows.get(i).nearbyPeerId === revealSelectedId) {
                                                                positionViewAtIndex(i, ListView.Contain)
                                                                return
                                                            }
                                                        }
                                                    }
                                                    onHeightChanged: if (win.selectingHomeChats) Qt.callLater(revealSelectedRow)
                                                    // The row owns its pointer grab during reordering. Toggling
                                                    // Flickable.interactive here can cancel an active grab on Windows.
                                                    onVisibleChanged: if (!visible) cancelReorder()
                                                    moveDisplaced: Transition {
                                                        NumberAnimation { properties: "x,y"; duration: preferences.reduceMotion ? 0 : 140; easing.type: Easing.OutQuad }
                                                    }
                                                    function dragIndex() {
                                                        for (let i=0; i<nearbyRows.count; ++i)
                                                            if (nearbyRows.get(i).nearbyPeerId === dragId) return i
                                                        return -1
                                                    }
                                                    function beginReorder(id, y) {
                                                        if (dragId.length) return
                                                        dragId = id
                                                        originalOrder = []
                                                        for (let i=0; i<nearbyRows.count; ++i) originalOrder.push(nearbyRows.get(i).nearbyPeerId)
                                                        dragY = y
                                                        updateDrag()
                                                    }
                                                    function updateDrag() {
                                                        if (!dragId.length) return
                                                        let to = Math.max(0, Math.min(nearbyRows.count-1,
                                                            Math.floor((contentY + dragY - originY) / 49)))
                                                        win.reorderNearby(dragIndex(), to)
                                                    }
                                                    function finishReorder() {
                                                        if (!dragId.length) return
                                                        dragId = ""
                                                        win.saveNearbyRows()
                                                        win.updateNearbyRows()
                                                    }
                                                    function cancelReorder() {
                                                        if (!dragId.length) return
                                                        dragId = ""
                                                        for(let i=0; i<originalOrder.length; ++i) {
                                                            let j=i
                                                            while(j<nearbyRows.count && nearbyRows.get(j).nearbyPeerId !== originalOrder[i]) ++j
                                                            if(j<nearbyRows.count && j!==i) nearbyRows.move(j,i,1)
                                                        }
                                                        win.updateNearbyRows()
                                                    }
                                                    Timer {
                                                        interval: 16
                                                        repeat: true
                                                        running: peopleList.dragId.length > 0
                                                        onTriggered: {
                                                            const f = peopleList.dragY / Math.max(1, peopleList.height)
                                                            const delta = f < .05 ? -12 : f < .15 ? -4 : f > .95 ? 12 : f > .85 ? 4 : 0
                                                            if (!delta) return
                                                            peopleList.contentY = Math.max(peopleList.originY,
                                                                Math.min(peopleList.originY + Math.max(0,peopleList.contentHeight-peopleList.height), peopleList.contentY+delta))
                                                            peopleList.updateDrag()
                                                        }
                                                    }
                                                    Rectangle {
                                                        parent: peopleList
                                                        visible: peopleList.dragId.length > 0
                                                        z: 100
                                                        x: 4; width: peopleList.width - 8; height: 48
                                                        y: Math.min(peopleList.height-height, Math.max(0, peopleList.dragY-height/2))
                                                        color: win.raised; border.color: win.accent; radius: 11
                                                        LabelText {
                                                            anchors.fill: parent; anchors.margins: 7
                                                            verticalAlignment: Text.AlignVCenter
                                                            text: (win.nearbyById[peopleList.dragId] || {}).name || ""
                                                            elide: Text.ElideRight
                                                        }
                                                    }
                                                    readonly property bool canPull: !win.lanPaused && !win.selectingHomeChats
                                                        && !win.nearbyRefreshing && win.homeTab === 0
                                                    readonly property bool touchRefresh: canPull && win.handheld
                                                    readonly property bool armed: dragging && touchRefresh && verticalOvershoot < -48
                                                        || mouseRefresh.active && mouseRefresh.activeTranslation.y >= 56
                                                    property bool releaseToRefresh: false
                                                    flickableDirection: Flickable.VerticalFlick
                                                    boundsBehavior: touchRefresh ? Flickable.DragOverBounds : Flickable.StopAtBounds
                                                    onVerticalOvershootChanged: if (dragging && touchRefresh)
                                                        releaseToRefresh = verticalOvershoot < -48
                                                    onDraggingChanged: if (!dragging && releaseToRefresh) {
                                                        releaseToRefresh = false
                                                        if (touchRefresh) win.requestNearbyRefresh(false)
                                                    }

                                                    DragHandler {
                                                        id: mouseRefresh
                                                        objectName: "nearbyMousePull"
                                                        target: null
                                                        enabled: !win.handheld && peopleList.canPull
                                                                 && (active || peopleList.atYBeginning)
                                                        acceptedDevices: PointerDevice.Mouse
                                                        acceptedButtons: Qt.LeftButton
                                                        xAxis.enabled: false
                                                        property bool ready: false
                                                        onActiveTranslationChanged: if (active) ready = activeTranslation.y >= 56
                                                        onCanceled: point => { ready = false }
                                                        onActiveChanged: if (!active && ready) {
                                                            ready = false
                                                            win.requestNearbyRefresh(false)
                                                        }
                                                    }

                                                    ScrollBar.vertical: ScrollBar { LayoutMirroring.enabled: false; anchors.right: parent.right }
                                                    delegate: Button {
                                                        id: peerRow
                                                        required property string nearbyPeerId
                                                        required property int index
                                                        opacity: peopleList.dragId === nearbyPeerId ? 0 : 1
                                                        readonly property var modelData: win.nearbyDisplayById[nearbyPeerId]
                                                            || ({ id: nearbyPeerId, name: "" })
                                                        readonly property var accountGroup: win.unifiedByPeer[nearbyPeerId] || null
                                                        readonly property var linkedChats: accountGroup ? [] : win.linkedNearbyChats(modelData.id)
                                                        readonly property int contactUnread: (modelData.unread || 0)
                                                            + linkedChats.reduce((total, peer) => total + (peer.unread || 0), 0)
                                                        readonly property bool active: !win.internetMode && (modelData.id === win.activePeerId
                                                            || linkedChats.some(peer => peer.id === win.activePeerId)
                                                            || (!!accountGroup && accountGroup.transportPeerIds.includes(win.activePeerId)))
                                                        objectName: "peerRow_" + modelData.id
                                                        width: peopleList.width
                                                        height: 48
                                                        hoverEnabled: true
                                                        readonly property string chatKey: "peer:" + modelData.id
                                                        readonly property bool pinned: preferences.conversationPins.indexOf(chatKey) >= 0
                                                        readonly property bool chosen: win.selectedHomeChats.indexOf(chatKey) >= 0
                                                        readonly property bool moveDestination: win.canMoveHomeChatTo(nearbyPeerId)
                                                        Accessible.name: modelData.name + (contactUnread ? ", " + qsTr("%1 unread").arg(contactUnread) : "")
                                                        Accessible.description: [
                                                            win.moveHomeChatId.length ? (moveDestination ? qsTr("Move selected conversation here") : qsTr("Not a move destination")) : win.selectingHomeChats ? (chosen ? qsTr("Hold again to reorder; Ctrl+Up or Ctrl+Down; or Move to position") : qsTr("Select conversation")) : qsTr("Open conversation; hold or Ctrl+Space to select"),
                                                            modelData.online ? qsTr("Online") : qsTr("Offline"),
                                                            pinned ? qsTr("Pinned") : ""
                                                        ].filter(Boolean).join(" · ")
                                                        function openOrSelect() {
                                                            if (peopleList.dragId.length) return
                                                            if (win.moveHomeChatId.length) { win.moveHomeChatTo(nearbyPeerId); return }
                                                            if (win.selectingHomeChats) { if (!accountGroup) win.chooseHomeChat(chatKey); return }
                                                            const pendingPhone = !(modelData.unread > 0) ? linkedChats.find(peer => peer.unread > 0) : null
                                                            win.enterNearby(pendingPhone ? pendingPhone.id : modelData.id)
                                                        }
                                                        onClicked: openOrSelect()
                                                        // Own both long-press stages with one stable pointer grab.
                                                        // Child avatar/menu remain above this pointer area. Ancestor
                                                        // SwipeView/Flickable can otherwise cancel the stationary hold
                                                        // before its timer, so own row gestures and forward scrolling.
                                                        MouseArea {
                                                            id: reorderGrab
                                                            objectName: "nearbyReorderGrab_" + peerRow.nearbyPeerId
                                                            anchors.fill: parent
                                                            z: 1
                                                            acceptedButtons: Qt.LeftButton
                                                            preventStealing: true
                                                            // One consistent deliberate hold on desktop and handheld.
                                                            pressAndHoldInterval: 650
                                                            property bool didHold: false
                                                            property bool wasChosen: false
                                                            property bool scrolling: false
                                                            property real pressY: 0
                                                            property real previousY: 0
                                                            property real lastTick: 0
                                                            property real velocity: 0
                                                            property bool startedAtTop: false
                                                            onPressed: mouse => {
                                                                didHold = false
                                                                scrolling = false
                                                                wasChosen = win.selectingHomeChats && peerRow.chosen
                                                                peopleList.cancelFlick()
                                                                pressY = reorderGrab.mapToItem(peopleList, mouse.x, mouse.y).y
                                                                previousY = pressY
                                                                lastTick = Date.now()
                                                                velocity = 0
                                                                startedAtTop = peopleList.atYBeginning
                                                            }
                                                            onPressAndHold: mouse => {
                                                                if (scrolling) return
                                                                didHold = true
                                                                if (peerRow.accountGroup || win.moveHomeChatId.length) return
                                                                if (wasChosen) peopleList.beginReorder(peerRow.nearbyPeerId,
                                                                    reorderGrab.mapToItem(peopleList, mouse.x, mouse.y).y)
                                                                else {
                                                                    win.selectingHomeChats = true
                                                                    if (!peerRow.chosen) win.chooseHomeChat(peerRow.chatKey)
                                                                    peopleList.revealSelectedId = peerRow.nearbyPeerId
                                                                    Qt.callLater(peopleList.revealSelectedRow)
                                                                }
                                                            }
                                                            onPositionChanged: mouse => {
                                                                const y = reorderGrab.mapToItem(peopleList, mouse.x, mouse.y).y
                                                                if (peopleList.dragId === peerRow.nearbyPeerId) {
                                                                    peopleList.dragY = y
                                                                    peopleList.updateDrag()
                                                                    return
                                                                }
                                                                if (!pressed || didHold) return
                                                                if (!scrolling && Math.abs(y - pressY) < 8) return
                                                                scrolling = true
                                                                const delta = y - previousY
                                                                const now = Date.now()
                                                                velocity = Math.max(-1800, Math.min(1800, delta * 1000 / Math.max(12, now - lastTick)))
                                                                previousY = y
                                                                lastTick = now
                                                                peopleList.contentY = Math.max(peopleList.originY,
                                                                    Math.min(peopleList.originY + Math.max(0, peopleList.contentHeight-peopleList.height),
                                                                        peopleList.contentY - delta))
                                                            }
                                                            onReleased: mouse => {
                                                                if (peopleList.dragId === peerRow.nearbyPeerId) peopleList.finishReorder()
                                                                else if (scrolling) {
                                                                    if (startedAtTop && previousY - pressY > 56 && peopleList.canPull)
                                                                        win.requestNearbyRefresh(false)
                                                                    else if (Math.abs(velocity) > 80 && Date.now() - lastTick < 100)
                                                                        peopleList.flick(0, velocity)
                                                                }
                                                            }
                                                            onCanceled: if (peopleList.dragId === peerRow.nearbyPeerId) peopleList.cancelReorder()
                                                            onClicked: mouse => {
                                                                if (!didHold && !scrolling) {
                                                                    peerRow.forceActiveFocus()
                                                                    peerRow.openOrSelect()
                                                                }
                                                            }
                                                        }
                                                        Keys.onPressed: event => {
                                                            if (event.key === Qt.Key_Escape && win.selectingHomeChats) {
                                                                peopleList.cancelReorder(); win.selectingHomeChats = false; win.selectedHomeChats = []; event.accepted = true
                                                            } else if (!accountGroup && event.key === Qt.Key_Space && (event.modifiers & Qt.ControlModifier)) {
                                                                win.selectingHomeChats = true; win.chooseHomeChat(chatKey); event.accepted = true
                                                            } else if (chosen && (event.modifiers & Qt.ControlModifier) && (event.key === Qt.Key_Up || event.key === Qt.Key_Down)) {
                                                                if (win.reorderNearby(index,index + (event.key === Qt.Key_Up ? -1 : 1))) win.saveNearbyRows()
                                                                event.accepted = true
                                                            }
                                                        }
                                                        TapHandler {
                                                            acceptedButtons: Qt.RightButton
                                                            onTapped: { if (!peerRow.accountGroup) peerRowContext.openFor(peerRow, peoplePane) }
                                                        }
                                                        NLConversationMenu {
                                                            id: peerRowContext
                                                            theme: win
                                                            NLConversationMenuItem { theme: win; text: qsTr("Mark as read"); onTriggered: win.markChatsRead([peerRow.chatKey]
                                                                .concat(peerRow.linkedChats.map(peer => "peer:" + peer.id))) }
                                                            NLConversationMenuItem { theme: win; text: qsTr("Mark as unread"); onTriggered: win.flagUnread(peerRow.chatKey) }
                                                        }
                                                        background: Rectangle {
                                                            radius: 13
                                                            color: peerRow.active || peerRow.chosen ? win.tone : ((peerRow.hovered || peerRow.down) ? win.raised : "transparent")
                                                            border.color: peerRow.visualFocus || peerRow.moveDestination ? win.accent : (peerRow.active ? win.divider : "transparent")
                                                            border.width: peerRow.visualFocus ? 2 : 1
                                                        }
                                                        Rectangle {
                                                            anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom
                                                            anchors.leftMargin: 5; anchors.rightMargin: 5
                                                            height: 1; color: win.divider
                                                        }
                                                        contentItem: RowLayout {
                                                            z: 2
                                                            spacing: 8
                                                            LabelText { text: peerRow.chosen ? "☑" : "☐"; visible: win.selectingHomeChats && !peerRow.accountGroup; color: win.accent }
                                                            Avatar {
                                                                person: peerRow.modelData.name
                                                                photo: peerRow.modelData.photo || ""
                                                                live: !!peerRow.modelData.online
                                                                roundPhoto: true
                                                                side: 34
                                                                TapHandler { enabled: !win.selectingHomeChats && !peerRow.accountGroup; onTapped: win.showPeerProfile(peerRow.modelData, true) }
                                                            }
                                                            ColumnLayout {
                                                                Layout.fillWidth: true
                                                                spacing: 2
                                                                LabelText { text: peerRow.modelData.name; font.weight: Font.DemiBold; Layout.fillWidth: true }
                                                                SmallText {
                                                                    text: win.previewConversation(peerRow.modelData, peerRow.chatKey)
                                                                    visible: text.length > 0
                                                                    maximumLineCount: 1
                                                                    elide: Text.ElideRight
                                                                    Layout.fillWidth: true
                                                                }
                                                            }
                                                            SmallText { text: qsTr("Move here"); visible: peerRow.moveDestination; color: win.accent }
                                                            ConversationPin { visible: peerRow.pinned && !win.moveHomeChatId.length; ink: win.accent }
                                                            SmallText { text: "●"; color: win.accent; visible: !!win.chatState(peerRow.chatKey).unread; Accessible.name: qsTr("Marked unread") }
                                                            CountBadge { count: peerRow.contactUnread }
                                                            AppIconAction {
                                                                id: nearbyChatMenuButton
                                                                visible: !win.selectingHomeChats && !peerRow.accountGroup
                                                                faceSize: 28
                                                                glyph: "menu"
                                                                Accessible.name: qsTr("Conversation options")
                                                                onClicked: peerRowContext.openFor(nearbyChatMenuButton, peoplePane)
                                                            }
                                                        }
                                                    }
                                                }

                                                SmallText {
                                                    visible: peopleList.count === 0 && !peopleList.armed
                                                    width: parent.width - 4
                                                    wrapMode: Text.WordWrap
                                                    text: win.lanPaused ? qsTr("Discovery paused.") : qsTr("Open Nearline on another device on this network.")
                                                }
                                                Rectangle {
                                                    objectName: "nearbyPullHint"
                                                    visible: peopleList.armed
                                                    anchors.top: parent.top
                                                    anchors.horizontalCenter: parent.horizontalCenter
                                                    width: Math.min(parent.width, pullLabel.implicitWidth + 26)
                                                    height: 26
                                                    radius: 13
                                                    color: win.raised
                                                    border.color: win.accent
                                                    LabelText {
                                                        id: pullLabel
                                                        anchors.centerIn: parent
                                                        text: qsTr("Release to refresh")
                                                        color: win.accent
                                                        font.pixelSize: 12
                                                    }
                                                }
                                            }
                                    }
                                }
                                Item {
                                    objectName: "homeRoomsPage"
                                    LayoutMirroring.enabled: win.rtl
                                    LayoutMirroring.childrenInherit: true
                                    ColumnLayout {
                                        anchors.fill: parent
                                        spacing: 5
                                            RowLayout {
                                                id: roomsSidebarHeader
                                                objectName: "roomsSidebarHeader"
                                                Layout.fillWidth: true
                                                Layout.minimumWidth: 0
                                                spacing: 6
                                                ColumnLayout {
                                                    Layout.fillWidth: true
                                                    Layout.minimumWidth: 0
                                                    spacing: 2
                                                    BadgeText { text: qsTr("LOCAL AND ONLINE"); Layout.fillWidth: true; elide: Text.ElideRight }
                                                    LabelText { text: qsTr("Rooms"); font.pixelSize: 22; font.weight: Font.DemiBold; Layout.fillWidth: true; elide: Text.ElideRight }
                                                }
                                            }
                                            Button {
                                                id: sidebarMentionLink
                                                objectName: "sidebarRoomMentions"
                                                Layout.alignment: Qt.AlignLeft
                                                implicitHeight: 32
                                                visible: !win.compact
                                                text: rooms.unreadMentions === 1 ? qsTr("1 mention") : qsTr("%1 mentions").arg(rooms.unreadMentions)
                                                background: Rectangle { radius: 5; color: "transparent"; border.color: sidebarMentionLink.visualFocus ? win.accent : "transparent" }
                                                contentItem: LabelText { text: sidebarMentionLink.text; color: win.accent; font.underline: true; verticalAlignment: Text.AlignVCenter }
                                                onClicked: roomWorkspace.openMentions()
                                            }
                                            Item {
                                                objectName: "sidebarRooms"
                                                Layout.fillWidth: true
                                                Layout.fillHeight: true
                                                Layout.minimumHeight: 31
                                                Layout.preferredHeight: 116
                                                ListView {
                                                    id: sidebarRoomList
                                                    anchors.fill: parent
                                                    clip: true
                                                    spacing: 1
                                                    model: win.sortedRooms
                                                    ScrollBar.vertical: ScrollBar { objectName: "homeRoomsScrollbar"; LayoutMirroring.enabled: false; anchors.right: parent.right }
                                                    delegate: Button {
                                                        id: sidebarRoom
                                                        required property var modelData
                                                        objectName: "sidebarRoomCard_" + modelData.id
                                                        width: ListView.view.width
                                                        height: 45
                                                        hoverEnabled: true
                                                        Accessible.name: (modelData.title || modelData.room) + (modelData.deviceHosted ? ", local room" : qsTr(", Internet room"))
                                                        readonly property string chatKey: "room:" + modelData.id
                                                        readonly property bool chosen: win.selectedHomeChats.indexOf(chatKey) >= 0
                                                        readonly property bool pinned: preferences.conversationPins.indexOf(chatKey) >= 0
                                                        onClicked: win.selectingHomeChats ? win.chooseHomeChat(chatKey) : win.switchRoom(modelData.id)
                                                        onPressAndHold: {
                                                            if (!win.selectingHomeChats || !chosen) {
                                                                win.selectingHomeChats = true
                                                                if (!chosen) win.chooseHomeChat(chatKey)
                                                            }
                                                        }
                                                        TapHandler { acceptedButtons: Qt.RightButton; onTapped: sidebarRoomContext.openFor(sidebarRoom, peoplePane) }
                                                        NLConversationMenu {
                                                            id: sidebarRoomContext
                                                            theme: win
                                                            NLConversationMenuItem { theme: win; text: qsTr("Mark as read"); onTriggered: win.markChatsRead([sidebarRoom.chatKey]) }
                                                            NLConversationMenuItem { theme: win; text: qsTr("Mark as unread"); onTriggered: win.flagUnread(sidebarRoom.chatKey) }
                                                        }
                                                        background: Rectangle {
                                                            radius: 11
                                                            color: sidebarRoom.hovered || sidebarRoom.chosen || sidebarRoom.modelData.id === win.openRoomId ? win.tone : "transparent"
                                                            border.color: sidebarRoom.visualFocus ? win.accent : "transparent"
                                                        }
                                                        Rectangle {
                                                            anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom
                                                            anchors.leftMargin: 5; anchors.rightMargin: 5
                                                            height: 1; color: win.divider
                                                        }
                                                        contentItem: RowLayout {
                                                            spacing: 7
                                                            LabelText { text: sidebarRoom.chosen ? "☑" : "☐"; visible: win.selectingHomeChats; color: win.accent }
                                                            SmallText { text: "#"; color: win.accent; Accessible.ignored: true }
                                                            ColumnLayout {
                                                                Layout.fillWidth: true
                                                                spacing: 1
                                                                LabelText {
                                                                    text: sidebarRoom.modelData.title || sidebarRoom.modelData.room
                                                                    font.weight: Font.DemiBold
                                                                    Layout.fillWidth: true
                                                                }
                                                                SmallText {
                                                                    text: win.previewConversation(sidebarRoom.modelData, sidebarRoom.chatKey)
                                                                        || (sidebarRoom.modelData.deviceHosted ? qsTr("Local room") : qsTr("Internet room"))
                                                                    maximumLineCount: 1
                                                                    elide: Text.ElideRight
                                                                    Layout.fillWidth: true
                                                                }
                                                            }
                                                            SmallText { text: "◆"; visible: sidebarRoom.pinned; color: win.accent; Accessible.ignored: true }
                                                            SmallText { text: "●"; color: win.accent; visible: !!win.chatState(sidebarRoom.chatKey).unread; Accessible.name: qsTr("Marked unread") }
                                                            CountBadge { count: sidebarRoom.modelData.homeUnread || 0 }
                                                            AppIconAction {
                                                                id: roomChatMenuButton
                                                                visible: !win.selectingHomeChats
                                                                faceSize: 28
                                                                glyph: "menu"
                                                                Accessible.name: qsTr("Conversation options")
                                                                onClicked: sidebarRoomContext.openFor(roomChatMenuButton, peoplePane)
                                                            }
                                                        }
                                                    }
                                                }
                                                SmallText {
                                                    visible: sidebarRoomList.count === 0
                                                    width: parent.width - 4
                                                    wrapMode: Text.WordWrap
                                                    text: qsTr("Join or create a room.")
                                                }
                                            }
                                    }
                                }
                            }

                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 4
                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 6
                                    Button {
                                        objectName: "editNameButton"
                                        visible: !win.compact || !win.conversationPageOpen
                                        text: qsTr("Edit your profile")
                                        Accessible.name: text
                                        Layout.fillWidth: true
                                        Layout.minimumWidth: 0
                                        implicitHeight: 49
                                        hoverEnabled: true
                                        onClicked: win.showSettings(4)
                                        background: Rectangle {
                                            color: parent.hovered || parent.visualFocus ? win.tone : win.raised
                                            border.color: parent.visualFocus ? win.accent : win.divider
                                            radius: 13
                                        }
                                        contentItem: RowLayout {
                                            spacing: 8
                                            Avatar {
                                                person: lanMesh.displayName
                                                photo: lanMesh.temporaryProfile ? lanMesh.temporaryProfilePhoto : preferences.profilePhoto
                                                side: 34
                                            }
                                            ColumnLayout {
                                                Layout.fillWidth: true
                                                Layout.minimumWidth: 0
                                                spacing: 2
                                                LabelText { text: lanMesh.displayName || qsTr("This device"); font.weight: Font.DemiBold; Layout.fillWidth: true; elide: Text.ElideRight }
                                                SmallText {
                                                    text: lanMesh.temporaryProfile ? qsTr("Temporary PC profile") : qsTr("Your profile")
                                                    Layout.fillWidth: true
                                                    elide: Text.ElideRight
                                                }
                                            }
                                            LabelText { text: "›"; color: win.accent; font.pixelSize: 20; Accessible.ignored: true }
                                        }
                                    }
                                    Button {
                                        objectName: "profileSharedFilesShortcut"
                                        Layout.minimumWidth: 44
                                        Layout.preferredWidth: 44
                                        Layout.maximumWidth: 44
                                        Layout.preferredHeight: 48
                                        hoverEnabled: true
                                        Accessible.name: qsTr("Edit my Shared Files")
                                        ToolTip.visible: hovered
                                        ToolTip.text: Accessible.name
                                        contentItem: SharedAreaIcon { ink: win.accent }
                                        background: Rectangle {
                                            color: parent.hovered || parent.visualFocus ? win.tone : win.raised
                                            border.color: parent.visualFocus ? win.accent : win.divider
                                            radius: 12
                                        }
                                        onClicked: win.openMySharedFiles()
                                    }
                                }
                                RowLayout {
                                    Layout.fillWidth: true
                                    Layout.leftMargin: 6
                                    Layout.rightMargin: 6
                                    spacing: 6
                                    SmallDot { live: !win.lanPaused }
                                    SmallText {
                                        Layout.fillWidth: true
                                        text: win.lanPaused ? qsTr("Nearby discovery paused")
                                            : win.nearbyOnlineContactCount + " nearby online"
                                    }
                                }
                            }
                        }
                    }

                    Rectangle {
                        visible: !win.compact
                        Layout.preferredWidth: 1
                        Layout.fillHeight: true
                        color: win.divider
                    }

                    Action {
                        // One action moves between the desktop sidebar and compact directory.
                        // A conversation header has its own Invite action, not another Join/Create.
                        parent: win.compact && win.roomWorkspaceVisible
                                ? roomWorkspace.directoryHeader : roomsSidebarHeader
                        objectName: "roomJoinOrCreate"
                        Layout.minimumWidth: 44
                        Layout.maximumWidth: win.compact ? Infinity : Math.floor(peoplePane.width * 0.53)
                        text: qsTr("Join / Create")
                        Accessible.name: qsTr("Join or create a room")
                        visible: win.compact && win.roomWorkspaceVisible
                                 ? !win.openRoomId.length
                                 : win.sidebarVisible && win.homeTab === 1
                        onClicked: win.openRoomConnection("main")
                    }

                    RoomWorkspace {
                        id: roomWorkspace
                        objectName: "roomWorkspace"
                        visible: win.roomWorkspaceVisible
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        app: win
                        hub: rooms
                        relay: rooms.active
                        voiceClient: voice
                        prefs: preferences
                        roomId: win.openRoomId
                        sidebarRoomDirectory: !win.compact
                        recording: attachments.recording
                        Layout.bottomMargin: win.keyboardLift
                        onConnectRequested: page => win.openRoomConnection(page)
                        onRoomRequested: roomId => win.switchRoom(roomId)
                        onDirectoryRequested: win.showRoomDirectory()
                        onDmRequested: peerId => win.enterPeer(peerId)
                        onAvatarRequested: peer => win.showPeerProfile(peer)
                        onInviteRequested: roomId => rooms.showInvite(roomId)
                        onLeaveRequested: (roomId, roomName, alreadyConfirmed) => {
                            if (alreadyConfirmed) win.leaveRoom(roomId)
                            else win.requestLeave(roomId, roomName)
                        }
                    }

                    Item {
                        id: directConversationPane
                        objectName: "conversationPane"
                        visible: !win.roomWorkspaceVisible && (!win.compact || win.mobileConversation)
                        Layout.fillWidth: true
                        Layout.fillHeight: true

                        FileDropTarget {
                            objectName: "conversationFileDrop"
                            anchors.fill: parent
                            z: 5
                            enabled: win.directFileDropTarget && !win.activeUnifiedGroup
                            accent: win.accent
                            surface: win.sidebar
                            hint: !win.canAttach ? qsTr("Open a conversation to attach files")
                                : win.activeAttachment || attachments.recording ? qsTr("Send or discard the current attachment first")
                                : qsTr("Drop up to %1 files. They won’t send until you choose Send.").arg(win.directFileCountLimit)
                            stageFiles: urls => win.stageDroppedFiles(urls)
                        }

                        AccountConversationPane {
                            id: unifiedPane
                            anchors.fill: parent
                            visible: !!win.activeUnifiedGroup
                            group: win.activeUnifiedGroup
                            theme: win
                            hub: lanMesh
                            preferences: win.wallpaperPreferences
                            active: visible && win.messageViewingAllowed && win.active
                            onBack: win.goBack()
                            onOpenAttachment: row => attachments.openInViewer(row)
                        }
                        ColumnLayout {
                            anchors.fill: parent
                            visible: !win.activeUnifiedGroup
                            enabled: visible
                            spacing: 0

                            Rectangle {
                                visible: win.selected || (win.compact && win.mobileConversation)
                                Layout.fillWidth: true
                                Layout.preferredHeight: win.compact ? 49 : 51
                                color: win.sidebar
                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: win.compact ? 5 : 12
                                    anchors.rightMargin: win.compact ? 5 : 12
                                    spacing: 5
                                    AppIconAction {
                                        objectName: "backToPeopleButton"
                                        glyph: "back"
                                        Accessible.name: win.myDevicesChat.length && win.activePeerId === win.myDevicesChat ? qsTr("Back to My Devices")
                                            : win.internetMode ? qsTr("Back to room") : qsTr("Back to nearby people")
                                        onClicked: win.goBack()
                                    }
                                    Button {
                                        objectName: "chatHeaderProfile"
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: 44
                                        hoverEnabled: true
                                        padding: 0
                                        Accessible.name: qsTr("Open profile for %1").arg(mesh.selectedPeerName)
                                        enabled: !!win.headerPeer
                                        background: Rectangle {
                                            color: parent.hovered || parent.visualFocus ? win.tone : "transparent"
                                            border.color: parent.visualFocus ? win.accent : "transparent"
                                            radius: 11
                                        }
                                        contentItem: RowLayout {
                                            spacing: 7
                                            Avatar {
                                                person: mesh.selectedPeerName
                                                photo: win.internetMode ? (win.headerPeer ? win.headerPeer.photo || "" : "")
                                                                        : win.nearbyHeaderPhoto
                                                live: win.selectedOnline
                                                side: 32
                                                roundPhoto: true
                                                photoObjectName: "chatHeaderProfileImage"
                                                Layout.preferredWidth: 32
                                                Layout.preferredHeight: 32
                                            }
                                            ColumnLayout {
                                                Layout.fillWidth: true
                                                spacing: 2
                                                LabelText { text: mesh.selectedPeerName || qsTr("Conversation"); font.pixelSize: 17; font.weight: Font.DemiBold; Layout.fillWidth: true }
                                                SmallText {
                                                    objectName: "chatHeaderPresence"
                                                    readonly property string connection: win.headerPeer ? win.headerPeer.connectionStatus || "" : ""
                                                    readonly property bool securityBlocked: !win.internetMode
                                                        && (connection === "identity-changed" || connection === "upgrade-required")
                                                    readonly property double lastSeen: Number(win.headerPeer ? win.headerPeer.lastSeenMs || 0 : 0)
                                                    text: securityBlocked ? win.nearbyStatus(connection)
                                                        : win.selectedOnline ? qsTr("Online")
                                                        : lastSeen > 0 ? qsTr("Last online: %1").arg(
                                                            Qt.formatDateTime(new Date(lastSeen), Qt.locale().dateTimeFormat(Locale.ShortFormat)))
                                                        : qsTr("Last online: unknown")
                                                    color: securityBlocked ? (win.dark ? "#ffac98" : "#973627") : win.hint
                                                    Layout.fillWidth: true
                                                }
                                            }
                                        }
                                        onClicked: win.showPeerProfile(win.headerPeer)
                                    }
                                    Button {
                                        id: privateShareButton
                                        readonly property bool pending: {
                                            const updated = externalSharedFiles.revision
                                            return visible && !!(win.mesh.externalShareState(win.activePeerId).pending)
                                        }
                                        objectName: "roomDirectSharedFiles"
                                        visible: win.selected && win.internetDirect && !!win.activeRoom && !win.activeRoom.deviceHosted
                                        Layout.preferredWidth: 44
                                        Layout.preferredHeight: 44
                                        hoverEnabled: true
                                        Accessible.name: qsTr("Shared Files with ") + mesh.selectedPeerName + (pending ? ", action waiting" : "")
                                        ToolTip.visible: hovered
                                        ToolTip.text: Accessible.name
                                        contentItem: SharedAreaIcon { ink: win.accent }
                                        background: Rectangle {
                                            color: privateShareButton.pending || parent.hovered || parent.visualFocus ? win.tone : win.raised
                                            border.color: privateShareButton.pending || parent.visualFocus ? win.accent : win.divider
                                            radius: 11
                                        }
                                        onClicked: {
                                            Qt.inputMethod.hide()
                                            externalSharedFiles.open()
                                        }
                                    }
                                    Action {
                                        text: qsTr("Call")
                                        visible: win.internetMode
                                        enabled: win.selectedOnline && win.relayReady && !win.voiceBusy && !attachments.recording
                                        objectName: "dialCallButton"
                                        Accessible.name: qsTr("Start voice call with ") + mesh.selectedPeerName
                                        onClicked: { Qt.inputMethod.hide(); voice.dial(win.activePeerId) }
                                    }
                                    Action {
                                        text: qsTr("Video")
                                        visible: win.internetMode && voice.videoSupported
                                        enabled: win.selectedOnline && win.relayReady && !win.voiceBusy && !attachments.recording
                                        objectName: "dialVideoButton"
                                        Accessible.name: qsTr("Start video call with ") + mesh.selectedPeerName
                                        onClicked: { Qt.inputMethod.hide(); voice.dialVideo(win.activePeerId) }
                                    }
                                    AppIconAction {
                                        id: conversationActions
                                        objectName: "conversationActions"
                                        visible: win.selected && (!win.internetMode || mesh.messages.length > 0)
                                        glyph: "menu"
                                        Accessible.name: qsTr("Conversation options")
                                        onClicked: conversationMenu.openFor(conversationActions, directConversationPane)
                                        NLConversationMenu {
                                            id: conversationMenu
                                            objectName: "conversationOverflowMenu"
                                            theme: win
                                            NLConversationMenuItem { theme: win; text: qsTr("Mark as read"); onTriggered: win.markChatsRead([win.directChatStateKey]) }
                                            NLConversationMenuItem { theme: win; text: qsTr("Mark as unread"); onTriggered: { win.flagUnread(win.directChatStateKey); win.goBack() } }
                                            NLConversationMenuItem { theme: win
                                                text: qsTr("Search in chat")
                                                onTriggered: directSearch.open()
                                            }
                                            NLConversationMenuItem { theme: win
                                                text: qsTr("Pinned messages")
                                                onTriggered: directPins.open()
                                            }
                                            NLConversationMenuItem { theme: win
                                                text: qsTr("Received files")
                                                onTriggered: win.openConversationFiles(false)
                                            }
                                            NLConversationMenuItem { theme: win
                                                text: qsTr("Clear chat…")
                                                enabled: mesh.messages.length > 0
                                                onTriggered: {
                                                    deleteChatSheet.peerId = win.activePeerId
                                                    deleteChatSheet.owner = win.mesh
                                                    deleteChatSheet.keepContact = true
                                                    deleteChatSheet.open()
                                                }
                                            }
                                            NLConversationMenuItem { theme: win
                                                text: qsTr("Delete chat…")
                                                onTriggered: {
                                                    deleteChatSheet.peerId = win.activePeerId
                                                    deleteChatSheet.owner = win.mesh
                                                    deleteChatSheet.keepContact = false
                                                    deleteChatSheet.open()
                                                }
                                            }
                                        }
                                    }
                                }
                                Rectangle { width: parent.width; height: 1; anchors.bottom: parent.bottom; color: win.divider }
                            }

                            MessageSelectionBar {
                                id: directSelection
                                Layout.fillWidth: true
                                app: win
                                conversation: directConversationPane.visible && win.selected ? win.conversationKey : ""
                                rows: win.messageData.map(row => Object.assign({}, row, {
                                    selectionBlocked: row.streamed && ["preparing", "queued", "sending", "failed", "canceled"].includes(row.delivery)
                                }))
                                deleteHere: id => win.internetMode ? win.relay.hideMessageHere(id, false) : lanMesh.hideMessageHere(id)
                                deleteEveryone: win.internetMode
                                    ? (win.relay.roomMessageMutation ? id => win.relay.mutateRoomMessage(id, false, "", true) : null)
                                    : (lanMesh.selectedPeerSupportsMutation ? id => lanMesh.deleteMessageForEveryone(id) : null)
                                asynchronous: win.internetMode
                                Connections {
                                    target: win.relay
                                    function onMessageDeleteFinished(id, ok, roomWide) {
                                        if (!roomWide) directSelection.complete(id, ok)
                                    }
                                }
                            }
                            Item {
                                id: directTimelineArea
                                Layout.fillWidth: true
                                Layout.fillHeight: true

                                ChatWallpaper {
                                    anchors.fill: parent
                                    preferences: win.wallpaperPreferences
                                    visible: win.selected
                                }

                                ListView {
                                    id: chatList
                                    readonly property var historyNavigation: directHistoryScroll
                                    objectName: "messageList"
                                    visible: win.selected && count > 0
                                    anchors.fill: parent
                                    anchors.leftMargin: win.compact ? 8 : 15
                                    anchors.rightMargin: win.compact ? 8 : 15
                                    topMargin: 7
                                    // Leave the last bubble clear of the floating jump control.
                                    bottomMargin: 52
                                    spacing: preferences.compactMessages ? 2 : 5
                                    opacity: directHistoryScroll.canShowTimeline ? 1 : 0
                                    model: directHistoryScroll.historyModel
                                    clip: true
                                    boundsBehavior: Flickable.StopAtBounds
                                    ScrollBar.vertical: ScrollBar { LayoutMirroring.enabled: false; anchors.right: parent.right }

                                    delegate: Item {
                                        id: messageRow
                                        required property var messageRowData
                                        readonly property var modelData: messageRowData
                                        readonly property bool outbound: !!modelData.outgoing
                                        readonly property bool pinned: !!modelData.pinnedLocal
                                        readonly property bool media: modelData.kind === "voice" || modelData.kind === "file"
                                        readonly property bool voice: modelData.kind === "voice"
                                        readonly property bool streamed: !!modelData.streamed
                                        readonly property bool streamUnfinished: streamed
                                            && ["preparing", "queued", "sending", "failed", "canceled"].indexOf(modelData.delivery) >= 0
                                        readonly property var transfer: streamed && modelData.delivery === "sending" && !win.internetMode
                                            ? localTransfers.tasks.find(task => task.active && task.id === modelData.messageId
                                                && task.peer === win.activePeerId)
                                            : null
                                        readonly property bool storedMedia: !!(modelData.data || modelData.archivePath || modelData.localCopy)
                                        readonly property bool supportsInteractions: win.internetMode
                                            ? !!win.relay.messageActivitySupported && win.relayReady
                                            : !!lanMesh.selectedPeerSupportsInteractions && win.selectedOnline
                                        width: chatList.width
                                        height: messageBody.implicitHeight + directDivider.height
                                        UnreadDivider {
                                            id: directDivider
                                            width: parent.width
                                            ink: win.accent
                                            visible: directHistoryScroll.unreadBoundary.length > 0
                                                && directHistoryScroll.unreadBoundary === messageRow.modelData.messageId
                                        }
                                        Accessible.role: media ? Accessible.Grouping : Accessible.StaticText
                                        Accessible.name: (outbound ? qsTr("You: ") : mesh.selectedPeerName + ": ") +
                                                         (media ? (voice ? qsTr("Voice note") : (modelData.name || qsTr("File"))) : modelData.text)
                                                         + (streamed ? ", " + (transfer ? transfer.status : modelData.transferResult || win.formattedDelivery(modelData, true) || qsTr("Transfer interrupted"))
                                                                     : outbound ? ", " + win.formattedDelivery(modelData, true) : "")

                                        Rectangle {
                                            anchors.fill: messageBody
                                            visible: directHistoryScroll.highlightedMessageId === messageRow.modelData.messageId
                                            z: 2
                                            radius: 11
                                            color: Qt.rgba(win.accent.r, win.accent.g, win.accent.b, 0.18)
                                            border.width: 2
                                            border.color: win.accent
                                        }
                                        ColumnLayout {
                                            id: messageBody
                                            enabled: !directSelection.active
                                            anchors.top: directDivider.bottom
                                            x: messageRow.outbound !== win.rtl ? parent.width - width - 4 : 0
                                            width: messageRow.media ? Math.min(parent.width * 0.86, 360) :
                                                   Math.min(parent.width * 0.79, 560, Math.max(66, messageLabel.implicitWidth + 22,
                                                       messageFooter.implicitWidth, textReactions.reactionRows.length ? 90 : 0))
                                            spacing: 1

                                            Rectangle {
                                                Layout.fillWidth: true
                                                visible: !messageRow.media
                                                implicitHeight: textBubble.implicitHeight + 12
                                                radius: 12
                                                color: messageRow.outbound ? win.tone : win.raised
                                                border.color: messageRow.pinned ? win.accent : win.divider
                                                ColumnLayout {
                                                    id: textBubble
                                                    anchors.fill: parent
                                                    anchors.leftMargin: 9
                                                    anchors.rightMargin: 9
                                                    anchors.topMargin: 6
                                                    anchors.bottomMargin: 6
                                                    spacing: 3
                                                    ReplyQuote {
                                                        visible: !!messageRow.modelData.replyTo
                                                        Layout.fillWidth: true
                                                        Layout.minimumWidth: 0
                                                        Layout.preferredWidth: visible ? 122 : 0
                                                        app: win
                                                        message: visible ? directHistoryScroll.displayedRows.find(row => row.messageId === messageRow.modelData.replyTo) || null : null
                                                        onNavigate: win.jumpConversationMessage(chatList, directHistoryScroll.displayedRows, messageRow.modelData.replyTo, true)
                                                    }
                                                    ExpandableMessageText {
                                                        id: messageLabel
                                                        Layout.fillWidth: true
                                                        Layout.minimumWidth: 0
                                                        app: win
                                                        historyController: directHistoryScroll
                                                        messageId: messageRow.modelData.messageId
                                                        bodyText: messageRow.modelData.text || ""
                                                        suffix: messageRow.modelData.messageEdited ? " · " + qsTr("Edited") : ""
                                                        textSize: preferences.chatFontSize
                                                        likeMessage: win.canQuickReact(false, messageRow.modelData)
                                                            ? () => win.quickMessageReaction(false, messageRow.modelData, "👍") : null
                                                    }
                                                    MessageInteractions {
                                                        id: textReactions
                                                        Layout.fillWidth: true
                                                        app: win
                                                        message: messageRow.modelData
                                                        peerName: win.mesh.selectedPeerName
                                                        removeOwnReaction: win.canQuickReact(false, messageRow.modelData)
                                                            ? () => win.quickMessageReaction(false, messageRow.modelData, "") : null
                                                    }
                                                }
                                            }
                                            Rectangle {
                                                visible: messageRow.media
                                                Layout.fillWidth: true
                                                implicitHeight: mediaDetails.implicitHeight + 14
                                                radius: 12
                                                color: messageRow.outbound ? win.tone : win.raised
                                                border.color: messageRow.pinned ? win.accent : win.divider
                                                ColumnLayout {
                                                    id: mediaDetails
                                                    anchors.fill: parent
                                                    anchors.margins: 7
                                                    spacing: 3
                                                    BadgeText {
                                                        Layout.fillWidth: true
                                                        text: messageRow.voice ? qsTr("VOICE NOTE")
                                                            : messageRow.modelData.sharedFile ? qsTr("SHARED FILE") : qsTr("FILE ATTACHMENT")
                                                    }
                                                    LabelText {
                                                        visible: !messageRow.voice
                                                        Layout.fillWidth: true
                                                        text: messageRow.modelData.name || qsTr("Attachment")
                                                    }
                                                    SmallText {
                                                        readonly property string sizeLabel: attachments.displaySize(messageRow.modelData)
                                                        visible: !messageRow.voice && (sizeLabel.length > 0 || !!messageRow.modelData.fileRemoved)
                                                        Layout.fillWidth: true
                                                        text: messageRow.modelData.fileRemoved
                                                            ? qsTr("File removed from this device") + (sizeLabel ? " · " + sizeLabel : "")
                                                            : sizeLabel
                                                    }
                                                    Action {
                                                        Layout.alignment: Qt.AlignLeft
                                                        visible: !messageRow.voice && messageRow.storedMedia && !messageRow.streamUnfinished
                                                        text: qsTr("Open")
                                                        Accessible.name: qsTr("Open ") + (messageRow.modelData.name || "attachment")
                                                        onClicked: attachments.openInViewer(messageRow.modelData)
                                                    }
                                                    SmallText {
                                                        visible: messageRow.streamed
                                                        Layout.fillWidth: true
                                                        wrapMode: Text.Wrap
                                                        text: !messageRow.streamed ? "" : messageRow.transfer
                                                            ? messageRow.transfer.status
                                                            : messageRow.modelData.transferResult || win.formattedDelivery(messageRow.modelData, true) || qsTr("Transfer interrupted")
                                                    }
                                                    Action {
                                                        Layout.alignment: Qt.AlignLeft
                                                        visible: messageRow.streamed && !win.internetMode
                                                            && !messageRow.modelData.outgoing && !messageRow.modelData.sharedFile
                                                            && !messageRow.modelData.fileRemoved
                                                            && messageRow.modelData.delivery === "failed" && !messageRow.transfer
                                                        text: qsTr("Retry ⟲")
                                                        Accessible.name: qsTr("Retry download")
                                                        onClicked: if (!localTransfers.retryIncoming(win.activePeerId, messageRow.modelData.messageId))
                                                            win.composerNotice = localTransfers.message || qsTr("This download cannot be retried.")
                                                    }
                                                    TransferProgress {
                                                        visible: !!messageRow.transfer && !messageRow.transfer.approve
                                                        Layout.fillWidth: true
                                                        appWindow: win
                                                        task: messageRow.transfer || ({})
                                                        onPauseRequested: paused => localTransfers.setPaused(task.id, paused)
                                                        onCancelRequested: localTransfers.cancel(task.id)
                                                    }
                                                    RowLayout {
                                                        visible: !!messageRow.transfer && !!messageRow.transfer.approve
                                                        Layout.fillWidth: true
                                                        Action {
                                                            text: qsTr("Accept")
                                                            onClicked: localTransfers.accept(messageRow.transfer.id)
                                                        }
                                                        Action {
                                                            text: qsTr("Decline")
                                                            onClicked: localTransfers.decline(messageRow.transfer.id)
                                                        }
                                                        Item { Layout.fillWidth: true }
                                                    }
                                                    VoiceNoteControls {
                                                        app: win
                                                        visible: messageRow.voice && messageRow.storedMedia
                                                        Layout.fillWidth: true
                                                        note: messageRow.modelData
                                                        playbackId: "note:" + win.conversationKey + ":" + messageRow.modelData.messageId
                                                        onMenuRequested: directMessageMenu.openCentered()
                                                    }
                                                    RowLayout {
                                                        visible: !!messageRow.modelData.canCancel
                                                        Layout.fillWidth: true
                                                        Action {
                                                            text: qsTr("Cancel send")
                                                            Accessible.name: qsTr("Cancel queued message")
                                                            onClicked: win.mesh.cancelQueuedMessage(messageRow.modelData.messageId)
                                                        }
                                                        Item { Layout.fillWidth: true }
                                                    }
                                                    MessageInteractions {
                                                        Layout.fillWidth: true
                                                        app: win
                                                        message: messageRow.modelData
                                                        peerName: win.mesh.selectedPeerName
                                                        removeOwnReaction: win.canQuickReact(false, messageRow.modelData)
                                                            ? () => win.quickMessageReaction(false, messageRow.modelData, "") : null
                                                    }
                                                }
                                            }
                                            RowLayout {
                                                id: messageFooter
                                                Layout.fillWidth: true
                                                visible: messageRow.pinned || messageMeta.text.length > 0
                                                spacing: 4
                                                ConversationPin {
                                                    visible: messageRow.pinned
                                                    ink: win.accent
                                                    Layout.preferredWidth: 14
                                                    Layout.preferredHeight: 14
                                                }
                                                SmallText {
                                                    visible: messageRow.pinned
                                                    text: qsTr("Pinned")
                                                    color: win.accent
                                                }
                                                SmallText {
                                                    id: messageMeta
                                                    Layout.fillWidth: true
                                                    horizontalAlignment: messageRow.outbound ? Text.AlignRight : Text.AlignLeft
                                                    visible: text.length > 0
                                                    text: [preferences.showMessageTime ? messageRow.modelData.time || "" : "", messageRow.outbound && !messageRow.streamUnfinished ? win.formattedDelivery(messageRow.modelData, false) : ""].filter(Boolean).join("  ·  ")
                                                    color: messageRow.modelData.delivery === "failed" ? (win.dark ? "#ffac98" : "#973627") : win.hint
                                                }
                                            }
                                        }
                                        MessageMenuTrigger {
                                            id: directMessageMenu
                                            z: 2
                                            selection: directSelection
                                            focusColor: win.accent
                                            anchors.fill: messageBody
                                            enabled: !messageRow.streamUnfinished
                                            messageId: messageRow.modelData.messageId || ""
                                            onMenuRequested: (messageId, position) => win.openMessageMenu(false, messageId, position)
                                        }
                                        ChatReadTracker {
                                            viewport: chatList
                                            row: messageRow
                                            messageId: messageRow.modelData.messageId || ""
                                            leadingInset: directDivider.height
                                            eligible: !win.activeUnifiedGroup && win.active && !messageRow.outbound && !messageRow.streamUnfinished
                                                      && !!messageRow.modelData.homeUnread
                                                      && win.messageViewingAllowed && directHistoryScroll.canTrackRead
                                            onViewed: directHistoryScroll.reportViewed(messageId)
                                        }
                                    }
                                }

                                ChatHistoryScroll {
                                    id: directHistoryScroll
                                    history: chatList
                                    conversation: win.conversationKey
                                    rows: win.messageData
                                    foreground: win.active && Qt.application.state === Qt.ApplicationActive
                                    base: win.raised
                                    ink: win.accent
                                    stroke: win.divider
                                    focusColor: win.accent
                                    onClicked: directAutoscroll.stop()
                                    onReadBatch: (targetConversation, ids) => {
                                        if (!win.activeUnifiedGroup && targetConversation === win.conversationKey && win.activePeerId.length)
                                            win.mesh.markVisibleRead(win.activePeerId, ids)
                                    }
                                }

                                ChatAutoscroll {
                                    id: directAutoscroll
                                    history: chatList
                                    conversation: directHistoryScroll.displayedConversation
                                    windowActive: win.active
                                    accent: win.accent
                                    surface: win.sidebar
                                }

                                ColumnLayout {
                                    visible: !win.selected || chatList.count === 0
                                    anchors.centerIn: parent
                                    width: Math.min(parent.width - 30, 430)
                                    spacing: 8

                                    Rectangle {
                                        Layout.alignment: Qt.AlignHCenter
                                        Layout.preferredWidth: Math.max(46, Math.min(80, parent.parent.height * 0.33))
                                        Layout.preferredHeight: Layout.preferredWidth
                                        radius: width * 0.27
                                        color: win.tone
                                        border.color: win.divider
                                        Accessible.ignored: true
                                        Text {
                                            anchors.centerIn: parent
                                            text: "N"
                                            color: win.accent
                                            font.pixelSize: parent.width * 0.51
                                            font.weight: Font.DemiBold
                                        }
                                    }
                                    BadgeText {
                                        Layout.fillWidth: true
                                        horizontalAlignment: Text.AlignHCenter
                                        text: win.internetMode ? qsTr("PRIVATE RELAY ROOM") : win.selected ? qsTr("DIRECT CONVERSATION") : qsTr("LOCAL ONLY")
                                    }
                                    LabelText {
                                        Layout.fillWidth: true
                                        horizontalAlignment: Text.AlignHCenter
                                        font.weight: Font.DemiBold
                                        font.pixelSize: win.compact ? 23 : 29
                                        wrapMode: Text.WordWrap
                                        text: win.selected ? (win.selectedOnline ? qsTr("Say hello.") : qsTr("This person is offline.")) : (win.internetMode ? qsTr("Start an internet chat.") : qsTr("Start a nearby chat."))
                                    }
                                    SmallText {
                                        Layout.fillWidth: true
                                        horizontalAlignment: Text.AlignHCenter
                                        font.pixelSize: 14
                                        wrapMode: Text.WordWrap
                                        text: win.selected
                                              ? (win.selectedOnline ? qsTr("Your first message starts the conversation.")
                                                 : win.internetMode ? qsTr("You can write a draft while you wait for them to come back.")
                                                 : qsTr("Messages will queue here and send when you and this person reconnect."))
                                              : (win.internetMode ? qsTr("Pick a person from the list to chat through your relay.") : qsTr("Pick a person from the list to talk directly over your local network."))
                                    }
                                }
                            }

                            AttachmentUploadStatus {
                                Layout.fillWidth: true
                                Layout.leftMargin: 14
                                Layout.rightMargin: 14
                                Layout.bottomMargin: 5
                                upload: win.mesh.attachmentUpload
                                destination: win.activePeerId
                                ink: win.hint
                                accent: win.accent
                                track: win.divider
                            }

                            LabelText {
                                visible: win.selected && (win.composerNotice.length > 0 || attachments.statusText.length > 0)
                                objectName: "composerNotice"
                                Layout.fillWidth: true
                                Layout.leftMargin: win.compact ? 11 : 17
                                Layout.rightMargin: win.compact ? 11 : 17
                                Layout.bottomMargin: 6
                                wrapMode: Text.WordWrap
                                color: win.dark ? "#ffac98" : "#973627"
                                text: win.composerNotice || attachments.statusText
                            }
                            Action {
                                Layout.alignment: Qt.AlignRight
                                visible: win.selected && !win.composerNotice.length && attachments.statusDismissible
                                text: qsTr("Dismiss")
                                Accessible.name: qsTr("Dismiss audio notice")
                                onClicked: attachments.dismissStatus()
                            }
                            Action {
                                Layout.alignment: Qt.AlignRight
                                visible: win.selected && attachments.microphoneNeedsSettings
                                text: qsTr("Open microphone settings")
                                onClicked: attachments.openMicrophoneSettings()
                            }
                            Rectangle {
                                visible: win.selected
                                Layout.fillWidth: true
                                Layout.preferredHeight: composerStack.implicitHeight + 8
                                color: win.sidebar
                                Rectangle { width: parent.width; height: 1; color: win.divider }
                                ColumnLayout {
                                    id: composerStack
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.verticalCenter: parent.verticalCenter
                                    anchors.leftMargin: win.compact ? 4 : 9
                                    anchors.rightMargin: win.compact ? 4 : 9
                                    spacing: 4

                                    RowLayout {
                                        visible: !!win.activeReplyDraft
                                        Layout.fillWidth: true
                                        ReplyQuote {
                                            Layout.fillWidth: true
                                            app: win
                                            message: win.activeReplyDraft
                                            onNavigate: win.jumpConversationMessage(chatList, directHistoryScroll.displayedRows, win.activeReplyDraft.messageId, true)
                                        }
                                        AppIconAction {
                                            glyph: "close"
                                            Accessible.name: qsTr("Cancel reply")
                                            onClicked: win.clearDirectReply()
                                        }
                                    }

                                    RowLayout {
                                        visible: win.ownsDirectAttachment && (!!win.activeAttachment || attachments.recording)
                                        Layout.fillWidth: true
                                        spacing: 3
                                        AppIconAction {
                                            objectName: "discardAttachmentButton"
                                            glyph: attachments.recording ? "close" : "trash"
                                            faceSize: 28
                                            ink: win.discardInk
                                            Accessible.name: attachments.recording ? qsTr("Cancel recording")
                                                : win.activeAttachment && win.activeAttachment.kind === "voice"
                                                  ? qsTr("Discard voice note") : qsTr("Discard attachment")
                                            onClicked: { win.clearAttachment(); win.composerNotice = "" }
                                        }
                                        SmallText {
                                            visible: attachments.recording
                                            Layout.fillWidth: true
                                            text: qsTr("Recording · %1").arg(win.formattedDuration(attachments.recordingSeconds))
                                        }
                                        Image {
                                            source: (win.activeAttachment && win.activeAttachment.clipboardPreview) || ""
                                            visible: source.toString().length > 0
                                            Layout.preferredWidth: 42
                                            Layout.preferredHeight: 36
                                            sourceSize: Qt.size(84, 72)
                                            fillMode: Image.PreserveAspectFit
                                            cache: false
                                        }
                                        SmallText {
                                            visible: !!win.activeAttachment
                                            Layout.fillWidth: true
                                            text: !win.activeAttachment ? "" : win.fileBatch.length > 1
                                                  ? qsTr("%1 files staged").arg(win.fileBatch.length) :
                                                  win.activeAttachment.kind === "voice" ? qsTr("Voice note") : win.activeAttachment.name
                                        }
                                        Action {
                                            objectName: "expandStagedFiles"
                                            visible: win.fileBatch.length > 0 && !!win.activeAttachment
                                                && win.activeAttachment.kind !== "voice"
                                            text: "⌄"
                                            Accessible.name: qsTr("Review staged files")
                                            onClicked: directBatchReview.present(win.fileBatch, win.conversationKey, true)
                                        }
                                        AppIconAction {
                                            visible: !!win.activeAttachment && win.activeAttachment.kind === "voice"
                                            faceSize: 28
                                            glyph: win.voicePreviewActive && attachments.playbackState === "playing" ? "pause" : "play"
                                            Accessible.name: glyph === "pause" ? qsTr("Pause voice note preview") : qsTr("Play voice note preview")
                                            onClicked: attachments.play(win.activeAttachment)
                                        }
                                        Action {
                                            visible: !!win.activeAttachment && win.activeAttachment.kind === "voice"
                                            text: qsTr("Save as")
                                            onClicked: win.saveAttachment(win.activeAttachment)
                                        }
                                        AppIconAction {
                                            visible: !!win.activeAttachment && win.activeAttachment.kind === "voice" && win.voicePreviewActive
                                            faceSize: 28
                                            glyph: "stop"
                                            Accessible.name: qsTr("Stop voice note preview")
                                            onClicked: attachments.clearPlayback()
                                        }
                                    }

                                    RowLayout {
                                        Layout.fillWidth: true
                                        spacing: 3
                                        Rectangle {
                                            Layout.fillWidth: true
                                            Layout.preferredHeight: Math.max(44, Math.min(120, composer.implicitHeight) + 2)
                                            color: win.raised
                                            radius: 14
                                            border.color: composer.activeFocus ? win.accent : win.divider
                                            border.width: composer.activeFocus ? 2 : 1
                                            RowLayout {
                                                anchors.fill: parent
                                                anchors.margins: 1
                                                spacing: 0
                                                AppIconAction {
                                                    objectName: "attachFileButton"
                                                    visible: !win.activeAttachment && !attachments.audioCaptureBusy
                                                    glyph: "clip"
                                                    Accessible.name: qsTr("Attach files")
                                                    enabled: win.canAttach
                                                    onClicked: win.chooseFile()
                                                }
                                                ScrollView {
                                                    id: composerScroll
                                                    Layout.fillWidth: true
                                                    Layout.preferredHeight: Math.min(120, composer.implicitHeight)
                                                    clip: true
                                                    contentWidth: availableWidth
                                                    ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                                                    ScrollBar.vertical.policy: ScrollBar.AsNeeded
                                                    function followCursor() {
                                                        if (!contentItem || !composer) return
                                                        const y = composer.cursorRectangle.y
                                                        const bottom = y + composer.cursorRectangle.height + composer.bottomPadding
                                                        if (y < contentItem.contentY) contentItem.contentY = Math.max(0, y - composer.topPadding)
                                                        else if (bottom > contentItem.contentY + availableHeight) contentItem.contentY = Math.max(0, bottom - availableHeight)
                                                    }
                                                    TextArea {
                                                        id: composer
                                                        textFormat: TextEdit.PlainText
                                                        wrapMode: TextEdit.Wrap
                                                        selectByKeyboard: true
                                                        onCursorRectangleChanged: composerScroll.followCursor()
                                                        selectByMouse: true
                                                        persistentSelection: true
                                                        onTextChanged: { win.composerNotice = ""; win.stash() }
                                                        Keys.onShortcutOverride: event => {
                                                            if (event.matches(StandardKey.Paste)) event.accepted = true
                                                        }
                                                        Keys.onPressed: event => {
                                                            if (event.matches(StandardKey.Paste)) { directEditing.paste(); event.accepted = true }
                                                            else if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
                                                                     && !(event.modifiers & Qt.ShiftModifier) && preferences.sendOnEnter) {
                                                                event.accepted = true
                                                                win.sendFromComposer()
                                                            }
                                                        }
                                                        ComposerEditingMenu {
                                                            id: directEditing
                                                            field: composer
                                                            app: win
                                                            pastePhoto: win.pasteComposerPhoto
                                                        }
                                                        objectName: "messageInput"
                                                        implicitHeight: Math.max(42, contentHeight + topPadding + bottomPadding + 3)
                                                        enabled: win.selected
                                                        placeholderText: win.canSendText && (win.internetMode || win.selectedOnline) ? qsTr("Write a message")
                                                                         : win.internetMode ? qsTr("Write a draft") : qsTr("Write a message to queue")
                                                        Accessible.name: qsTr("Message")
                                                        color: win.ink
                                                        placeholderTextColor: win.hint
                                                        selectionColor: win.accent
                                                        selectedTextColor: win.accentInk
                                                        font.pixelSize: preferences.chatFontSize

                                                        leftPadding: 6
                                                        rightPadding: 6
                                                        background: Item {}

                                                        onPreeditTextChanged: {
                                                            if (win.pendingComposerSend.length && !preeditText.length)
                                                                Qt.callLater(win.finishPendingComposer)
                                                        }
                                                    }
                                                }
                                                AppIconAction {
                                                    objectName: "recordVoiceButton"
                                                    visible: !win.activeAttachment
                                                    glyph: attachments.recording ? "stop" : "mic"
                                                    Accessible.name: attachments.recording ? qsTr("Finish recording voice note") : qsTr("Record voice note")
                                                    enabled: !win.pendingVoiceSend.length
                                                        && (attachments.recording || (win.canAttach && !win.voiceBusy && !attachments.audioCaptureBusy))
                                                    onClicked: win.tapRecord()
                                                }
                                            }
                                        }
                                        AppIconAction {
                                            objectName: "sendButton"
                                            glyph: "send"
                                            Accessible.name: win.ownsDirectAttachment && (attachments.recording
                                                || (win.activeAttachment && win.activeAttachment.kind === "voice")) ? qsTr("Send voice note")
                                                : win.ownsDirectAttachment && win.activeAttachment ? qsTr("Send attachment") : qsTr("Send message")
                                            base: win.accent
                                            stroke: win.accent
                                            ink: win.accentInk
                                            focusPolicy: win.handheld ? Qt.TabFocus : Qt.StrongFocus
                                            enabled: !win.pendingVoiceSend.length
                                                && (win.ownsDirectAttachment && (attachments.recording || win.activeAttachment)
                                                    ? win.canAttach : win.canSendText
                                                      && (composer.text.trim().length > 0 || composer.preeditText.trim().length > 0))
                                            onClicked: win.sendFromComposer()
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }

            RowLayout {
                visible: !win.compact && !win.conversationPageOpen
                Layout.fillWidth: true
                spacing: 7
                SmallDot { live: win.someoneNearby }
                SmallText { Layout.fillWidth: true; text: mesh.statusText || qsTr("Nearline is looking for nearby devices.") }
                SmallText { text: win.internetMode ? (win.activeRoom && win.activeRoom.deviceHosted ? qsTr("VIA PRIVATE DEVICE HOST") : qsTr("VIA HTTPS RELAY")) : qsTr("DIRECT DEVICE-TO-DEVICE"); font.letterSpacing: 0.9 }
            }
        }
    }

    ImportantToast {
        id: importantToast
        parent: accountSheet.opened && accountSheet.docked ? accountSheet.toastViewport
            : win.roomWorkspaceVisible && win.openRoomId.length ? roomWorkspace.toastViewport
            : win.selected && win.conversationPageOpen && !win.activeUnifiedGroup ? directTimelineArea : appShell
        anchors.bottom: parent.bottom
        anchors.bottomMargin: parent === appShell ? 28 : 10
        x: {
            const center = parent.mapFromItem(win.contentItem, win.width / 2, 0).x
            return Math.max(12, Math.min(parent.width - width - 12, Math.round(center - width / 2)))
        }
        width: Math.min(510, Math.max(0, parent.width - 24))
        z: 8
        entries: notices.entries
        inlineError: deviceConnections.opened ? deviceConnections.latestError : ""
        windowReady: win.active && !win.needsProfile && !noticeSheet.opened && !settings.opened
                     && (!accountSheet.opened || accountSheet.docked)
                     && !localFiles.opened && !inviteSheet.opened && !peerProfileSheet.opened
        ink: win.ink
        surface: win.raised
        accent: win.accent
    }

    function openName(firstRun) {
        nameField.text = lanMesh.savedDisplayName
        nameSheet.requiredSetup = firstRun === true || win.needsProfile
        nameSheet.fieldError = ""
        nameSheet.photoError = ""
        preferences.beginProfileEdit()
        nameSheet.open()
        if (!nameSheet.requiredSetup) {
            nameField.forceActiveFocus()
            nameField.selectAll()
        }
    }
    function saveName() {
        const candidate = lanMesh.normalizedDisplayName(nameField.text)
        if (!candidate.length) {
            nameSheet.fieldError = qsTr("Enter a display name to continue.")
            nameField.forceActiveFocus()
            return
        }
        if (!preferences.saveProfilePhoto()) {
            nameSheet.photoError = qsTr("Could not save your photo on this device. Try another image or continue without one.")
            return
        }
        const wasRequired = nameSheet.requiredSetup
        lanMesh.displayName = candidate
        nameSheet.close()
        Qt.inputMethod.hide()
        if (wasRequired) {
            lanMesh.active = !win.lanPaused
            Qt.callLater(win.checkPendingInvite)
        }
    }

    component Sheet: Popup {
        width: Math.min(430, win.width - 26)
        padding: 18
        x: Math.round((win.width - width) / 2)
        y: Math.max(8, Math.round((win.height - win.keyboardLift - height) / 2))
        modal: true
        focus: true
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        background: Rectangle {
            radius: 20
            color: win.sidebar
            border.color: win.divider
        }
        Overlay.modal: Rectangle { color: "#990c100e" }
    }
    Sheet {
        id: deleteChatSheet
        objectName: "deleteChatSheet"
        property string peerId: ""
        property var owner: null
        property bool keepContact: false
        implicitHeight: deleteChatContent.implicitHeight + 2 * padding
        contentItem: ColumnLayout {
            id: deleteChatContent
            spacing: 10
            LabelText { text: deleteChatSheet.keepContact ? qsTr("Clear this chat?") : qsTr("Delete this chat?"); font.pixelSize: 19; font.bold: true; Layout.fillWidth: true }
            SmallText {
                text: deleteChatSheet.keepContact
                      ? qsTr("Clear messages and private attachments on this device and cancel queued sends. The conversation, the other person’s copy, and separately saved files are kept.")
                      : (win.internetMode
                           ? qsTr("Remove this conversation’s history and private attachments on this device. The other person’s copy and separately saved files are kept.")
                           : qsTr("Remove this conversation from your chat list, delete its local history and private attachments, and cancel queued messages. The other person’s copy and separately saved files are kept."))
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                Action { text: qsTr("Keep chat"); onClicked: deleteChatSheet.close() }
                Action {
                    text: deleteChatSheet.keepContact ? qsTr("Clear chat") : qsTr("Delete chat")
                    objectName: deleteChatSheet.keepContact ? "confirmClearChatButton" : "confirmDeleteChatButton"
                    onClicked: {
                        if (deleteChatSheet.owner === win.mesh && deleteChatSheet.peerId === win.activePeerId) {
                            const deletedDraft = win.conversationKey
                            if (attachments.playbackKey !== "@draft") attachments.clearPlayback()
                            if (deleteChatSheet.keepContact) {
                                if (!win.mesh.clearSelectedChat()) {
                                    win.composerNotice = qsTr("Could not clear the local chat.")
                                } else if (!win.internetMode) {
                                    localTransfers.cancelChatOffers(deleteChatSheet.peerId)
                                }
                            } else if (!win.mesh.deleteSelectedChat()) {
                                win.composerNotice = qsTr("Could not delete the local chat.")
                            } else {
                                if (!win.internetMode) localTransfers.cancelChatOffers(deleteChatSheet.peerId)
                                preferences.saveConversationDraft(win.internetMode
                                    ? "roomPeer:" + deletedDraft : "peer:" + deleteChatSheet.peerId, "")
                                composer.clear()
                                win.draftPeer = ""
                                win.clearAttachment()
                                attachments.clearPlayback()
                                win.leaveConversation()
                            }
                        }
                        deleteChatSheet.close()
                    }
                }
            }
        }
        onClosed: owner = null
    }
    Sheet {
        id: nameSheet
        objectName: "nameSheet"
        property bool requiredSetup: false
        property string fieldError: ""
        property string photoError: ""
        closePolicy: requiredSetup ? Popup.NoAutoClose : Popup.CloseOnEscape | Popup.CloseOnPressOutside
        height: Math.min(profileFields.implicitHeight + 2 * padding, Math.max(92, win.height - win.keyboardLift - 16))
        onClosed: preferences.beginProfileEdit()
        function revealNameField() {
            if (!nameField.activeFocus || !profileScroll.contentItem) return
            const view = profileScroll.contentItem
            const bottom = nameField.y + nameField.height + 8
            view.contentY = Math.max(0, Math.min(bottom - view.height, profileFields.height - view.height))
        }
        contentItem: ScrollView {
            id: profileScroll
            clip: true
            contentWidth: availableWidth
            contentHeight: profileFields.implicitHeight
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
            onHeightChanged: Qt.callLater(nameSheet.revealNameField)
            ColumnLayout {
                id: profileFields
                width: profileScroll.availableWidth
                spacing: 10
                BadgeText { text: nameSheet.requiredSetup ? qsTr("GET STARTED") : qsTr("YOUR DEVICE"); Layout.fillWidth: true }
                LabelText {
                    text: nameSheet.requiredSetup ? qsTr("Welcome to Nearline") : qsTr("Your profile")
                    font.pixelSize: 23
                    font.weight: Font.DemiBold
                    Layout.fillWidth: true
                }
                SmallText {
                    visible: lanMesh.temporaryProfile
                    objectName: "temporaryPcProfileNotice"
                    text: qsTr("Temporary PC profile: %1. Your saved name and photo return when the PC disconnects. Changes below are saved only on this device.").arg(lanMesh.displayName)
                    wrapMode: Text.WordWrap
                    Layout.fillWidth: true
                }
                SmallText { text: qsTr("Choose the name people will see in chats."); wrapMode: Text.WordWrap; Layout.fillWidth: true }
                TextField {
                    id: nameField
                    objectName: "displayNameInput"
                    Accessible.name: qsTr("Display name")
                    placeholderText: qsTr("Display name")
                    placeholderTextColor: win.hint
                    Layout.fillWidth: true
                    implicitHeight: 46
                    leftPadding: 12
                    rightPadding: 12
                    color: win.ink
                    maximumLength: 40
                    background: Rectangle {
                        radius: 10
                        color: win.raised
                        border.color: nameSheet.fieldError ? (win.dark ? "#ffa9a2" : "#b12428")
                            : nameField.activeFocus ? win.accent : win.divider
                    }
                    onAccepted: win.saveName()
                    onTextEdited: nameSheet.fieldError = ""
                    onActiveFocusChanged: Qt.callLater(nameSheet.revealNameField)
                }
                SmallText {
                    text: nameSheet.fieldError
                    color: win.dark ? "#ffa9a2" : "#b12428"
                    visible: text.length > 0
                    wrapMode: Text.WordWrap
                    Layout.fillWidth: true
                }
                RowLayout {
                    Layout.fillWidth: true
                    Avatar {
                        objectName: "profilePhotoPreview"
                        person: nameField.text.trim()
                        photo: preferences.draftProfilePhoto
                        side: 52
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 3
                        SmallText { text: qsTr("Photo · optional"); Layout.fillWidth: true; font.weight: Font.DemiBold }
                        SmallText { text: qsTr("If added, it is visible to nearby peers and in joined rooms."); wrapMode: Text.WordWrap; Layout.fillWidth: true }
                    }
                    Action {
                        objectName: "chooseProfilePhoto"
                        text: qsTr("Choose photo")
                        onClicked: {
                            Qt.inputMethod.hide()
                            profilePhotoDialog.open()
                        }
                    }
                }
                Action {
                    objectName: "removeProfilePhoto"
                    visible: preferences.draftProfilePhoto.toString().length > 0
                    text: qsTr("Remove photo")
                    onClicked: {
                        preferences.removeProfilePhoto()
                        nameSheet.photoError = ""
                    }
                }
                SmallText {
                    text: nameSheet.photoError
                    color: win.dark ? "#ffa9a2" : "#b12428"
                    visible: text.length > 0
                    wrapMode: Text.WordWrap
                    Layout.fillWidth: true
                }
                LabelText {
                    visible: !nameSheet.requiredSetup
                    Layout.fillWidth: true
                    text: qsTr("Devices")
                    font.weight: Font.DemiBold
                }
                RowLayout {
                    visible: !nameSheet.requiredSetup
                    Layout.fillWidth: true
                    Action {
                        visible: !win.handheld
                        text: qsTr("Add a device")
                        onClicked: { nameSheet.close(); localPairingSheet.open() }
                    }
                    Action {
                        text: qsTr("My Devices")
                        onClicked: { nameSheet.close(); localPairingSheet.open() }
                    }
                }
                Action {
                    text: qsTr("Restore from backup")
                    objectName: "restoreFromWelcome"
                    Layout.fillWidth: true
                    visible: nameSheet.requiredSetup
                    onClicked: { Qt.inputMethod.hide(); backupSheet.openRestore() }
                }
                RowLayout {
                    enabled: !accountBackup.pending
                    Layout.fillWidth: true
                    Item { Layout.fillWidth: true }
                    Action { text: qsTr("Cancel"); visible: !nameSheet.requiredSetup; onClicked: nameSheet.close() }
                    AccentAction {
                        text: nameSheet.requiredSetup ? qsTr("Continue") : qsTr("Save")
                        objectName: "saveDisplayName"
                        onClicked: win.saveName()
                    }
                }
            }
        }
    }
    AccountBackupSheet {
        id: backupSheet
        appWindow: win
        tools: accountBackup
    }
    function openAccountBackup() { backupSheet.open() }
    FileDialog {
        id: profilePhotoDialog
        objectName: "profilePhotoDialog"
        title: qsTr("Choose a profile photo")
        fileMode: FileDialog.OpenFile
        nameFilters: [qsTr("Images (*.jpg *.jpeg *.png)")]
        onAccepted: {
            if (!nameSheet.opened) return
            nameSheet.photoError = preferences.chooseProfilePhoto(selectedFile) ? ""
                : qsTr("Choose a readable JPEG or PNG image up to 12 MiB.")
        }
    }
    function canQuickReact(roomWide, row) {
        if (!row || !row.messageId || !win.messageViewingAllowed || messageReaction.opened
                || roomWide !== win.roomWorkspaceVisible) return false
        if (row.outgoing && !["sent", "accepted", "read"].includes(row.delivery)) return false
        return roomWide || win.internetMode
            ? win.relayReady && !!win.relay.messageActivitySupported
            : !win.lanPaused && !!lanMesh.selectedPeerSupportsInteractions
    }
    function quickMessageReaction(roomWide, row, emoji) {
        if (!canQuickReact(roomWide, row)) return false
        const current = (row.reactions || []).find(item => item.reactedByMe)
        const mine = current ? current.emoji : row.myReaction || ""
        if (mine === emoji) return true
        return roomWide || win.internetMode
            ? win.relay.setMessageReaction(row.messageId, emoji, roomWide)
            : lanMesh.react(row.messageId, emoji)
    }
    function openMessageMenu(roomWide, messageId, position) {
        if (!win.messageViewingAllowed || messageReaction.opened || !messageId) return
        if (roomWide !== win.roomWorkspaceVisible) return
        messageReaction.roomWide = roomWide
        messageReaction.openFor(messageId, position)
    }
    ReactionPicker {
        id: messageReaction
        property bool roomWide: false
        app: win
        contextKey: roomWide ? (win.roomWorkspaceVisible && win.openRoomId.length ? "room:" + win.openRoomId : "")
                             : !win.roomWorkspaceVisible && win.conversationKey.length ? "direct:" + win.conversationKey : ""
        messages: roomWide ? (win.relay.roomMessages || []) : win.messageData
        peerName: roomWide ? "" : win.mesh.selectedPeerName
        messageSelection: roomWide ? roomWorkspace.messageSelection : directSelection
        copyText: text => notices.copyText(text)
        replyToMessage: row => roomWide ? roomWorkspace.chooseReply(row) : win.chooseDirectReply(row)
        forwardSenderName: row => row.outgoing ? (roomWide ? win.relay.displayName : win.mesh.displayName)
            : roomWide ? row.senderName : win.mesh.selectedPeerName
        forwardMessage: (row, sender) => win.openForwardChooser(row, sender)
        saveAttachment: payload => win.saveAttachment(payload)
        openWithAttachment: win.nativeFileChooser ? (row => attachments.openWith(row)) : null
        quickSaveAttachment: payload => attachments.quickSave(payload)
        quickSaveLabel: payload => attachments.quickSaveLabel(payload)
        setPinned: (id, value) => (roomWide || win.internetMode)
            ? win.relay.setMessagePinnedHere(id, value, roomWide) : lanMesh.setMessagePinnedHere(id, value)
        isSharedPin: row => roomWorkspace.sharedPin(row)
        setSharedPin: roomWide && win.relay.roomAdministration && (win.relay.roomOwner || win.relay.roomModerator)
            ? (row, value) => win.relay.roomAdmin(value ? "pin" : "unpin", {sender: row.activityAuthor, message: row.messageId}) : null
        deleteHere: id => (roomWide || win.internetMode)
            ? win.relay.hideMessageHere(id, roomWide) : lanMesh.hideMessageHere(id)
        editForEveryone: (roomWide || win.internetMode)
            ? (win.relay.roomMessageMutation ? (id, value) => win.relay.mutateRoomMessage(id, roomWide, value, false) : null)
            : (lanMesh.selectedPeerSupportsMutation ? (id, value) => lanMesh.editMessageForEveryone(id, value) : null)
        deleteForEveryone: (roomWide || win.internetMode)
            ? (win.relay.roomMessageMutation ? id => win.relay.mutateRoomMessage(id, roomWide, "", true) : null)
            : (lanMesh.selectedPeerSupportsMutation ? id => lanMesh.deleteMessageForEveryone(id) : null)
        blockedReason: {
            if (roomWide || win.internetMode) {
                if (!win.relayReady) return qsTr("Reconnect to the room to react.")
                return win.relay.messageActivitySupported ? "" : qsTr("This room server does not support reactions yet.")
            }
            if (win.lanPaused) return qsTr("Resume nearby discovery to react.")
            // Nearby can queue a reaction for a known compatible peer.
            if (lanMesh.selectedPeerSupportsInteractions) return ""
            return win.selectedOnline ? qsTr("The other device needs a Nearline update to receive reactions.")
                                      : qsTr("Reconnect to the other device before reacting.")
        }
        submitReaction: (messageId, emoji) => (roomWide || win.internetMode)
            ? win.relay.setMessageReaction(messageId, emoji, roomWide) : lanMesh.react(messageId, emoji)
    }
    Connections {
        target: win.relay
        function onRoomMessageMutationFinished(ok, roomWide) {
            if (!ok && !roomWide) win.composerNotice = qsTr("The Room could not change this message. Older messages may be outside the edit window.")
        }
    }
    function jumpConversationMessage(view, rows, messageId, highlightReply) {
        const index = (rows || []).findIndex(row => (row.messageId || row.id) === messageId)
        if (index < 0 || !view || !view.visible) return false
        if (highlightReply && view.historyNavigation)
            return view.historyNavigation.jumpToReply(messageId, index)
        view.cancelFlick()
        view.forceLayout()
        view.positionViewAtIndex(index, ListView.Center)
        return true
    }
    ConversationBrowser {
        id: directSearch
        objectName: "directConversationSearch"
        app: win
        rows: directHistoryScroll.displayedRows
        onChosen: row => win.jumpConversationMessage(chatList, directHistoryScroll.displayedRows, row.messageId)
    }
    ConversationBrowser {
        id: directPins
        app: win
        mode: "pins"
        rows: directHistoryScroll.displayedRows.filter(row => row.pinnedLocal)
        unpinLocal: row => win.internetMode
            ? win.relay.setMessagePinnedHere(row.messageId, false, false) : lanMesh.setMessagePinnedHere(row.messageId, false)
        onChosen: row => win.jumpConversationMessage(chatList, directHistoryScroll.displayedRows, row.messageId, true)
    }
    HelpSheet { id: helpAbout; appWindow: win }
    Sheet {
        id: peerProfileSheet
        objectName: "peerProfileSheet"
        width: Math.min(win.width - 22, 400)
        height: Math.min(win.height - 44, 420)
        anchors.centerIn: Overlay.overlay
        property var peerDetails: ({})
        property bool nearby: false
        readonly property var linkedDevice: !nearby ? null
            : win.ownNearbyDevices.find(row => row.device_id === peerDetails.id) || null
        readonly property string contactId: !nearby ? "" : (win.shownLinkedOwner(peerDetails) || peerDetails.id || "")
        readonly property var linkedChats: !contactId ? [] : win.linkedNearbyChats(contactId)
        readonly property var deviceChats: linkedChats.length ? [win.nearbyById[contactId]].concat(linkedChats) : []
        readonly property string stateKey: !peerDetails.id ? ""
            : nearby ? "peer:" + peerDetails.id : "roomPeer:" + win.roomDraftKey + ":" + peerDetails.id
        property bool loading: false
        property url photoSource: ""
        property double observedOnlineMs: -1
        property double lastSeenMs: 0
        function refreshObservedDuration() {
            observedOnlineMs = nearby && peerDetails.id ? lanMesh.nearbyOnlineMilliseconds(peerDetails.id) : -1
            lastSeenMs = nearby && peerDetails.id ? (lanMesh.nearbyLastSeenMilliseconds(peerDetails.id)
                || peerDetails.lastSeenMs || 0) : peerDetails.lastSeenMs || 0
        }
        onPeerDetailsChanged: refreshObservedDuration()
        Timer {
            interval: 1000
            repeat: true
            running: peerProfileSheet.opened && peerProfileSheet.nearby && !!peerProfileSheet.peerDetails.online
            onTriggered: peerProfileSheet.refreshObservedDuration()
        }
        onClosed: {
            photoSource = ""
            peerDetails = ({})
            loading = false
        }
        contentItem: ColumnLayout {
            spacing: 12
            Avatar {
                Layout.alignment: Qt.AlignHCenter
                person: peerProfileSheet.peerDetails.name || "?"
                visible: !peerProfileSheet.nearby || peerProfileSheet.height >= 330
                side: peerProfileSheet.nearby ? 76 : Math.max(70, Math.min(196, peerProfileSheet.height - 190))
                photo: peerProfileSheet.photoSource
                live: !!peerProfileSheet.peerDetails.online
            }
            LabelText {
                text: peerProfileSheet.linkedDevice ? peerProfileSheet.linkedDevice.device_label
                    : peerProfileSheet.peerDetails.name || ""
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                font.pixelSize: 22
                font.weight: Font.DemiBold
            }
            SmallText {
                visible: !!peerProfileSheet.linkedDevice && !!peerProfileSheet.linkedDevice.device_nickname
                text: peerProfileSheet.linkedDevice
                    ? qsTr("Original name: %1").arg(peerProfileSheet.linkedDevice.device_name) : ""
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
            }
            SmallText {
                text: peerProfileSheet.loading ? qsTr("Loading shared photo…")
                    : peerProfileSheet.photoSource.toString().length ? (peerProfileSheet.nearby ? qsTr("Nearby profile") : qsTr("Room profile"))
                    : qsTr("No shared profile photo available")
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
            }
            GridLayout {
                visible: peerProfileSheet.nearby
                Layout.fillWidth: true
                columns: 2
                columnSpacing: 12
                rowSpacing: 7
                SmallText { text: qsTr("Device") }
                RowLayout {
                    Layout.fillWidth: true
                    NearbyDeviceIcon {
                        id: profileDeviceIcon
                        deviceType: peerProfileSheet.peerDetails.deviceType || ""
                        ink: win.accent
                    }
                    LabelText { text: profileDeviceIcon.typeLabel; Layout.fillWidth: true }
                }
                SmallText { text: qsTr("Status") }
                LabelText {
                    text: win.nearbyStatus(peerProfileSheet.peerDetails.connectionStatus)
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                }
                SmallText { text: qsTr("LAN address") }
                LabelText { text: peerProfileSheet.peerDetails.lanAddress || qsTr("Unavailable"); Layout.fillWidth: true }
                SmallText { text: qsTr("Observed online for") }
                LabelText { text: win.observedNearbyDuration(peerProfileSheet.observedOnlineMs); Layout.fillWidth: true }
            }
            GridLayout {
                Layout.fillWidth: true
                columns: 2
                columnSpacing: 12
                rowSpacing: 7
                SmallText { text: qsTr("Last seen") }
                LabelText {
                    text: peerProfileSheet.peerDetails.online ? qsTr("Now") : peerProfileSheet.lastSeenMs > 0
                        ? Qt.formatDateTime(new Date(peerProfileSheet.lastSeenMs), Qt.locale().dateTimeFormat(Locale.ShortFormat))
                        : qsTr("Unknown")
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                }
                SmallText { text: qsTr("Nearline version") }
                LabelText { text: peerProfileSheet.peerDetails.appVersion || qsTr("Unknown"); Layout.fillWidth: true }
            }
            Action {
                id: linkedChatsButton
                text: qsTr("Device chats")
                visible: peerProfileSheet.linkedChats.length > 0
                Layout.fillWidth: true
                onClicked: linkedChatsMenu.popup()
                Menu {
                    id: linkedChatsMenu
                    Instantiator {
                        model: peerProfileSheet.deviceChats
                        delegate: MenuItem {
                            required property var modelData
                            text: modelData ? (modelData.id === peerProfileSheet.contactId ? qsTr("PC chat")
                                : qsTr("Phone chat (%1)").arg(String(modelData.id).slice(-6)))
                                + (modelData.unread > 0 ? qsTr(" · %1 unread").arg(modelData.unread) : "") : ""
                            onTriggered: {
                                if (!modelData) return
                                const target = modelData.id
                                peerProfileSheet.close()
                                win.enterNearby(target)
                            }
                        }
                        onObjectAdded: (index, object) => linkedChatsMenu.insertItem(index, object)
                        onObjectRemoved: (index, object) => linkedChatsMenu.removeItem(object)
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                Action {
                    id: peerSharedFilesButton
                    text: qsTr("Shared files")
                    visible: peerProfileSheet.nearby && typeof win.openNearbySharedFiles === "function"
                    enabled: !!peerProfileSheet.peerDetails.online
                    Layout.fillWidth: true
                    contentItem: SharedAreaLabel {
                        text: peerSharedFilesButton.text
                        font: peerSharedFilesButton.font
                        ink: win.ink
                        accent: win.accent
                        opacity: peerSharedFilesButton.enabled ? 1 : 0.6
                    }
                    onClicked: {
                        const person = peerProfileSheet.peerDetails
                        peerProfileSheet.close()
                        win.openNearbySharedFiles(person.id, person.name)
                    }
                }
                Action {
                    text: win.chatState(peerProfileSheet.stateKey).muted ? qsTr("Unmute") : qsTr("Mute")
                    Accessible.name: text + " " + qsTr("notifications")
                    enabled: peerProfileSheet.stateKey.length > 0
                    onClicked: win.toggleMute(peerProfileSheet.stateKey)
                }
                Action { text: qsTr("Done"); Layout.fillWidth: true; onClicked: peerProfileSheet.close() }
            }
        }
    }

    Popup {
        id: mainNavigation
        objectName: "mainNavigationDrawer"
        parent: Overlay.overlay
        // Explicit side sheet. Android's system edge gestures never open it.
        x: 0
        y: 0
        width: Math.min(254, win.width * 0.82)
        height: parent ? parent.height : win.height
        modal: true
        focus: true
        padding: 0
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        onClosed: x = 0
        background: Rectangle { color: win.sidebar; border.color: win.divider }
        enter: Transition {
            NumberAnimation { property: "x"; from: -mainNavigation.width; to: 0; duration: preferences.reduceMotion ? 0 : 180; easing.type: Easing.OutCubic }
        }
        exit: Transition {
            NumberAnimation { property: "x"; from: 0; to: -mainNavigation.width; duration: preferences.reduceMotion ? 0 : 150; easing.type: Easing.InCubic }
        }
        onOpened: navigationHeading.forceActiveFocus()
        contentItem: ScrollView {
            id: navigationScroll
            clip: true
            implicitWidth: mainNavigation.width
            contentWidth: availableWidth
            ColumnLayout {
                width: navigationScroll.availableWidth
                spacing: 3
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.margins: 10
                    spacing: 3
                    RowLayout {
                        Layout.fillWidth: true
                        Image { source: "nearline-launcher.png"; fillMode: Image.PreserveAspectFit; Layout.preferredWidth: 24; Layout.preferredHeight: 24; Accessible.ignored: true }
                        LabelText {
                            id: navigationHeading
                            Layout.fillWidth: true
                            text: "Nearline"
                            font.pixelSize: 18
                            font.weight: Font.DemiBold
                            Accessible.role: Accessible.Heading
                        }
                        AppIconAction {
                            objectName: "closeNavigationDrawer"
                            glyph: "close"
                            Accessible.name: qsTr("Close navigation menu")
                            onClicked: mainNavigation.close()
                        }
                    }
                    DrawerAction {
                        glyph: "profile"
                        text: lanMesh.displayName || qsTr("My profile")
                        Accessible.name: qsTr("My profile")
                        onClicked: { mainNavigation.close(); win.showSettings(4) }
                    }
                    SmallText {
                        Layout.fillWidth: true
                        Layout.leftMargin: 4
                        Layout.rightMargin: 4
                        text: win.lanPaused ? qsTr("Nearby discovery paused") : qsTr("Nearby discovery active")
                    }
                    Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: win.divider }
                    DrawerAction {
                        glyph: "shared"
                        text: qsTr("Shared Files")
                        onClicked: { mainNavigation.close(); win.openMySharedFiles() }
                    }
                    DrawerAction {
                        glyph: "downloads"
                        text: qsTr("Downloads")
                        onClicked: { mainNavigation.close(); win.openLocalDownloads() }
                    }
                    DrawerAction {
                        objectName: "drawerDeviceConnectionsButton"
                        visible: deviceCompanion.supported
                        glyph: "tools"
                        text: qsTr("Device Tools")
                        onClicked: { mainNavigation.close(); deviceConnections.open() }
                    }
                    DrawerAction {
                        glyph: "todo"
                        text: qsTr("Private To-do")
                        onClicked: { mainNavigation.close(); privateTasks.open() }
                    }
                    DrawerAction {
                        objectName: "drawerSettingsButton"
                        glyph: "settings"
                        text: qsTr("Settings")
                        onClicked: { mainNavigation.close(); win.showSettings(0) }
                    }
                    DrawerAction {
                        glyph: "help"
                        text: qsTr("Help and About")
                        onClicked: { mainNavigation.close(); helpAbout.open() }
                    }
                }
            }
        }
    }
    AccountSheet {
        id: accountSheet
        app: win
        desktopDock: win.compact ? null : (win.roomWorkspaceVisible ? roomWorkspace : directConversationPane)
        account: accountClient
    }
    NearbyPairing {
        id: localPairingSheet
        app: win
        bridge: localPairing
        toolsBridge: deviceCompanion
        devices: win.ownNearbyDevices
        chatPeers: win.nearbyById
        onControlsRequested: function(peerId) { deviceConnections.open(peerId) }
        onChatRequested: function(peerId, filesOnly) {
            win.enterNearby(peerId)
            if (!win.internetMode && win.activePeerId === peerId) {
                win.myDevicesChat = peerId
                if (filesOnly) win.openConversationFiles(false)
            }
        }
    }
    PrivateTasks { id: privateTasks; appWindow: win; taskStore: privateTaskStore; taskSync: privateTaskSync; windowsReminders: windowsTaskReminderOptions }
    DeviceSchedules {
        id: deviceSchedules
        app: win
        store: deviceSchedule
        timeParser: privateTaskStore
        roomsForScheduling: rooms.roomList
        chatsForScheduling: lanMesh.peers
        tasksForScheduling: privateTaskStore.tasks
        onOpenLinked: { linkedScheduleSheet.open() }
    }
    LinkedSchedules { id: linkedScheduleSheet; app: win; store: linkedSchedules; timeParser: privateTaskStore }
    DeviceConnections {
        id: deviceConnections
        anchors.fill: parent
        anchors.bottomMargin: win.keyboardLift
        app: win
        bridge: deviceCompanion
        pairingBridge: localPairing
        onUnpairRequested: function(peerId, name) { localPairingSheet.requestUnpair(peerId, name) }
        presenter: typeof localPresenter === "undefined" ? null : localPresenter
        presenterLink: typeof presenterRemote === "undefined" ? null : presenterRemote
        driverSetup: typeof windowsDriverSetup === "undefined" ? null : windowsDriverSetup
        noticeBridge: notices
        onPairRequested: { deviceConnections.close(); localPairingSheet.open() }
        onSchedulesRequested: deviceSchedules.open()
    }
    SettingsSheet {
        id: settings
        appWindow: win
        roomHub: rooms
        localMesh: lanMesh
        prefs: preferences
        alertCenter: notices
        inviteTools: invites
        host: typeof deviceHost !== "undefined" ? deviceHost : null
        deviceToolsAvailable: deviceCompanion.supported
        onDeviceToolsRequested: deviceConnections.open("", false)
        onDeviceSettingsRequested: deviceConnections.open("", true)
        onPairingTemplateRequested: localPairingSheet.openTemplate()
    }

    InviteScanner {
        id: roomQrScanner
        appWindow: win
        inviteTools: invites
        z: 120
        onInviteReady: function(value) { win.fillInvite(value) }
    }
    function openInviteScanner() {
        if (win.needsProfile) return
        Qt.inputMethod.hide()
        roomQrScanner.open()
    }
    FileDialog {
        id: saveInviteQr
        objectName: "saveInviteQr"
        title: qsTr("Save room QR code")
        fileMode: FileDialog.SaveFile
        defaultSuffix: "png"
        nameFilters: [qsTr("PNG image (*.png)")]
        onAccepted: inviteSheet.feedback = invites.saveQrImage(inviteSheet.invite, selectedFile)
            ? qsTr("Private QR saved. Only share it with people you trust.")
            : qsTr("Could not save the QR image.")
    }
    function fillInvite(value) {
        return settings.fillInvite(value)
    }
    function checkPendingInvite() {
        if (win.needsProfile) return
        const pending = invites.takePendingInvite()
        if (pending.length) fillInvite(pending)
    }
    Connections {
        target: invites
        function onPendingInviteAvailable() { win.checkPendingInvite() }
    }
    Connections {
        target: rooms
        function onInviteChanged() {
            if (rooms.inviteKey.length && !inviteSheet.opened) {
                Qt.inputMethod.hide()
                inviteSheet.open()
            }
        }
    }

    Sheet {
        id: inviteSheet
        objectName: "roomInviteSheet"
        readonly property real usableScreenHeight: Math.max(100, win.height - win.keyboardLift - 24)
        readonly property bool sideBySide: usableScreenHeight < 458 && win.width >= 536
        readonly property bool shortScreen: usableScreenHeight < 410
        readonly property string invite: rooms.inviteKey.length
            ? invites.makeInvite(rooms.inviteAddress, rooms.inviteRoom, rooms.inviteKey, rooms.inviteTitle) : ""
        readonly property string compatibleInvite: rooms.inviteKey.length
            ? invites.makeInvite(rooms.inviteAddress, rooms.inviteRoom, rooms.inviteKey) : ""
        readonly property real qrSide: Math.floor(Math.max(66, Math.min(
            sideBySide ? 206 : 224,
            width - 2 * padding,
            sideBySide ? usableScreenHeight - 132 : (usableScreenHeight - 20) * 0.35,
            Math.max(66, usableScreenHeight - (shortScreen ? 143 : 188)))))
        property string feedback: ""
        width: Math.min(sideBySide ? 700 : 502, win.width - 22)
        height: Math.min(usableScreenHeight, sideBySide ? 420 : 660)
        padding: shortScreen ? 9 : win.compact ? 12 : 18
        onOpened: if (inviteDetails.contentItem) inviteDetails.contentItem.contentY = 0
        onClosed: {
            feedback = ""
            rooms.clearInvite()
        }
        contentItem: ColumnLayout {
            spacing: inviteSheet.shortScreen ? 5 : 10
            RowLayout {
                Layout.fillWidth: true
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 2
                    BadgeText { text: qsTr("PRIVATE INVITE"); Layout.fillWidth: true }
                    LabelText {
                        text: rooms.inviteTitle || rooms.inviteRoom || qsTr("Room invite")
                        font.pixelSize: inviteSheet.shortScreen ? 18 : 23
                        font.weight: Font.DemiBold
                        elide: Text.ElideRight
                        Layout.fillWidth: true
                    }
                }
                Action { text: qsTr("Done"); onClicked: inviteSheet.close() }
            }
            GridLayout {
                id: inviteBody
                columns: inviteSheet.sideBySide ? 2 : 1
                columnSpacing: 14
                rowSpacing: inviteSheet.shortScreen ? 5 : 10
                Layout.fillWidth: true
                Layout.fillHeight: true

                // Keep the entire square (including the white scan margin) out
                // of the scrolling area, even when the window is short.
                Rectangle {
                    objectName: "roomInviteQrFrame"
                    visible: inviteSheet.invite.length > 0
                    Layout.alignment: inviteSheet.sideBySide ? Qt.AlignCenter : Qt.AlignHCenter
                    Layout.minimumWidth: inviteSheet.qrSide
                    Layout.maximumWidth: inviteSheet.qrSide
                    Layout.minimumHeight: inviteSheet.qrSide
                    Layout.maximumHeight: inviteSheet.qrSide
                    radius: 5
                    color: "#ffffff"
                    Image {
                        objectName: "roomInviteQrImage"
                        anchors.fill: parent
                        source: inviteSheet.opened && inviteSheet.invite.length ? invites.qrImage(inviteSheet.invite) : ""
                        cache: false
                        smooth: false
                        fillMode: Image.PreserveAspectFit
                        Accessible.name: qsTr("Private room invite QR code")
                    }
                }
                ScrollView {
                    id: inviteDetails
                    objectName: "roomInviteDetailsScroll"
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.minimumHeight: 0
                    clip: true
                    contentWidth: availableWidth
                    contentHeight: privateInvite.implicitHeight
                    ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                    ColumnLayout {
                        id: privateInvite
                        width: Math.max(0, inviteDetails.availableWidth - 7)
                        spacing: inviteSheet.shortScreen ? 5 : 8
                        LabelText {
                            text: qsTr("Private invite link")
                            visible: inviteSheet.invite.length > 0
                            font.weight: Font.DemiBold
                            Layout.fillWidth: true
                        }
                        TextArea {
                            objectName: "selectableInviteLink"
                            Accessible.name: qsTr("Private invite link")
                            text: inviteSheet.invite
                            visible: text.length > 0
                            Layout.fillWidth: true
                            Layout.preferredHeight: contentHeight + topPadding + bottomPadding
                            readOnly: true
                            selectByMouse: true
                            wrapMode: TextEdit.WrapAnywhere
                            textFormat: TextEdit.PlainText
                            padding: 9
                            font.pixelSize: 12
                            color: win.ink
                            selectionColor: win.accent
                            selectedTextColor: win.accentInk
                            background: Rectangle { radius: 8; color: win.raised; border.color: win.divider }
                        }
                        SmallText { text: rooms.inviteAddress; Layout.fillWidth: true; wrapMode: Text.WrapAnywhere }
                        SmallText {
                            text: qsTr("Room ID (unchanged by rename): ") + rooms.inviteRoom
                            Layout.fillWidth: true
                            wrapMode: Text.WrapAnywhere
                        }
                        SmallText {
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            text: qsTr("Anyone with this invite can join. Share the link or QR only with people you trust.")
                        }
                        Action {
                            objectName: "copyOlderInvite"
                            visible: inviteSheet.compatibleInvite.length > 0
                                && inviteSheet.compatibleInvite !== inviteSheet.invite
                            text: qsTr("Copy link for older Nearline")
                            Layout.fillWidth: true
                            onClicked: {
                                notices.copyText(inviteSheet.compatibleInvite)
                                inviteSheet.feedback = qsTr("Compatible invite copied.")
                            }
                        }
                    }
                }
            }
            SmallText {
                Layout.fillWidth: true
                text: inviteSheet.feedback
                visible: text.length > 0
                elide: Text.ElideRight
            }
            // These controls never scroll behind the sheet boundary.
            GridLayout {
                columns: inviteSheet.sideBySide ? 3 : 2
                columnSpacing: 8
                rowSpacing: 7
                Layout.fillWidth: true
                Action {
                    objectName: "copyInviteKey"
                    text: inviteSheet.width < 360 ? qsTr("Copy key") : qsTr("Copy invite key")
                    Accessible.name: qsTr("Copy invite key")
                    Layout.fillWidth: true
                    enabled: rooms.inviteKey.length > 0
                    onClicked: { notices.copyText(rooms.inviteKey); inviteSheet.feedback = qsTr("Invite key copied.") }
                }
                AccentAction {
                    objectName: "copyInviteLink"
                    text: inviteSheet.width < 360 ? qsTr("Copy link") : qsTr("Copy invite link")
                    Accessible.name: qsTr("Copy invite link")
                    Layout.fillWidth: true
                    enabled: inviteSheet.invite.length > 0
                    onClicked: { notices.copyText(inviteSheet.invite); inviteSheet.feedback = qsTr("Private invite link copied.") }
                }
                Action {
                    objectName: "shareInviteQr"
                    text: qsTr("Share QR code")
                    Layout.columnSpan: inviteSheet.sideBySide ? 1 : 2
                    Layout.fillWidth: true
                    enabled: inviteSheet.invite.length > 0
                    onClicked: {
                        if (!invites.shareQrImage(inviteSheet.invite)) saveInviteQr.open()
                    }
                }
            }
        }
    }

    Sheet {
        id: leaveRoomSheet
        objectName: "leaveRoomSheet"
        property string roomId: ""
        property string roomName: ""
        contentItem: ColumnLayout {
            spacing: 10
            LabelText { text: qsTr("Leave ") + leaveRoomSheet.roomName + "?"; Layout.fillWidth: true; font.pixelSize: 20; font.weight: Font.DemiBold; wrapMode: Text.WordWrap }
            SmallText {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: qsTr("You’ll stop receiving activity from this room and lose its local session history. You can join again with a valid invite.")
            }
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                Action { text: qsTr("Cancel"); onClicked: leaveRoomSheet.close() }
                AccentAction { text: qsTr("Leave room"); onClicked: { win.leaveRoom(leaveRoomSheet.roomId); leaveRoomSheet.close() } }
            }
        }
    }

    Sheet {
        id: noticeSheet
        objectName: "notificationsSheet"
        width: Math.min(450, win.width - 22)
        height: Math.max(168, Math.min(win.height - win.keyboardLift - 24, 490))
        padding: win.compact ? 12 : 18
        contentItem: ColumnLayout {
            spacing: 9
            RowLayout {
                Layout.fillWidth: true
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 2
                    BadgeText { text: qsTr("ACTIVITY"); Layout.fillWidth: true }
                    LabelText { text: qsTr("Notifications"); font.pixelSize: 23; font.weight: Font.DemiBold; Layout.fillWidth: true }
                }
                Action { text: qsTr("Done"); onClicked: noticeSheet.close() }
            }
            RowLayout {
                Layout.fillWidth: true
                SmallText { text: notices.unreadCount + " unread"; Layout.fillWidth: true }
                Action { text: qsTr("Mark all read"); objectName: "markAllNoticesRead"; enabled: notices.unreadCount > 0; onClicked: notices.markAllRead() }
                Action { text: qsTr("Clear"); enabled: notices.entries.length > 0; onClicked: notices.clear() }
            }
            Item {
                Layout.fillWidth: true
                Layout.fillHeight: true
                LabelText {
                    visible: noticeList.count === 0
                    anchors.centerIn: parent
                    width: parent.width - 16
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    text: notices.enabled ? qsTr("You’re all caught up.") : qsTr("In-app alerts are turned off.")
                }
                ListView {
                    id: noticeList
                    anchors.fill: parent
                    clip: true
                    spacing: 6
                    model: notices.entries
                    ScrollBar.vertical: ScrollBar { LayoutMirroring.enabled: false; anchors.right: parent.right }
                    delegate: Button {
                        id: noticeRow
                        required property var modelData
                        width: ListView.view.width - 4
                        padding: 9
                        font.family: win.font.family
                        Accessible.name: modelData.title + ". " + modelData.body
                        background: Rectangle {
                            radius: 11
                            color: noticeRow.modelData.read ? win.sidebar : win.tone
                            border.color: noticeRow.modelData.read ? win.divider : win.accent
                        }
                        contentItem: ColumnLayout {
                            spacing: 3
                            RowLayout {
                                Layout.fillWidth: true
                                SmallDot { live: !noticeRow.modelData.read }
                                LabelText {
                                    Layout.fillWidth: true
                                    text: noticeRow.modelData.title
                                    font.weight: Font.DemiBold
                                    wrapMode: Text.WordWrap
                                }
                                SmallText { text: noticeRow.modelData.time || "" }
                            }
                            SmallText {
                                Layout.fillWidth: true
                                text: noticeRow.modelData.body
                                wrapMode: Text.WordWrap
                            }
                        }
                        onClicked: {
                            notices.markRead(modelData.id)
                            const roomId = modelData.roomId
                            if (roomId && rooms.roomList.some(room => room.id === roomId) && win.switchRoom(roomId))
                                noticeSheet.close()
                        }
                    }
                }
            }
        }
    }

    ExternalSharedFiles {
        id: externalSharedFiles
        app: win
        relay: win.internetDirect ? win.mesh : null
        peerId: win.internetDirect ? win.activePeerId : ""
    }
    LocalFiles {
        id: localFiles
        appWindow: win
        transferStore: localTransfers
    }
    readonly property var incomingShareTargets: {
        const choices = []
        for (const peer of sortedNearby)
            choices.push({kind: "nearby", id: peer.id, name: qsTr("Nearby · %1").arg(peer.name || peer.id)})
        for (const room of rooms.roomList) {
            if (room.state === "online")
                choices.push({kind: "room", id: room.id, name: qsTr("Room · %1").arg(room.title || room.room)})
        }
        for (const device of ownNearbyDevices) {
            if (device.device_disabled) continue
            if (nearbyById[device.device_id] && nearbyById[device.device_id].online)
                choices.push({kind: "nearby", id: device.device_id, name: qsTr("Me · %1").arg(device.device_name)})
        }
        return choices
    }
    readonly property var forwardTargets: {
        const choices = incomingShareTargets.slice()
        if (accountClient.authenticated) {
            for (const contact of accountClient.contacts)
                if (contact.account_id && contact.name)
                    choices.push({kind: "account", id: contact.account_id, name: qsTr("Account · %1").arg(contact.name)})
            if (accountClient.accountId)
                choices.push({kind: "account", id: accountClient.accountId, name: qsTr("Saved messages")})
        }
        return choices
    }
    function openForwardChooser(row, sender) {
        const kind = row.kind || "text"
        // Never preserve the old message ID, reply metadata, sender account or
        // device ID. Attachment backing paths stay local until the bytes are read.
        const payload = ["voice", "room-voice", "file", "room-file"].includes(kind)
            ? {kind: kind, name: row.name || row.filename || "", data: row.data || "",
                size: row.size || row._fileSize || 0, archivePath: row.archivePath || "",
                localCopy: row.localCopy || ""}
            : {kind: "text", text: row.text || ""}
        if (row.localSourceModified !== undefined) {
            payload.localSourceModified = row.localSourceModified
            payload.localSourceLength = row.localSourceLength
        }
        if (payload.kind === "text" ? !payload.text.trim() : !payload.name.length) return false
        return incomingShare.presentForward(payload, sender)
    }
    function submitForward(target, payload, sender) {
        if (!target || !payload || incomingShare.forwardSubmitted) return
        if (!forwardTargets.some(choice => choice.kind === target.kind && choice.id === target.id)) {
            incomingShare.problem = qsTr("This destination is no longer available.")
            return
        }
        function sendText(text) {
            if (target.kind === "nearby") return lanMesh.sendTo(target.id, text)
            if (target.kind === "room") return rooms.sendForwardedText(target.id, text)
            if (target.kind === "account") return accountClient.sendText(target.id, text)
            return false
        }
        const attribution = sender.length ? qsTr("Forwarded from %1").arg(sender) : ""
        if (payload.kind === "text") {
            if (sendText(attribution.length ? attribution + "\n" + payload.text : payload.text)) {
                incomingShare.forwardSubmitted = true
                incomingShare.staged()
            } else incomingShare.problem = qsTr("The message could not be forwarded to this destination.")
            return
        }
        const limit = target.kind === "room" ? 5 * 1024 * 1024
                    : target.kind === "account" ? 4 * 1024 * 1024 : 50000000
        const canStream = target.kind === "nearby"
            && (lanMesh.localTransferAvailable(target.id) || !nearbyById[target.id]?.online)
        const file = attachments.prepareForwardedAttachment(payload, limit, canStream)
        if (!file.kind) {
            incomingShare.problem = qsTr("The attachment is unavailable or too large for this destination.")
            return
        }
        const accepted = target.kind === "nearby"
            ? (file.localSource ? localTransfers.offerForwarded(target.id, file.localSource, file.name)
                                : lanMesh.sendPayloadTo(target.id, file))
                       : target.kind === "room" ? rooms.sendForwardedPayload(target.id, file)
                       : target.kind === "account" ? accountClient.sendPayload(target.id, file) : false
        if (!accepted) {
            incomingShare.problem = qsTr("The attachment could not be forwarded to this destination.")
            return
        }
        // Confirm that the attachment was accepted into the outgoing queue
        // before sending the separate name note; otherwise it would be orphaned.
        incomingShare.forwardSubmitted = true
        if (attribution.length && !sendText(qsTr("%1 · %2").arg(attribution).arg(file.name))) {
            incomingShare.problem = qsTr("The attachment was queued, but the sender-name note could not be sent.")
            return
        }
        incomingShare.staged()
    }
    function stageIncomingShare(target, urls, plain) {
        if (activeAttachment || roomWorkspace.hasRoomFiles || attachments.fileStageBlockedByAudio()
                || accountSheet.outgoingFile) {
            incomingShare.problem = qsTr("Send or discard the current attachment first.")
            return
        }
        let ok = false
        if (target.kind === "nearby") {
            enterNearby(target.id)
            if (!internetMode && activePeerId === target.id) {
                if (plain.length) {
                    if (composer.text.length) {
                        incomingShare.problem = qsTr("The selected chat has a draft. Send or clear it first.")
                        return
                    }
                    composer.text = plain
                    ok = true
                } else ok = stageAttachmentFiles(urls, conversationKey, false)
            }
            if (!ok) incomingShare.problem = composerNotice || qsTr("The selected Nearby chat is not available.")
        } else if (target.kind === "room") {
            if (switchRoom(target.id))
                ok = plain.length ? roomWorkspace.stageIncomingText(plain) : roomWorkspace.stageRoomFiles(urls, target.id, false)
            if (!ok) incomingShare.problem = roomWorkspace.sendNotice || qsTr("The selected Room is not available.")
        } else if (target.kind === "account") {
            ok = plain.length ? accountSheet.stageIncomingText(target.id, plain)
                              : accountSheet.stageIncomingFiles(target.id, urls)
            if (!ok) incomingShare.problem = accountSheet.notice || qsTr("The selected linked chat is not available.")
        }
        if (ok) incomingShare.staged()
    }
    function openLinkedClipboard(copyMode) {
        clipboardDialog.copyMode = copyMode === true
        clipboardDialog.open()
    }
    Dialog {
        id: clipboardDialog
        objectName: "linkedClipboardDialog"
        anchors.centerIn: Overlay.overlay
        width: Math.min(390, win.width - 22)
        modal: true
        focus: true
        property bool copyMode: false
        title: copyMode ? qsTr("Received clipboard") : qsTr("Share clipboard")
        palette.window: win.sidebar
        palette.windowText: win.ink
        palette.text: win.ink
        palette.button: win.raised
        palette.buttonText: win.ink
        contentItem: ColumnLayout {
            spacing: 8
            SmallText {
                Layout.fillWidth: true
                text: clipboardDialog.copyMode
                    ? qsTr("Copy the received item to paste it on this device.")
                    : qsTr("Send the current text or image to eligible nearby devices on this account.")
                wrapMode: Text.WordWrap
            }
            SmallText {
                Layout.fillWidth: true
                text: linkedClipboard.status
                wrapMode: Text.WordWrap
                visible: text.length > 0
            }
            ListView {
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(contentHeight, 140)
                visible: !clipboardDialog.copyMode && count > 0
                clip: true
                model: linkedClipboard.deliveries
                ScrollBar.vertical: ScrollBar {}
                delegate: SmallText {
                    required property var modelData
                    width: ListView.view.width - 10
                    text: qsTr("%1: %2").arg(modelData.name).arg(modelData.status)
                    textFormat: Text.PlainText
                    wrapMode: Text.WordWrap
                }
            }
            Flow {
                Layout.fillWidth: true
                Layout.preferredHeight: childrenRect.height
                spacing: 6
                Action {
                    text: qsTr("Send clipboard")
                    visible: !clipboardDialog.copyMode
                    enabled: deviceCompanion.clipboardEnabled && !linkedClipboard.sending
                    onClicked: linkedClipboard.sendClipboard()
                }
                Action {
                    text: qsTr("Copy to clipboard")
                    visible: linkedClipboard.pending
                    onClicked: linkedClipboard.copyReceived()
                }
                Action { text: qsTr("Done"); onClicked: clipboardDialog.close() }
            }
        }
    }
    Timer {
        interval: 250
        repeat: true
        running: Qt.platform.os === "android" && deviceCompanion.clipboardEnabled
            && !win.needsProfile && Qt.application.state === Qt.ApplicationActive
        onTriggered: {
            const action = linkedClipboard.takeShortcut()
            if (action === 1) {
                linkedClipboard.sendClipboard()
                win.openLinkedClipboard(false)
            } else if (action === 2) {
                linkedClipboard.copyReceived()
                win.openLinkedClipboard(true)
            }
        }
    }
    IncomingShare {
        id: incomingShare
        app: win
        destinations: forwarding ? win.forwardTargets : win.incomingShareTargets
        clipboardEnabled: deviceCompanion.clipboardEnabled
        onForwardChosen: (target, payload, sender) => win.submitForward(target, payload, sender)
        onClipboardChosen: (urls, plain) => {
            if (linkedClipboard.sendShared(urls, plain)) {
                incomingShare.close()
                win.openLinkedClipboard(false)
            } else incomingShare.problem = linkedClipboard.status
        }
        onDestinationChosen: (target, urls, plain) => win.stageIncomingShare(target, urls, plain)
    }
    Timer {
        interval: 350
        repeat: true
        // visible covers the popup's opening and closing transitions. Do not
        // consume the next Intent while a preview is opening or being cleaned up.
        running: Qt.platform.os === "android" && !win.needsProfile && !nameSheet.visible
                 && !incomingShare.visible && Qt.application.state === Qt.ApplicationActive
        onTriggered: {
            const data = attachments.takeIncomingShare()
            if (data.files || data.error || data.text) incomingShare.present(data)
        }
    }
    ConversationFiles {
        id: conversationFiles
        appWindow: win
        transferStore: localTransfers
        activeKey: roomWide ? win.openRoomId : win.conversationKey
    }
    ToolTip {
        id: quickSaveResult
        parent: Overlay.overlay
        x: Math.round((win.width - width) / 2)
        y: Math.max(12, win.height - height - 25)
        z: 100
        contentItem: Label {
            text: quickSaveResult.text
            color: win.ink
            wrapMode: Text.Wrap
        }
        background: Rectangle { radius: 8; color: win.raised; border.color: win.divider }
    }
    Connections {
        target: attachments
        function onQuickSaveFinished(message) { quickSaveResult.show(message, 3400) }
        function onSaveDestinationChosen(url, owner, error) {
            if (owner !== "chat") return
            if (win.savePayload && url.toString()) attachments.save(win.savePayload, url)
            if (error) win.composerNotice = error
            win.savePayload = null
        }
        function onChatFilesChosen(urls, error) { win.acceptChatFiles(urls, error) }
        function onRecordingFinalized() { win.finishDirectVoiceSend() }
    }
    AttachmentBatchReview {
        id: directBatchReview
        app: win
        onFilesChanged: draft => {
            if (draft.owner !== win.conversationKey || !win.ownsDirectAttachment) return
            if (draft.files.length) win.fileBatch = draft.files
            else win.clearAttachment()
        }
        onConfirmed: draft => {
            if (draft.owner === win.conversationKey && !win.roomWorkspaceVisible) win.sendAttachment()
        }
    }
    FileDialog {
        id: openFileDialog
        objectName: "openFileDialog"
        title: !win.internetMode && (!win.selectedOnline || lanMesh.localTransferAvailable(win.activePeerId))
               ? qsTr("Choose up to %1 files").arg(win.directFileCountLimit)
               : qsTr("Choose up to %1 files (50 MB total)").arg(win.directFileCountLimit)
        fileMode: FileDialog.OpenFiles
        onAccepted: {
            const destination = win.filePickFor
            win.filePickFor = ""
            if (destination.length) win.stageAttachmentFiles(selectedFiles, destination, false)
        }
        onRejected: win.filePickFor = ""
    }
    FileDialog {
        id: saveFileDialog
        objectName: "saveFileDialog"
        title: win.savePayload && win.savePayload.name
               ? qsTr("Save ") + win.savePayload.name : qsTr("Save attachment")
        fileMode: FileDialog.SaveFile
        onAccepted: {
            if (win.savePayload) attachments.save(win.savePayload, selectedFile)
            win.savePayload = null
        }
        onRejected: win.savePayload = null
    }

    Shortcut {
        id: openAttachmentShortcut
        objectName: "openAttachmentShortcut"
        sequence: StandardKey.Open
        context: Qt.WindowShortcut
        enabled: win.directFileDropTarget && win.canAttach && !win.activeAttachment && !attachments.recording
        onActivated: win.chooseFile()
    }

    Shortcut {
        objectName: "refreshNearbyShortcut"
        sequence: "F5"
        enabled: !win.handheld && win.sidebarVisible && win.homeTab === 0 && win.messageViewingAllowed
        onActivated: win.requestNearbyRefresh(true)
    }
    Shortcut {
        sequence: "Esc"
        enabled: !settings.opened && (win.compact || deviceConnections.opened) && win.canGoBack
        onActivated: win.goBack()
    }
    Shortcut {
        sequence: "Back"
        enabled: !settings.opened && win.handheld && win.canGoBack
        onActivated: win.goBack()
    }
    Shortcut {
        sequence: "Alt+Left"
        enabled: !settings.opened && !win.handheld && win.canGoBack
        onActivated: win.goBack()
    }
    Shortcut {
        sequence: "Alt+Right"
        enabled: win.canGoForward
        onActivated: win.goForward()
    }
    TapHandler {
        parent: win.contentItem
        enabled: !settings.opened && !win.handheld && (win.canGoBack || win.canGoForward)
        acceptedDevices: PointerDevice.Mouse
        acceptedButtons: Qt.BackButton | Qt.ForwardButton
        onTapped: (point, button) => {
            if (button === Qt.BackButton) win.goBack()
            else if (button === Qt.ForwardButton) win.goForward()
        }
    }
}
