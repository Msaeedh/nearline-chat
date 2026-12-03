pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs

ApplicationWindow {
    id: win
    objectName: "nearlineMain"
    width: 1120
    height: 760
    minimumWidth: 320
    minimumHeight: Qt.platform.os === "android" ? 120 : 480
    visible: true
    title: "Nearline Chat"

    readonly property bool compact: width < 730
    property bool internetMode: false
    property bool lanPaused: false
    readonly property var mesh: internetMode ? relay : lanMesh
    readonly property bool relayReady: relay.state === "online"
    readonly property bool relayBusy: relay.state === "connecting" || relay.state === "retrying"
    readonly property string relayLabel: relayReady ? "Connected" : relayBusy ? "Connecting…" :
                                          relay.state === "rejected" ? "Connection declined" : "Not connected"
    // adjustResize is primary. If a keyboard overlaps an unresized Qt window, compensate
    // only for the actual intersection in window coordinates, not its full height.
    readonly property real keyboardLift: Qt.platform.os === "android" && Qt.inputMethod.visible
        ? keyboardOverlap(Qt.inputMethod.keyboardRectangle, win.contentItem.height) : 0
    function keyboardOverlap(rect, windowHeight) {
        if (rect.height <= 0 || rect.width <= 0 || rect.y <= 0) return 0
        return Math.max(0, Math.min(rect.height, windowHeight - rect.y))
    }
    readonly property bool typingOnPhone: Qt.platform.os === "android" && Qt.inputMethod.visible
    readonly property bool dark: preferences.themeMode !== "light"
    readonly property string choice: preferences.paletteName
    readonly property color accent: dark
        ? (choice === "ember" ? "#ffc298" : choice === "iris" ? "#d6c1ff" : "#a8e7c1")
        : (choice === "ember" ? "#8c431f" : choice === "iris" ? "#62439e" : "#206443")
    readonly property color accentInk: dark
        ? (choice === "ember" ? "#382016" : choice === "iris" ? "#261a39" : "#152c22")
        : "#ffffff"
    readonly property color tone: dark
        ? (choice === "ember" ? "#382620" : choice === "iris" ? "#30263d" : "#21362d")
        : (choice === "ember" ? "#f5e1d5" : choice === "iris" ? "#eee4f9" : "#dcefe1")
    readonly property color canvas: dark ? "#111917" : "#f7f5ee"
    readonly property color sidebar: dark ? "#18221e" : "#fbfaf5"
    readonly property color raised: dark ? "#202d27" : "#ffffff"
    readonly property color divider: dark ? "#36453d" : "#d7dcd3"
    readonly property color ink: dark ? "#f0f3e9" : "#1d2b24"
    readonly property color hint: dark ? "#adbbb1" : "#536259"
    readonly property color offlineDot: dark ? "#9ba9a1" : "#697970"
    readonly property string activePeerId: mesh.selectedPeerId || ""
    readonly property bool selected: activePeerId.length > 0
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
    property var fileDraft: null
    property string attachmentOwner: ""
    property var savePayload: null
    readonly property var activeAttachment: fileDraft ||
          ((attachments.voiceDraft && attachments.voiceDraft.kind) ? attachments.voiceDraft : null)
    readonly property bool canAttach: selected && selectedOnline
    onKeyboardLiftChanged: {
        scrollAfterChange()
        ensureSettingVisible()
    }
    onHeightChanged: if (typingOnPhone) {
        scrollAfterChange()
        ensureSettingVisible()
    }
    onActivePeerIdChanged: {
        mobileConversation = activePeerId.length > 0
        if (composer) restoreDraft()
        if (attachmentOwner && attachmentOwner !== activePeerId) clearAttachment()
    }
    Component.onCompleted: {
        if (activePeerId) {
            mobileConversation = true
            restoreDraft()
        }
    }
    onClosing: function(event) {
        if (Qt.platform.os === "android" && compact && mobileConversation && !settings.opened && !nameSheet.opened) {
            event.accepted = false
            leaveConversation()
        }
    }
    property var drafts: ({})
    property string draftPeer: ""
    color: canvas
    font.family: Qt.platform.os === "windows" ? "Segoe UI" : Qt.platform.os === "android" ? "Roboto" : "DejaVu Sans"

    function initials(name) {
        const chunks = (name || "?").trim().split(/\s+/)
        if (!chunks[0]) return "?"
        return (Array.from(chunks[0])[0] + (chunks.length > 1 ? Array.from(chunks[chunks.length - 1])[0] : "")).toUpperCase()
    }
    function chooseNetwork(useInternet) {
        if (internetMode === useInternet) return
        leaveConversation()
        drafts = ({})
        draftPeer = ""
        composer.clear()
        composerNotice = ""
        clearAttachment()
        if (!useInternet) relay.disconnectRelay()
        lanMesh.active = !useInternet && !lanPaused
        internetMode = useInternet
    }
    function joinRoom() {
        const url = relayUrl.text.trim()
        const room = relayRoom.text.trim()
        const token = relayKey.text.trim()
        if (!/^https:\/\//i.test(url) || !/^[A-Za-z0-9_-]{1,64}$/.test(room) ||
                !/^[A-Za-z0-9_-]{32,128}$/.test(token)) {
            connectionNotice = "Enter an HTTPS server URL, a valid room ID and its invite key."
            return
        }
        chooseNetwork(true)
        relay.connectToRelay(url, room, token, lanMesh.displayName)
        relayKey.clear()
        savedRelayLabel = room
        connectionNotice = ""
        Qt.inputMethod.hide()
        settings.close()
    }
    property string connectionNotice: ""
    property string savedRelayLabel: ""
    function showSettings(page) {
        settingsPage = page
        connectionNotice = ""
        settings.open()
    }
    property int settingsPage: 0
    onSettingsPageChanged: {
        if (settingsScroll && settingsScroll.contentItem) settingsScroll.contentItem.contentY = 0
    }
    function ensureSettingVisible() {
        if (!settings || !settings.opened || settingsPage !== 1) return
        Qt.callLater(function() {
            if (!settings.opened || settingsPage !== 1) return
            const field = [relayUrl, relayRoom, relayKey].find(item => item.activeFocus)
            const view = settingsScroll.contentItem
            if (!field || !view || view.height <= 0) return
            const y = field.mapToItem(settingsBody, 0, 0).y
            const next = y < view.contentY ? Math.max(0, y - 6) :
                Math.max(view.contentY, y + field.height + 8 - view.height)
            view.contentY = Math.min(next, Math.max(0, view.contentHeight - view.height))
        })
    }

    function enterPeer(peerId) {
        stash()
        mesh.selectPeer(peerId)
        if (compact && activePeerId === peerId) {
            mobileConversation = true
            Qt.inputMethod.hide()
        }
    }
    function leaveConversation() {
        stash()
        mobileConversation = false
        mesh.selectPeer("")
        Qt.inputMethod.hide()
    }
    function stash() {
        if (draftPeer && composer) drafts[draftPeer] = composer.text
    }
    function restoreDraft() {
        stash()
        draftPeer = activePeerId
        composer.text = drafts[draftPeer] || ""
        composerNotice = ""
        Qt.callLater(chatList.positionViewAtEnd)
    }
    function sendCurrent() {
        const text = composer.text.trim()
        if (!selected || !selectedOnline || !text.length) return
        if (mesh.send(text)) {
            composer.clear()
            composerNotice = ""
            stash()
            Qt.callLater(chatList.positionViewAtEnd)
        } else {
            composerNotice = mesh.statusText || "This message could not be sent."
        }
    }
    function clearAttachment() {
        fileDraft = null
        attachmentOwner = ""
        attachments.cancelRecording()
        attachments.clearVoiceDraft()
    }
    function chooseFile() {
        if (!canAttach || attachments.recording || activeAttachment) return
        attachmentOwner = activePeerId
        Qt.inputMethod.hide()
        openFileDialog.open()
    }
    function tapRecord() {
        if (attachments.recording) {
            attachments.stopRecording()
            return
        }
        if (!canAttach || activeAttachment) return
        attachmentOwner = activePeerId
        composerNotice = ""
        Qt.inputMethod.hide()
        attachments.startRecording()
    }
    function sendAttachment() {
        if (!canAttach || !activeAttachment || attachmentOwner !== activePeerId) return
        if (mesh.sendPayload(activeAttachment)) {
            clearAttachment()
            composerNotice = ""
            scrollAfterChange()
        } else {
            composerNotice = mesh.statusText || "This attachment could not be sent."
        }
    }
    function saveAttachment(payload) {
        savePayload = payload
        saveFileDialog.open()
    }
    function formattedDuration(seconds) {
        return Math.floor(seconds / 60) + ":" + String(seconds % 60).padStart(2, "0")
    }
    function formattedDelivery(state) {
        if (state === "sent") return win.internetMode ? "Sent to relay" : "Delivered"
        if (state === "queued") return "Queued"
        if (state === "accepted") return "Sent to relay"
        if (state === "sending") return "Sending…"
        if (state === "failed") return "Not sent"
        return state || ""
    }
    function scrollAfterChange() {
        if (!chatList) return
        Qt.callLater(function() {
            if (chatList && chatList.count > 0) chatList.positionViewAtEnd()
        })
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
    component AccentAction: Action {
        base: win.accent
        ink: win.accentInk
        filled: true
    }
    component Avatar: Rectangle {
        property string person: "?"
        property bool live: false
        property int side: 42
        implicitWidth: side
        implicitHeight: side
        radius: side * 0.29
        color: win.tone
        border.color: win.divider
        Accessible.ignored: true
        Text {
            anchors.centerIn: parent
            text: win.initials(parent.person)
            color: win.accent
            font.family: win.font.family
            font.pixelSize: parent.side * 0.31
            font.weight: Font.DemiBold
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
        anchors.fill: parent
        anchors.leftMargin: win.compact ? 0 : 20
        anchors.rightMargin: win.compact ? 0 : 20
        anchors.topMargin: win.compact ? 0 : 14
        anchors.bottomMargin: win.keyboardLift + (win.compact ? 0 : 20)

        ColumnLayout {
            anchors.fill: parent
            spacing: win.compact ? 0 : 12

            RowLayout {
                Layout.fillWidth: true
                visible: !(win.compact && win.mobileConversation && win.typingOnPhone)
                Layout.preferredHeight: win.compact ? 61 : 54
                Layout.leftMargin: win.compact ? 15 : 0
                Layout.rightMargin: win.compact ? 15 : 0
                spacing: 10

                Rectangle {
                    Layout.preferredWidth: 40
                    Layout.preferredHeight: 40
                    radius: 12
                    color: win.accent
                    Accessible.ignored: true
                    Text {
                        anchors.centerIn: parent
                        color: win.accentInk
                        text: "N"
                        font.family: win.font.family
                        font.pixelSize: 23
                        font.weight: Font.DemiBold
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 1
                    LabelText { text: "Nearline"; font.pixelSize: 18; font.weight: Font.DemiBold; Layout.fillWidth: true }
                    SmallText { text: win.internetMode ? "Internet chat · " + win.relayLabel : "Local network chat"; Layout.fillWidth: true }
                }

                RowLayout {
                    visible: !win.compact
                    spacing: 7
                    SmallDot { live: win.internetMode ? win.relayReady : !win.lanPaused }
                    SmallText { text: win.internetMode ? "PRIVATE RELAY ROOM" : "NEARBY NETWORK"; font.letterSpacing: 0.9 }
                }
                Action { objectName: "settingsButton"; text: "Settings"; onClicked: win.showSettings(0) }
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
                        visible: !win.compact || !win.mobileConversation
                        Layout.fillHeight: true
                        Layout.fillWidth: win.compact
                        Layout.preferredWidth: win.compact ? -1 : Math.max(278, Math.min(350, win.width * 0.30))
                        color: win.sidebar

                        ColumnLayout {
                            anchors.fill: parent
                            anchors.margins: win.compact ? 15 : 17
                            spacing: 10

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 6
                                Action {
                                    objectName: "chooseLocalNetwork"
                                    text: "Local"
                                    Layout.fillWidth: true
                                    checkable: true
                                    checked: !win.internetMode
                                    base: checked ? win.tone : win.raised
                                    stroke: checked ? win.accent : win.divider
                                    onClicked: {
                                        win.chooseNetwork(false)
                                        checked = Qt.binding(function() { return !win.internetMode })
                                    }
                                }
                                Action {
                                    objectName: "chooseInternetNetwork"
                                    text: "Internet"
                                    Layout.fillWidth: true
                                    checkable: true
                                    checked: win.internetMode
                                    base: checked ? win.tone : win.raised
                                    stroke: checked ? win.accent : win.divider
                                    onClicked: {
                                        win.showSettings(1)
                                        checked = Qt.binding(function() { return win.internetMode })
                                    }
                                }
                            }
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 6
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2
                                    BadgeText { text: win.internetMode ? "INTERNET ROOM" : "DISCOVERY"; Layout.fillWidth: true }
                                    LabelText { text: win.internetMode ? (win.savedRelayLabel || "Room people") : "Nearby people"; font.pixelSize: 22; font.weight: Font.DemiBold; Layout.fillWidth: true }
                                }
                                Action {
                                    objectName: "refreshButton"
                                    text: win.internetMode && !win.relayReady ? "Connect" : win.lanPaused && !win.internetMode ? "Resume" : "Refresh"
                                    Accessible.description: win.internetMode ? "Open relay connection or refresh room" : "Scan for nearby devices on this network"
                                    onClicked: {
                                        if (win.internetMode && !win.relayReady) win.showSettings(1)
                                        else if (!win.internetMode && win.lanPaused) {
                                            win.lanPaused = false
                                            lanMesh.active = true
                                        } else mesh.refresh()
                                    }
                                }
                            }
                            SmallText {
                                text: win.internetMode ? (relay.statusText || win.relayLabel) :
                                      win.lanPaused ? "Local discovery is paused." : "Open Nearline on another device using the same Wi-Fi or LAN."
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                                Layout.bottomMargin: 6
                            }

                            Item {
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                ListView {
                                    id: peopleList
                                    objectName: "peerList"
                                    anchors.fill: parent
                                    model: win.peerData
                                    clip: true
                                    spacing: 6
                                    boundsBehavior: Flickable.StopAtBounds
                                    ScrollBar.vertical: ScrollBar {}
                                    delegate: Button {
                                        id: peerRow
                                        required property var modelData
                                        readonly property bool active: modelData.id === win.activePeerId
                                        objectName: "peerRow_" + modelData.id
                                        width: peopleList.width
                                        height: 64
                                        hoverEnabled: true
                                        Accessible.name: modelData.name + (modelData.online ? (win.internetMode ? ", online" : ", nearby") : ", offline")
                                        Accessible.description: "Open conversation"
                                        onClicked: win.enterPeer(modelData.id)
                                        background: Rectangle {
                                            radius: 13
                                            color: peerRow.active ? win.tone : ((peerRow.hovered || peerRow.down) ? win.raised : "transparent")
                                            border.color: peerRow.visualFocus ? win.accent : (peerRow.active ? win.divider : "transparent")
                                            border.width: peerRow.visualFocus ? 2 : 1
                                        }
                                        contentItem: RowLayout {
                                            spacing: 10
                                            Avatar { person: peerRow.modelData.name; live: !!peerRow.modelData.online }
                                            ColumnLayout {
                                                Layout.fillWidth: true
                                                spacing: 2
                                                LabelText { text: peerRow.modelData.name; font.weight: Font.DemiBold; Layout.fillWidth: true }
                                                SmallText { text: peerRow.modelData.online ? (win.internetMode ? "Online" : "Nearby") : "Offline"; Layout.fillWidth: true }
                                            }
                                            LabelText { text: "›"; visible: win.compact; font.pixelSize: 21; color: win.hint; Accessible.ignored: true }
                                        }
                                    }
                                }

                                Rectangle {
                                    id: emptyPeerCard
                                    visible: peopleList.count === 0
                                    width: parent.width
                                    implicitHeight: emptyPeople.implicitHeight + 27
                                    radius: 13
                                    color: win.raised
                                    border.color: win.divider
                                    ColumnLayout {
                                        id: emptyPeople
                                        anchors.left: parent.left
                                        anchors.right: parent.right
                                        anchors.top: parent.top
                                        anchors.margins: 13
                                        spacing: 7
                                        SmallDot {}
                                        LabelText { text: win.internetMode ? (win.relayReady ? "You’re first in the room" : win.relayLabel) :
                                                         (win.lanPaused ? "Discovery paused" : "No one nearby yet"); font.weight: Font.DemiBold; Layout.fillWidth: true }
                                        SmallText {
                                            text: win.internetMode ? (win.relayReady ? "Others can join with the same server, room ID and invite key." : "Use Connection settings to join or reconnect.") :
                                                  win.lanPaused ? "Resume to find people on this network." : "Both devices need Nearline open. Guest Wi-Fi may block discovery."
                                            wrapMode: Text.WordWrap
                                            Layout.fillWidth: true
                                        }
                                    }
                                }
                                Item {
                                    visible: win.compact && peopleList.count === 0 && height >= 150
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.top: emptyPeerCard.bottom
                                    anchors.bottom: parent.bottom
                                    ColumnLayout {
                                        anchors.centerIn: parent
                                        width: Math.min(290, parent.width)
                                        spacing: 3
                                        Radar {
                                            Layout.alignment: Qt.AlignHCenter
                                            Layout.preferredWidth: Math.min(210, parent.parent.height - 44)
                                            Layout.preferredHeight: Layout.preferredWidth
                                            accent: win.accent
                                            ink: win.canvas
                                            surface: win.tone
                                            motion: !preferences.reduceMotion
                                        }
                                        BadgeText { Layout.fillWidth: true; horizontalAlignment: Text.AlignHCenter; text: win.internetMode ? "ROOM PRESENCE" : "LOCAL DISCOVERY" }
                                    }
                                }
                            }

                            Rectangle {
                                Layout.fillWidth: true
                                Layout.preferredHeight: 66
                                color: win.raised
                                border.color: win.divider
                                radius: 13
                                RowLayout {
                                    anchors.fill: parent
                                    anchors.margins: 9
                                    spacing: 8
                                    Avatar { person: mesh.displayName; side: 36 }
                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 2
                                        LabelText { text: mesh.displayName || "This device"; font.weight: Font.DemiBold; Layout.fillWidth: true }
                                        SmallText { text: win.internetMode ? "Shared with this room" : win.lanPaused ? "Discovery paused" : "Visible to nearby devices"; Layout.fillWidth: true }
                                    }
                                    Action { objectName: "editNameButton"; text: "Edit"; Accessible.name: "Edit display name"; onClicked: openName() }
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

                    Item {
                        objectName: "conversationPane"
                        visible: !win.compact || win.mobileConversation
                        Layout.fillWidth: true
                        Layout.fillHeight: true

                        ColumnLayout {
                            anchors.fill: parent
                            spacing: 0

                            Rectangle {
                                visible: win.selected || (win.compact && win.mobileConversation)
                                Layout.fillWidth: true
                                Layout.preferredHeight: win.typingOnPhone && win.compact ? 54 : 67
                                color: win.sidebar
                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: win.compact ? 10 : 20
                                    anchors.rightMargin: win.compact ? 10 : 20
                                    spacing: 10
                                    Action {
                                        visible: win.compact
                                        objectName: "backToPeopleButton"
                                        text: "Back"
                                        Accessible.name: win.internetMode ? "Back to room people" : "Back to nearby people"
                                        onClicked: win.leaveConversation()
                                    }
                                    Avatar { person: mesh.selectedPeerName; live: win.selectedOnline; side: 39 }
                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 2
                                        LabelText { text: mesh.selectedPeerName || "Conversation"; font.pixelSize: 17; font.weight: Font.DemiBold; Layout.fillWidth: true }
                                        SmallText { text: win.selectedOnline ? (win.internetMode ? "Online · Via relay" : "Nearby · Ready to chat") : "Offline · Messages unavailable"; Layout.fillWidth: true }
                                    }
                                }
                                Rectangle { width: parent.width; height: 1; anchors.bottom: parent.bottom; color: win.divider }
                            }

                            Item {
                                Layout.fillWidth: true
                                Layout.fillHeight: true

                                ListView {
                                    id: chatList
                                    objectName: "messageList"
                                    visible: win.selected && count > 0
                                    anchors.fill: parent
                                    anchors.leftMargin: win.compact ? 12 : 22
                                    anchors.rightMargin: win.compact ? 12 : 22
                                    topMargin: 15
                                    bottomMargin: 15
                                    spacing: 10
                                    model: win.selected ? win.messageData : []
                                    clip: true
                                    boundsBehavior: Flickable.StopAtBounds
                                    onCountChanged: win.scrollAfterChange()
                                    ScrollBar.vertical: ScrollBar {}

                                    delegate: Item {
                                        id: messageRow
                                        required property var modelData
                                        readonly property bool outbound: !!modelData.outgoing
                                        readonly property bool media: modelData.kind === "voice" || modelData.kind === "file"
                                        readonly property bool voice: modelData.kind === "voice"
                                        width: chatList.width
                                        height: messageBody.implicitHeight + 17
                                        Accessible.role: media ? Accessible.Grouping : Accessible.StaticText
                                        Accessible.name: (outbound ? "You: " : mesh.selectedPeerName + ": ") +
                                                         (media ? (voice ? "Voice note" : (modelData.name || "File")) : modelData.text)

                                        ColumnLayout {
                                            id: messageBody
                                            anchors.top: parent.top
                                            x: messageRow.outbound ? parent.width - width - 8 : 0
                                            width: messageRow.media ? Math.min(parent.width * 0.86, 360) :
                                                   Math.min(parent.width * 0.79, 560, Math.max(Math.min(parent.width * 0.79, 125), messageLabel.implicitWidth + 26))
                                            spacing: 4

                                            Rectangle {
                                                Layout.fillWidth: true
                                                visible: !messageRow.media
                                                implicitHeight: messageLabel.implicitHeight + 20
                                                radius: 14
                                                color: messageRow.outbound ? win.tone : win.raised
                                                border.color: win.divider
                                                LabelText {
                                                    id: messageLabel
                                                    anchors.fill: parent
                                                    anchors.leftMargin: 12
                                                    anchors.rightMargin: 12
                                                    anchors.topMargin: 10
                                                    anchors.bottomMargin: 10
                                                    text: messageRow.modelData.text || ""
                                                    textFormat: Text.PlainText
                                                    wrapMode: Text.Wrap
                                                    elide: Text.ElideNone
                                                    color: win.ink
                                                    font.pixelSize: 15
                                                }
                                            }
                                            Rectangle {
                                                visible: messageRow.media
                                                Layout.fillWidth: true
                                                implicitHeight: mediaDetails.implicitHeight + 22
                                                radius: 14
                                                color: messageRow.outbound ? win.tone : win.raised
                                                border.color: win.divider
                                                ColumnLayout {
                                                    id: mediaDetails
                                                    anchors.fill: parent
                                                    anchors.margins: 11
                                                    spacing: 6
                                                    BadgeText {
                                                        Layout.fillWidth: true
                                                        text: messageRow.voice ? "VOICE NOTE" : "FILE ATTACHMENT"
                                                    }
                                                    LabelText {
                                                        visible: !messageRow.voice
                                                        Layout.fillWidth: true
                                                        text: messageRow.modelData.name || "Attachment"
                                                    }
                                                    RowLayout {
                                                        Layout.fillWidth: true
                                                        Action {
                                                            visible: messageRow.voice
                                                            objectName: "playVoiceNoteButton"
                                                            text: "Play"
                                                            Accessible.name: "Play voice note"
                                                            onClicked: attachments.play(messageRow.modelData)
                                                        }
                                                        Action {
                                                            objectName: "saveAttachmentButton"
                                                            text: "Save as…"
                                                            Accessible.name: "Save attachment"
                                                            onClicked: win.saveAttachment(messageRow.modelData)
                                                        }
                                                        Item { Layout.fillWidth: true }
                                                    }
                                                }
                                            }
                                            SmallText {
                                                Layout.fillWidth: true
                                                horizontalAlignment: messageRow.outbound ? Text.AlignRight : Text.AlignLeft
                                                text: [messageRow.modelData.time || "", messageRow.outbound ? win.formattedDelivery(messageRow.modelData.delivery) : ""].filter(Boolean).join("  ·  ")
                                                color: messageRow.modelData.delivery === "failed" ? (win.dark ? "#ffac98" : "#973627") : win.hint
                                            }
                                        }
                                    }
                                }

                                ColumnLayout {
                                    visible: !win.selected || chatList.count === 0
                                    anchors.centerIn: parent
                                    width: Math.min(parent.width - 30, 430)
                                    spacing: 8

                                    Radar {
                                        id: emptyRadar
                                        Layout.alignment: Qt.AlignHCenter
                                        Layout.preferredWidth: Math.max(64, Math.min(226, parent.parent.height * 0.55))
                                        Layout.preferredHeight: Layout.preferredWidth
                                        accent: win.accent
                                        ink: win.canvas
                                        surface: win.tone
                                        motion: !preferences.reduceMotion && !win.selected
                                    }
                                    BadgeText {
                                        Layout.fillWidth: true
                                        horizontalAlignment: Text.AlignHCenter
                                        text: win.internetMode ? "PRIVATE RELAY ROOM" : win.selected ? "DIRECT CONVERSATION" : "LOCAL ONLY"
                                    }
                                    LabelText {
                                        Layout.fillWidth: true
                                        horizontalAlignment: Text.AlignHCenter
                                        font.weight: Font.DemiBold
                                        font.pixelSize: win.compact ? 23 : 29
                                        wrapMode: Text.WordWrap
                                        text: win.selected ? (win.selectedOnline ? "Say hello." : "This person is offline.") : (win.internetMode ? "Start an internet chat." : "Start a nearby chat.")
                                    }
                                    SmallText {
                                        Layout.fillWidth: true
                                        horizontalAlignment: Text.AlignHCenter
                                        font.pixelSize: 14
                                        wrapMode: Text.WordWrap
                                        text: win.selected
                                              ? (win.selectedOnline ? "Your first message starts the conversation." : "You can write a draft while you wait for them to come back.")
                                              : (win.internetMode ? "Pick a person from the list to chat through your relay." : "Pick a person from the list to talk directly over your local network.")
                                    }
                                }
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
                            Rectangle {
                                visible: win.selected
                                Layout.fillWidth: true
                                Layout.preferredHeight: composerStack.implicitHeight + (win.typingOnPhone ? 12 : 20)
                                color: win.sidebar
                                Rectangle { width: parent.width; height: 1; color: win.divider }
                                ColumnLayout {
                                    id: composerStack
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.verticalCenter: parent.verticalCenter
                                    anchors.leftMargin: win.compact ? 10 : 17
                                    anchors.rightMargin: win.compact ? 10 : 17
                                    spacing: 7

                                    RowLayout {
                                        visible: !!win.activeAttachment || attachments.recording || !win.typingOnPhone
                                        Layout.fillWidth: true
                                        spacing: 7
                                        Action {
                                            objectName: "attachFileButton"
                                            visible: !win.activeAttachment && !attachments.recording
                                            text: "＋ File"
                                            Accessible.name: "Attach a file"
                                            enabled: win.canAttach
                                            onClicked: win.chooseFile()
                                        }
                                        Action {
                                            objectName: "recordVoiceButton"
                                            visible: !win.activeAttachment
                                            text: attachments.recording ? "Stop · " + win.formattedDuration(attachments.recordingSeconds) : "Voice"
                                            Accessible.name: attachments.recording ? "Finish recording voice note" : "Record voice note"
                                            enabled: win.canAttach || attachments.recording
                                            onClicked: win.tapRecord()
                                        }
                                        Action {
                                            objectName: "discardAttachmentButton"
                                            visible: !!win.activeAttachment || attachments.recording
                                            text: "Discard"
                                            onClicked: win.clearAttachment()
                                        }
                                        SmallText {
                                            visible: !!win.activeAttachment
                                            Layout.fillWidth: true
                                            text: win.activeAttachment
                                                  ? (win.activeAttachment.kind === "voice" ? "Voice note" : win.activeAttachment.name) : ""
                                        }
                                        Item { Layout.fillWidth: true; visible: !win.activeAttachment }
                                        Action {
                                            visible: !!win.activeAttachment && win.activeAttachment.kind === "voice"
                                            text: "Play"
                                            Accessible.name: "Preview recorded voice note"
                                            onClicked: attachments.play(win.activeAttachment)
                                        }
                                        AccentAction {
                                            objectName: "sendAttachmentButton"
                                            visible: !!win.activeAttachment
                                            text: "Send"
                                            Accessible.name: "Send attachment"
                                            enabled: win.canAttach
                                            onClicked: win.sendAttachment()
                                        }
                                    }

                                    RowLayout {
                                        Layout.fillWidth: true
                                        spacing: 8
                                        TextField {
                                            id: composer
                                            objectName: "messageInput"
                                            Layout.fillWidth: true
                                            implicitHeight: 48
                                            enabled: win.selected
                                            placeholderText: win.selectedOnline ? "Write a message" : "Write a draft"
                                            Accessible.name: "Message"
                                            color: win.ink
                                            placeholderTextColor: win.hint
                                            selectionColor: win.accent
                                            selectedTextColor: win.accentInk
                                            font.pixelSize: 15
                                            maximumLength: 2000
                                            leftPadding: 13
                                            rightPadding: 13
                                            background: Rectangle {
                                                radius: 12
                                                color: win.raised
                                                border.color: composer.activeFocus ? win.accent : win.divider
                                                border.width: composer.activeFocus ? 2 : 1
                                            }
                                            onAccepted: if (preferences.sendOnEnter) win.sendCurrent()
                                            onTextEdited: win.composerNotice = ""
                                        }
                                        AccentAction {
                                            objectName: "sendButton"
                                            text: "Send"
                                            Layout.preferredHeight: 48
                                            enabled: win.selectedOnline && composer.text.trim().length > 0
                                            onClicked: win.sendCurrent()
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }

            RowLayout {
                visible: !win.compact
                Layout.fillWidth: true
                spacing: 7
                SmallDot { live: win.someoneNearby }
                SmallText { Layout.fillWidth: true; text: mesh.statusText || "Nearline is looking for nearby devices." }
                SmallText { text: win.internetMode ? "VIA HTTPS RELAY" : "DIRECT DEVICE-TO-DEVICE"; font.letterSpacing: 0.9 }
            }
        }
    }

    function openName() {
        nameField.text = mesh.displayName || ""
        nameSheet.open()
        nameField.forceActiveFocus()
        nameField.selectAll()
    }
    function saveName() {
        const candidate = nameField.text.trim()
        if (!candidate.length) return
        lanMesh.displayName = candidate
        relay.displayName = candidate
        nameSheet.close()
        Qt.inputMethod.hide()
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
        id: nameSheet
        objectName: "nameSheet"
        contentItem: ColumnLayout {
            spacing: 12
            BadgeText { text: "YOUR DEVICE"; Layout.fillWidth: true }
            LabelText { text: "Display name"; font.pixelSize: 23; font.weight: Font.DemiBold; Layout.fillWidth: true }
            SmallText { text: "This is the name people see in chats."; wrapMode: Text.WordWrap; Layout.fillWidth: true }
            TextField {
                id: nameField
                objectName: "displayNameInput"
                Accessible.name: "Display name"
                Layout.fillWidth: true
                implicitHeight: 46
                leftPadding: 12
                rightPadding: 12
                color: win.ink
                maximumLength: 32
                background: Rectangle { radius: 10; color: win.raised; border.color: nameField.activeFocus ? win.accent : win.divider }
                onAccepted: win.saveName()
            }
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                Action { text: "Cancel"; onClicked: nameSheet.close() }
                AccentAction { text: "Save"; objectName: "saveDisplayName"; enabled: nameField.text.trim().length > 0; onClicked: win.saveName() }
            }
        }
    }
    component SettingInput: TextField {
        id: settingField
        Layout.fillWidth: true
        implicitHeight: 44
        color: win.ink
        placeholderTextColor: win.hint
        selectionColor: win.accent
        selectedTextColor: win.accentInk
        leftPadding: 11
        rightPadding: 11
        onActiveFocusChanged: if (activeFocus) win.ensureSettingVisible()
        background: Rectangle {
            radius: 10
            color: win.raised
            border.color: settingField.activeFocus ? win.accent : win.divider
            border.width: settingField.activeFocus ? 2 : 1
        }
    }
    component SettingsTab: Action {
        id: tab
        required property int page
        Layout.fillWidth: true
        checkable: true
        checked: win.settingsPage === page
        base: checked ? win.tone : win.raised
        stroke: checked ? win.accent : win.divider
        onClicked: {
            win.settingsPage = page
            checked = Qt.binding(function() { return win.settingsPage === tab.page })
            Qt.inputMethod.hide()
        }
    }
    Sheet {
        id: settings
        objectName: "settingsSheet"
        width: Math.min(488, win.width - 22)
        height: Math.max(168, Math.min(win.height - win.keyboardLift - 24,
                                      win.settingsPage === 0 ? 445 : win.settingsPage === 2 ? 365 : 530))
        padding: win.compact ? 12 : 18
        onClosed: {
            relayKey.clear()
            Qt.inputMethod.hide()
        }
        contentItem: ColumnLayout {
            spacing: 10
            RowLayout {
                Layout.fillWidth: true
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 2
                    BadgeText { text: "MAKE NEARLINE YOURS"; Layout.fillWidth: true }
                    LabelText { text: "Settings"; font.pixelSize: 23; font.weight: Font.DemiBold; Layout.fillWidth: true }
                }
                Action { text: "Done"; objectName: "closeSettings"; onClicked: settings.close() }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 5
                SettingsTab { page: 0; text: "Appearance"; objectName: "appearanceSettingsTab" }
                SettingsTab { page: 1; text: "Connection"; objectName: "connectionSettingsTab" }
                SettingsTab { page: 2; text: "Chat"; objectName: "chatSettingsTab" }
            }
            Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: win.divider }
            ScrollView {
                id: settingsScroll
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                contentWidth: availableWidth
                contentHeight: settingsBody.implicitHeight + 10
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

                ColumnLayout {
                    id: settingsBody
                    width: Math.max(0, settingsScroll.availableWidth - 7)
                    spacing: 8

                    ColumnLayout {
                        Layout.fillWidth: true
                        visible: win.settingsPage === 0
                        spacing: 9
                        BadgeText { text: "APPEARANCE"; Layout.fillWidth: true }
                        SmallText { text: "Choose your mode and highlight color."; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                        LabelText { text: "Mode"; font.weight: Font.DemiBold; Layout.topMargin: 4 }
                        RowLayout {
                            Layout.fillWidth: true
                            ButtonGroup { id: modeGroup }
                            Action {
                                objectName: "darkThemeButton"
                                text: "Dark"
                                Layout.fillWidth: true
                                checkable: true
                                autoExclusive: true
                                ButtonGroup.group: modeGroup
                                checked: win.dark
                                base: win.dark ? win.tone : win.raised
                                stroke: win.dark ? win.accent : win.divider
                                onClicked: preferences.themeMode = "dark"
                            }
                            Action {
                                objectName: "lightThemeButton"
                                text: "Light"
                                Layout.fillWidth: true
                                checkable: true
                                autoExclusive: true
                                ButtonGroup.group: modeGroup
                                checked: !win.dark
                                base: !win.dark ? win.tone : win.raised
                                stroke: !win.dark ? win.accent : win.divider
                                onClicked: preferences.themeMode = "light"
                            }
                        }
                        LabelText { text: "Palette"; font.weight: Font.DemiBold; Layout.topMargin: 4 }
                        RowLayout {
                            Layout.fillWidth: true
                            ButtonGroup { id: paletteGroup }
                            PaletteAction { key: "aurora"; text: "Aurora"; swatch: "#72b88d"; ButtonGroup.group: paletteGroup }
                            PaletteAction { key: "ember"; text: "Ember"; swatch: "#df9a72"; ButtonGroup.group: paletteGroup }
                            PaletteAction { key: "iris"; text: "Iris"; swatch: "#ae91dd"; ButtonGroup.group: paletteGroup }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            LabelText { text: "Reduce motion"; Layout.fillWidth: true }
                            Switch {
                                objectName: "reduceMotionToggle"
                                Accessible.name: "Reduce motion"
                                checked: preferences.reduceMotion
                                onToggled: preferences.reduceMotion = checked
                            }
                        }
                        SmallText { text: "Pause the radar animations."; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        visible: win.settingsPage === 1
                        spacing: 8
                        BadgeText { text: "INTERNET ROOM"; Layout.fillWidth: true }
                        LabelText { text: win.relayLabel; font.weight: Font.DemiBold; Layout.fillWidth: true }
                        SmallText { text: "Get these three details from the room owner. Internet mode pauses local discovery."; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                        SettingInput {
                            id: relayUrl
                            objectName: "relayServerInput"
                            Accessible.name: "Relay HTTPS address"
                            placeholderText: "https://chat.example.com"
                            inputMethodHints: Qt.ImhUrlCharactersOnly | Qt.ImhNoPredictiveText
                            maximumLength: 255
                        }
                        SettingInput {
                            id: relayRoom
                            objectName: "relayRoomInput"
                            Accessible.name: "Room ID"
                            placeholderText: "Room ID"
                            inputMethodHints: Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText
                            maximumLength: 64
                        }
                        SettingInput {
                            id: relayKey
                            objectName: "relayKeyInput"
                            Accessible.name: "Invite key"
                            placeholderText: "Invite key"
                            echoMode: TextInput.Password
                            inputMethodHints: Qt.ImhHiddenText | Qt.ImhSensitiveData | Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
                            maximumLength: 128
                            onAccepted: win.joinRoom()
                        }
                        LabelText {
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            visible: win.connectionNotice.length > 0
                            color: win.dark ? "#ffac98" : "#973627"
                            text: win.connectionNotice
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            Action {
                                visible: win.internetMode
                                text: "Back to local"
                                objectName: "disconnectRelayButton"
                                onClicked: win.chooseNetwork(false)
                            }
                            Item { Layout.fillWidth: true }
                            AccentAction {
                                text: "Join room"
                                objectName: "joinRelayButton"
                                enabled: relayUrl.text.trim().length > 0 && relayRoom.text.trim().length > 0 && relayKey.text.trim().length > 0
                                onClicked: win.joinRoom()
                            }
                        }
                        SmallText { text: "The invite key is not saved. The relay can read room traffic; it is not end-to-end encrypted."; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: win.divider }
                        RowLayout {
                            Layout.fillWidth: true
                            LabelText { text: "Pause local discovery"; Layout.fillWidth: true }
                            Switch {
                                objectName: "pauseLocalDiscoveryToggle"
                                Accessible.name: "Pause local discovery"
                                checked: win.lanPaused
                                onToggled: {
                                    win.lanPaused = checked
                                    if (!win.internetMode) {
                                        if (checked) win.leaveConversation()
                                        lanMesh.active = !checked
                                    }
                                }
                            }
                        }
                        SmallText { text: "Hide this device and stop listening for nearby chats for this session."; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        visible: win.settingsPage === 2
                        spacing: 8
                        BadgeText { text: "COMPOSER"; Layout.fillWidth: true }
                        RowLayout {
                            Layout.fillWidth: true
                            LabelText { text: "Enter sends a message"; Layout.fillWidth: true }
                            Switch {
                                objectName: "sendOnEnterToggle"
                                Accessible.name: "Enter sends a message"
                                checked: preferences.sendOnEnter
                                onToggled: preferences.sendOnEnter = checked
                            }
                        }
                        SmallText { text: "Turn this off to send only with the Send button."; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: win.divider }
                        BadgeText { text: "FILES, VOICE & PRIVACY"; Layout.fillWidth: true }
                        SmallText { text: "Attachments are limited to 5 MiB. They stay in this session unless you save them. Voice notes never send until you tap Send."; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                        SmallText { text: "Do not open unfamiliar files. Local chat is not encrypted. Internet chat uses HTTPS, but the relay operator can read it."; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                    }
                }
            }
        }
        onOpened: if (settingsScroll.contentItem) settingsScroll.contentItem.contentY = 0
    }

    FileDialog {
        id: openFileDialog
        objectName: "openFileDialog"
        title: "Choose a file up to 5 MiB"
        fileMode: FileDialog.OpenFile
        onAccepted: {
            if (win.attachmentOwner !== win.activePeerId || !win.canAttach) return
            const payload = attachments.prepareFile(selectedFile)
            win.fileDraft = payload.kind ? payload : null
            win.composerNotice = ""
        }
        onRejected: win.attachmentOwner = ""
    }
    FileDialog {
        id: saveFileDialog
        objectName: "saveFileDialog"
        title: win.savePayload && win.savePayload.name
               ? "Save " + win.savePayload.name : "Save attachment"
        fileMode: FileDialog.SaveFile
        onAccepted: {
            if (win.savePayload) attachments.save(win.savePayload, selectedFile)
            win.savePayload = null
        }
        onRejected: win.savePayload = null
    }

    Shortcut {
        sequence: "Esc"
        enabled: win.compact && win.mobileConversation && !settings.opened && !nameSheet.opened
        onActivated: win.leaveConversation()
    }
}
