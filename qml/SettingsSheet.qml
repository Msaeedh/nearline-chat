pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs

Popup {
    id: sheet
    required property var appWindow
    required property var roomHub
    required property var localMesh
    required property var prefs
    required property var alertCenter
    required property var inviteTools
    property var host: null

    property int category: -1
    property string connectionPage: "main"
    property string joinNetwork: ""
    property bool roomEntry: false
    property bool attempted: false
    property string feedback: ""
    property bool feedbackIsError: false
    readonly property bool wide: width >= 610
    readonly property bool phone: Qt.platform.os === "android" || Qt.platform.os === "ios"
    readonly property bool light: prefs.themeMode === "light"
    readonly property bool hacker: prefs.themeMode === "hacker"
    readonly property color surface: hacker ? appWindow.sidebar : light ? "#f5f4ed" : "#101814"
    readonly property color panel: hacker ? appWindow.raised : light ? "#ffffff" : "#18241f"
    readonly property color line: hacker ? appWindow.divider : light ? "#cbd3c8" : "#34473e"
    readonly property color titleInk: hacker ? appWindow.ink : light ? "#1d2b24" : "#f0f7f1"
    readonly property color quietInk: hacker ? appWindow.hint : light ? "#4c5f54" : "#bacbc1"
    readonly property color red: light ? "#a62827" : "#ff9f9e"
    readonly property color highlight: appWindow.accent
    readonly property color highlightInk: appWindow.accentInk
    readonly property color selectedPanel: appWindow.tone
    readonly property int nearbyOnline: localMesh.peers.filter(peer => peer.online).length
    readonly property int hostedCount: roomHub.roomList.filter(room => room.deviceHosted).length
    readonly property int relayCount: roomHub.roomList.length - hostedCount
    readonly property int onlineRoomCount: roomHub.roomList.filter(room => room.state === "online").length
    property string profileNameError: ""
    property string profilePhotoError: ""
    property string profileFeedback: ""
    function hostedMembership(name) {
        return host && host.active ? roomHub.roomList.find(function(room) {
            return room.address === sheet.host.address && room.room === name
        }) || null : null
    }
    readonly property var categories: [
        {title: "Appearance", detail: "Theme and palette", test: "appearanceSettingsTab"},
        {title: "Connection", detail: "Join or host a room", test: "connectionSettingsTab"},
        {title: "Chat", detail: "Composer and attachments", test: "chatSettingsTab"},
        {title: "Alerts", detail: "Messages and room activity", test: "alertsSettingsTab"},
        {title: "Profile", detail: "Name and profile picture", test: "profileSettingsTab"}
    ]

    objectName: "settingsSheet"
    width: Math.min(780, appWindow.width - 22)
    height: Math.max(168, Math.min(category === 1 ? 655 : category === 4 ? 630 : 510,
                                   appWindow.height - appWindow.keyboardLift - 24))
    padding: wide ? 20 : 13
    x: Math.round((appWindow.width - width) / 2)
    y: Math.max(8, Math.round((appWindow.height - appWindow.keyboardLift - height) / 2))
    modal: true
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    background: Rectangle { radius: 21; color: sheet.surface; border.color: sheet.line }
    Overlay.modal: Rectangle { color: sheet.light ? "#66334036" : "#aa060b08" }
    onClosed: {
        if (roomHub.joining) roomHub.cancelJoin()
        relayKey.clear()
        pastedInvite.clear()
        if (category === 4) prefs.beginProfileEdit()
        joinNetwork = ""
        roomEntry = false
        Qt.inputMethod.hide()
    }
    onOpened: resetScroll()
    onCategoryChanged: if (category === 4) beginProfile()
    Timer {
        interval: 10000
        repeat: true
        running: sheet.opened && sheet.connectionPage === "host" && !!sheet.host
                 && Qt.application.state === Qt.ApplicationActive
        onTriggered: if (!hostAddress.popup.visible) sheet.host.refreshNetworks()
    }

    function beginProfile() {
        settingsProfileName.text = localMesh.displayName
        prefs.beginProfileEdit()
        profileNameError = ""
        profilePhotoError = ""
        profileFeedback = ""
    }
    function saveProfile() {
        const name = localMesh.normalizedDisplayName(settingsProfileName.text)
        profileFeedback = ""
        if (!name.length) {
            profileNameError = "Enter a display name."
            settingsProfileName.forceActiveFocus()
            return
        }
        if (!prefs.saveProfilePhoto()) {
            profilePhotoError = "Could not save your photo on this device."
            return
        }
        localMesh.displayName = name
        roomHub.setDisplayName(name)
        settingsProfileName.text = name
        profileNameError = ""
        profilePhotoError = ""
        profileFeedback = "Profile saved."
        Qt.inputMethod.hide()
    }
    FileDialog {
        id: settingsPhotoPicker
        objectName: "settingsProfilePhotoPicker"
        title: "Choose a profile photo"
        fileMode: FileDialog.OpenFile
        nameFilters: ["Images (*.jpg *.jpeg *.png)"]
        onAccepted: {
            if (sheet.opened && sheet.category === 4) {
                sheet.profileFeedback = ""
                sheet.profilePhotoError = sheet.prefs.chooseProfilePhoto(selectedFile) ? ""
                    : "Choose a readable JPEG or PNG image up to 12 MiB."
            }
        }
    }

    function resetScroll() {
        if (settingsScroll.contentItem) settingsScroll.contentItem.contentY = 0
    }
    function clearValidation() {
        attempted = false
        feedback = ""
        feedbackIsError = false
    }
    function openCategory(index) {
        roomEntry = false
        joinNetwork = ""
        category = index < 0 && wide ? 0 : index
        if (category === 4) beginProfile()
        openConnectionPage("main")
        open()
    }
    function openRoomConnection(page) {
        roomEntry = true
        joinNetwork = page === "joinLocal" ? "local" : page === "joinInternet" ? "internet" : ""
        category = 1
        openConnectionPage(joinNetwork.length ? "join" : page)
        open()
    }
    function openConnectionPage(page) {
        if (connectionPage === "join" && page !== "join" && roomHub.joining) roomHub.cancelJoin()
        clearValidation()
        connectionPage = page
        if (page === "host" && host) host.refreshNetworks()
        Qt.inputMethod.hide()
        resetScroll()
    }
    function ensureFieldVisible() {
        if (!opened || (category !== 1 && category !== 4)) return
        Qt.callLater(function() {
            if (!sheet.opened || (sheet.category !== 1 && sheet.category !== 4)) return
            const field = [pastedInvite, relayUrl, relayRoom, relayKey, createRelayUrl, hostRoom, settingsProfileName].find(item => item.activeFocus)
            const view = settingsScroll.contentItem
            if (!field || !view || view.height <= 0) return
            const y = field.mapToItem(settingsBody, 0, 0).y
            const target = y < view.contentY ? Math.max(0, y - 10) :
                Math.max(view.contentY, y + field.height + 12 - view.height)
            view.contentY = Math.min(target, Math.max(0, view.contentHeight - view.height))
        })
    }
    function validRelayUrl(value) {
        return /^https:\/\/[^\s\/?#@]+(?:\/[^\s?#]*)?$/i.test(value)
    }
    function validJoinAddress(value) {
        return validRelayUrl(value) || inviteTools.validDeviceHostAddress(value)
    }
    function fillInvite(value) {
        const fields = inviteTools.parseInvite(value)
        if (!opened) {
            roomEntry = true
            joinNetwork = fields && fields.address ? (validRelayUrl(String(fields.address)) ? "internet" : "local") : ""
        }
        category = 1
        openConnectionPage("join")
        open()
        if (!fields || !fields.address || !fields.room || !fields.key) {
            feedbackIsError = true
            feedback = "This is not a valid Nearline invite."
            return false
        }
        relayUrl.text = String(fields.address)
        relayRoom.text = String(fields.room)
        relayKey.text = String(fields.key)
        pastedInvite.clear()
        feedback = fields.title ? "Invite for " + fields.title + ". Review the server address, then choose Join room."
                                : "Invite loaded. Review the server address, then choose Join room."
        return true
    }
    function validAddressForJoin(value) {
        if (!validJoinAddress(value)) return false
        if (joinNetwork === "internet") return validRelayUrl(value)
        if (joinNetwork === "local") return !validRelayUrl(value)
        return true
    }
    function joinRoom() {
        attempted = true
        feedback = ""
        if (!validAddressForJoin(relayUrl.text.trim())) { relayUrl.forceActiveFocus(); return }
        if (!/^[A-Za-z0-9_-]{1,64}$/.test(relayRoom.text.trim())) { relayRoom.forceActiveFocus(); return }
        if (!/^[A-Za-z0-9_-]{32,128}$/.test(relayKey.text.trim())) { relayKey.forceActiveFocus(); return }
        if (roomHub.joining) return
        if (appWindow.joinSettingsRoom(relayUrl.text.trim(), relayRoom.text.trim(), relayKey.text.trim())) {
            if (!roomHub.joining) {
                if (appWindow.finishSettingsJoin()) close()
                return
            }
            feedbackIsError = false
            feedback = "Checking the room and invite…"
        } else if (opened) {
            feedbackIsError = true
            feedback = roomHub.statusText || "Could not join this room. Check the address and invite key."
        }
    }
    Connections {
        target: sheet.roomHub
        function onJoinFinished(ok) {
            if (!sheet.opened || sheet.connectionPage !== "join") return
            if (ok) {
                if (sheet.appWindow.finishSettingsJoin()) sheet.close()
            } else {
                sheet.feedbackIsError = true
                sheet.feedback = sheet.roomHub.statusText || "Could not join this room. Check the address and invite key."
            }
        }
    }
    function createOnRelay() {
        attempted = true
        if (!validRelayUrl(createRelayUrl.text.trim())) { createRelayUrl.forceActiveFocus(); return }
        if (roomHub.creating) return
        if (appWindow.createSettingsRoom(createRelayUrl.text.trim())) {
            feedbackIsError = false
            feedback = ""
        }
    }
    function activeHostIp() {
        const match = host && host.active ? /^http:\/\/([0-9.]+):\d+$/.exec(String(host.address)) : null
        return match ? match[1] : ""
    }
    function startHosting() {
        attempted = true
        const name = hostRoom.text.trim()
        if (!/^[A-Za-z0-9_-]{1,64}$/.test(name)) { hostRoom.forceActiveFocus(); return }
        if (!host) {
            feedbackIsError = true
            feedback = "Device hosting is not available here."
            return
        }
        const selectedAddress = host.active ? activeHostIp() : hostAddress.currentText
        if (!selectedAddress.length) {
            feedbackIsError = true
            feedback = "Connect to a trusted Wi‑Fi or private network and refresh the list."
            return
        }
        const localRoomKnown = roomHub.roomList.some(function(entry) {
            return entry.deviceHosted && entry.room === name
                && String(entry.address).startsWith("http://" + selectedAddress + ":")
        })
        if (roomHub.roomList.length >= roomHub.roomCapacity && !localRoomKnown) {
            feedbackIsError = true
            feedback = "Leave a joined room before hosting another."
            return
        }
        if (!appWindow.canNavigateCall()) return
        if (!host.start(name, selectedAddress)) {
            feedbackIsError = true
            feedback = host.error || "Nearline couldn’t start a server on this device."
        } else {
            feedbackIsError = false
            feedback = ""
            hostRoom.clear()
            attempted = false
            appWindow.chooseNetwork(true)
            Qt.inputMethod.hide()
        }
    }
    function navigateBack() {
        if (category === 1 && connectionPage !== "main") openConnectionPage("main")
        else if (roomEntry) close()
        else { category = -1; clearValidation(); resetScroll() }
    }

    component CopyText: Label {
        color: sheet.titleInk
        font.family: sheet.appWindow.font.family
        textFormat: Text.PlainText
        font.pixelSize: 14
        wrapMode: Text.Wrap
        Layout.fillWidth: true
    }
    component Helper: CopyText {
        color: sheet.quietInk
        font.pixelSize: 13
    }
    component Eyebrow: Helper {
        color: sheet.highlight
        font.pixelSize: 10
        font.weight: Font.DemiBold
        font.letterSpacing: 1.4
    }
    component Title: CopyText { font.pixelSize: 23; font.weight: Font.DemiBold }
    component ErrorLine: CopyText {
        visible: text.length > 0
        color: sheet.red
        font.pixelSize: 12
        Accessible.role: Accessible.StaticText
    }
    component Rule: Rectangle {
        Layout.fillWidth: true
        Layout.preferredHeight: 1
        Layout.topMargin: 5
        Layout.bottomMargin: 5
        color: sheet.line
    }
    component Action: NLButton {
        base: sheet.panel
        ink: sheet.titleInk
        stroke: sheet.line
        focusColor: sheet.highlight
    }
    component EmAction: Action {
        base: sheet.highlight
        ink: sheet.highlightInk
        filled: true
    }
    component Input: TextField {
        id: field
        property bool invalid: false
        Layout.fillWidth: true
        implicitHeight: 45
        leftPadding: 11
        rightPadding: 11
        color: sheet.titleInk
        placeholderTextColor: sheet.quietInk
        selectionColor: sheet.highlight
        selectedTextColor: sheet.highlightInk
        onActiveFocusChanged: if (activeFocus) sheet.ensureFieldVisible()
        background: Rectangle {
            radius: 10
            color: sheet.panel
            border.color: field.invalid ? sheet.red : field.activeFocus ? sheet.highlight : sheet.line
            border.width: field.activeFocus ? 2 : 1
        }
    }
    component ToggleRow: RowLayout {
        id: toggleRow
        property alias text: caption.text
        property alias checked: toggle.checked
        property alias testName: toggle.objectName
        signal toggled(bool value)
        Layout.fillWidth: true
        CopyText { id: caption }
        Switch {
            id: toggle
            Accessible.name: toggleRow.text
            indicator: Rectangle {
                implicitWidth: 48
                implicitHeight: 26
                x: toggle.leftPadding
                y: (toggle.height - height) / 2
                radius: 13
                color: toggle.checked ? sheet.highlight : sheet.panel
                border.color: toggle.visualFocus ? sheet.highlight : sheet.line
                border.width: toggle.visualFocus ? 2 : 1
                Rectangle {
                    width: 18
                    height: width
                    radius: width / 2
                    x: toggle.checked ? parent.width - width - 4 : 4
                    anchors.verticalCenter: parent.verticalCenter
                    color: toggle.checked ? sheet.highlightInk : sheet.quietInk
                }
            }
            onToggled: toggleRow.toggled(checked)
        }
    }
    component Destination: Button {
        id: destination
        required property string detail
        property bool current: false
        Layout.fillWidth: true
        implicitHeight: 58
        topPadding: 8
        bottomPadding: 8
        leftPadding: 12
        rightPadding: 12
        hoverEnabled: true
        Accessible.description: detail
        contentItem: RowLayout {
            spacing: 8
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 3
                CopyText { text: destination.text; font.weight: Font.DemiBold; font.pixelSize: 14 }
                Helper { text: destination.detail; font.pixelSize: 11 }
            }
            Label { text: "›"; color: sheet.highlight; font.pixelSize: 21 }
        }
        background: Rectangle {
            radius: 11
            color: destination.current ? sheet.selectedPanel :
                   destination.hovered ? Qt.lighter(sheet.panel, 1.12) : sheet.panel
            border.color: destination.current || destination.visualFocus ? sheet.highlight : sheet.line
        }
    }
    component Metric: Rectangle {
        id: metric
        required property string caption
        required property string value
        Layout.fillWidth: true
        Layout.preferredHeight: 55
        radius: 11
        color: sheet.panel
        border.color: sheet.line
        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 7
            spacing: 1
            Label { text: metric.value; color: sheet.highlight; font.pixelSize: 15; font.weight: Font.DemiBold; Layout.fillWidth: true }
            Label { text: metric.caption; color: sheet.quietInk; font.pixelSize: 10; elide: Text.ElideRight; Layout.fillWidth: true }
        }
    }
    component ThemeChoice: Action {
        id: item
        required property string mode
        checked: sheet.prefs.themeMode === mode
        base: checked ? sheet.selectedPanel : sheet.panel
        stroke: checked ? sheet.highlight : sheet.line
        Layout.fillWidth: true
        onClicked: sheet.prefs.themeMode = mode
    }
    component PaletteChoice: Action {
        id: item
        required property string key
        required property color swatch
        objectName: "palette_" + key
        checked: sheet.prefs.paletteName === key
        base: checked ? sheet.selectedPanel : sheet.panel
        stroke: checked ? sheet.highlight : sheet.line
        Layout.fillWidth: true
        Accessible.name: text + " palette"
        onClicked: sheet.prefs.paletteName = key
        contentItem: RowLayout {
            spacing: 5
            Rectangle { Layout.preferredWidth: 9; Layout.preferredHeight: 9; radius: 5; color: item.swatch }
            Label { Layout.fillWidth: true; text: item.text; color: sheet.titleInk; font.pixelSize: 12; elide: Text.ElideRight }
        }
    }
    component CategoryList: ColumnLayout {
        spacing: 7
        Eyebrow { text: "YOUR PREFERENCES" }
        Repeater {
            model: sheet.categories
            delegate: Destination {
                required property int index
                required property var modelData
                text: modelData.title
                detail: modelData.detail
                current: index === sheet.category
                objectName: modelData.test
                onClicked: {
                    sheet.category = index
                    sheet.openConnectionPage("main")
                }
            }
        }
    }

    Popup {
        id: quitPrompt
        objectName: "quitNearlineConfirm"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        width: Math.min(sheet.width - 18, 390)
        padding: 18
        background: Rectangle { radius: 15; color: sheet.surface; border.color: sheet.line }
        contentItem: ColumnLayout {
            spacing: 10
            Title { text: "Quit Nearline?" }
            Helper { text: "This closes Nearline and stops background delivery and any rooms you’re hosting." }
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                Action { text: "Cancel"; onClicked: quitPrompt.close() }
                EmAction {
                    objectName: "confirmQuitNearline"
                    text: "Quit"
                    onClicked: quitNearlineAction.trigger()
                }
            }
        }
    }

    contentItem: ColumnLayout {
        spacing: 12
        RowLayout {
            Layout.fillWidth: true
            spacing: 9
            Action {
                text: sheet.category === 1 && sheet.connectionPage !== "main" && sheet.wide ? "Back" : "‹"
                objectName: "settingsBackButton"
                Accessible.name: "Back"
                visible: sheet.category >= 0 && (!sheet.wide || (sheet.category === 1 && sheet.connectionPage !== "main"))
                onClicked: sheet.navigateBack()
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2
                Eyebrow { text: sheet.roomEntry ? "NEARLINE ROOMS" : "MAKE NEARLINE YOURS" }
                Title { text: sheet.roomEntry ? "Room setup" : !sheet.wide && sheet.category >= 0 ? sheet.categories[sheet.category].title : "Settings" }
            }
            Action {
                visible: !sheet.roomEntry
                text: "Quit"
                objectName: "quitNearlineSettings"
                Accessible.name: "Quit Nearline and stop background activity"
                onClicked: quitPrompt.open()
            }
            Action { text: "Done"; objectName: "closeSettings"; onClicked: sheet.close() }
        }
        RowLayout {
            spacing: 13
            Layout.fillWidth: true
            Layout.fillHeight: true
            CategoryList {
                visible: sheet.wide
                Layout.preferredWidth: 204
                Layout.alignment: Qt.AlignTop
            }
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
                    width: Math.max(1, settingsScroll.availableWidth - 7)
                    spacing: 10

                    CategoryList { Layout.fillWidth: true; visible: !sheet.wide && sheet.category < 0 }
                    ColumnLayout {
                        Layout.fillWidth: true
                        visible: sheet.wide && sheet.category < 0
                        Eyebrow { text: "SETTINGS" }
                        Title { text: "Make it yours" }
                        Helper { text: "Choose a category to manage Nearline’s look, network, chat and alerts." }
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        visible: sheet.category === 0
                        spacing: 10
                        Eyebrow { text: "APPEARANCE" }
                        Helper { text: "Choose a theme and palette. Hacker Dark uses a black background and terminal-style text. Aurora gives it electric-green highlights." }
                        CopyText { text: "Theme"; font.weight: Font.DemiBold }
                        RowLayout {
                            Layout.fillWidth: true
                            ThemeChoice { objectName: "darkThemeButton"; text: "Dark"; mode: "dark" }
                            ThemeChoice { objectName: "lightThemeButton"; text: "Light"; mode: "light" }
                            ThemeChoice { objectName: "hackerThemeButton"; text: "Hacker"; mode: "hacker" }
                        }
                        CopyText { text: "Palette"; font.weight: Font.DemiBold }
                        RowLayout {
                            Layout.fillWidth: true
                            PaletteChoice { key: "aurora"; text: "Aurora"; swatch: sheet.hacker ? "#00ff00" : "#72b88d" }
                            PaletteChoice { key: "ember"; text: "Ember"; swatch: "#df9a72" }
                            PaletteChoice { key: "iris"; text: "Iris"; swatch: "#ae91dd" }
                        }

                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        visible: sheet.category === 1 && sheet.connectionPage === "main"
                        spacing: 10
                        Eyebrow { text: "CONNECTION" }
                        Helper { text: "Join someone else’s room, host on your own device, or create a room on an existing relay." }
                        Eyebrow { text: "LOCAL ROOMS" }
                        Destination {
                            objectName: "settingsJoinLocalRoom"
                            text: "Join local room"
                            detail: "Use an invite from someone on the same trusted network."
                            onClicked: { sheet.joinNetwork = "local"; sheet.openConnectionPage("join") }
                        }
                        Destination {
                            objectName: "settingsHostLocalRoom"
                            text: "Host local room"
                            detail: "Host a private room on this phone or computer."
                            onClicked: sheet.openConnectionPage("host")
                        }
                        Rule {}
                        Eyebrow { text: "INTERNET ROOMS" }
                        Destination {
                            objectName: "settingsJoinInternetRoom"
                            text: "Join Internet room"
                            detail: "Connect with a private invite on a compatible HTTPS relay."
                            onClicked: { sheet.joinNetwork = "internet"; sheet.openConnectionPage("join") }
                        }
                        Destination {
                            objectName: "settingsCreateInternetRoom"
                            text: "Create Internet room"
                            detail: "Use an existing HTTPS relay that allows room creation."
                            onClicked: sheet.openConnectionPage("relay")
                        }
                        Rule { visible: sheet.roomHub.roomList.length > 0 }
                        Eyebrow { text: "JOINED ROOMS"; visible: sheet.roomHub.roomList.length > 0 }
                        Repeater {
                            model: sheet.roomHub.roomList
                            delegate: Rectangle {
                                id: roomRow
                                required property var modelData
                                Layout.fillWidth: true
                                implicitHeight: roomActions.implicitHeight + 14
                                color: sheet.panel
                                border.color: modelData.active ? sheet.highlight : sheet.line
                                radius: 11
                                ColumnLayout {
                                    id: roomActions
                                    anchors.fill: parent
                                    anchors.margins: 7
                                    spacing: 5
                                    CopyText { text: roomRow.modelData.room; font.weight: Font.DemiBold }
                                    Helper {
                                        text: (roomRow.modelData.active ? "Selected · " : "") +
                                              sheet.roomStatus(roomRow.modelData.state, roomRow.modelData.deviceHosted) +
                                              (roomRow.modelData.unread > 0 ? " · " + roomRow.modelData.unread + " unread" : "")
                                    }
                                    RowLayout {
                                        Layout.fillWidth: true
                                        Action {
                                            text: "Open"
                                            objectName: "openRoom_" + roomRow.modelData.room
                                            Accessible.name: "Open room " + roomRow.modelData.room
                                            onClicked: if (sheet.appWindow.switchRoom(roomRow.modelData.id)) sheet.close()
                                        }
                                        Action {
                                            text: "Invite"
                                            Accessible.name: "Show private invite for " + roomRow.modelData.room
                                            onClicked: sheet.roomHub.showInvite(roomRow.modelData.id)
                                        }
                                        Action {
                                            text: "Leave"
                                            Accessible.name: "Leave room " + roomRow.modelData.room
                                            onClicked: sheet.appWindow.requestLeave(roomRow.modelData.id, roomRow.modelData.room)
                                        }
                                    }
                                }
                            }
                        }
                        Rule {}
                        ToggleRow {
                            text: "Pause local discovery"
                            testName: "pauseLocalDiscoveryToggle"
                            checked: sheet.appWindow.lanPaused
                            onToggled: value => {
                                sheet.appWindow.lanPaused = value
                                if (value && !sheet.appWindow.internetMode) sheet.appWindow.leaveConversation()
                            }
                        }
                        Helper { text: "Nearby stays available while you use Internet rooms. Pause it here to hide this device and stop listening for nearby chats for this session." }
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        visible: sheet.category === 1 && sheet.connectionPage === "join"
                        spacing: 8
                        Eyebrow { text: "JOIN AN EXISTING ROOM" }
                        Title { text: sheet.joinNetwork === "local" ? "Join local room" : sheet.joinNetwork === "internet" ? "Join Internet room" : "Join room" }
                        Helper {
                            text: sheet.joinNetwork === "local" ? "Connect to the host’s trusted Wi-Fi first, then open their private invite."
                                  : sheet.joinNetwork === "internet" ? "Use a private invite for a compatible HTTPS relay."
                                  : "Use a private invite or enter the server address, room ID and key."
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            Input {
                                id: pastedInvite
                                objectName: "pasteRoomInvite"
                                Accessible.name: "Private invite link"
                                placeholderText: "Paste private invite link"
                                echoMode: TextInput.Password
                                inputMethodHints: Qt.ImhHiddenText | Qt.ImhSensitiveData | Qt.ImhNoPredictiveText
                                maximumLength: 900
                                onAccepted: sheet.fillInvite(text.trim())
                            }
                            Action {
                                text: "Load"
                                Accessible.name: "Load private invite"
                                onClicked: sheet.fillInvite(pastedInvite.text.trim())
                            }
                        }
                        Action {
                            text: "Paste invite"
                            objectName: "pasteClipboardInviteButton"
                            Layout.fillWidth: true
                            onClicked: {
                                const value = sheet.inviteTools.clipboardInvite()
                                if (value) sheet.fillInvite(value)
                                else {
                                    sheet.feedbackIsError = true
                                    sheet.feedback = "No valid Nearline invite was found on the clipboard."
                                }
                            }
                        }
                        Action {
                            text: "Scan QR"
                            objectName: "scanRoomInviteButton"
                            Layout.fillWidth: true
                            onClicked: sheet.appWindow.openInviteScanner()
                        }
                        CopyText { text: "Server address" }
                        Input {
                            id: relayUrl
                            objectName: "relayServerInput"
                            Accessible.name: "Server address"
                            placeholderText: "https://chat.example.com"
                            inputMethodHints: Qt.ImhUrlCharactersOnly | Qt.ImhNoPredictiveText
                            maximumLength: 255
                            invalid: sheet.connectionPage === "join" && sheet.attempted && !sheet.validAddressForJoin(text.trim())
                        }
                        ErrorLine {
                            text: !relayUrl.invalid ? "" : sheet.joinNetwork === "local" ? "Enter the private local address from this room’s invite."
                                  : sheet.joinNetwork === "internet" ? "Enter the HTTPS relay address from this room’s invite."
                                  : "Enter the server address from your invite."
                        }
                        CopyText { text: "Room ID" }
                        Input {
                            id: relayRoom
                            objectName: "relayRoomInput"
                            Accessible.name: "Room ID"
                            placeholderText: "e.g. weekend"
                            inputMethodHints: Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText
                            maximumLength: 64
                            invalid: sheet.connectionPage === "join" && sheet.attempted && !/^[A-Za-z0-9_-]{1,64}$/.test(text.trim())
                        }
                        ErrorLine { text: relayRoom.invalid ? "Enter the room ID from your invite." : "" }
                        CopyText { text: "Invite key" }
                        Input {
                            id: relayKey
                            objectName: "relayKeyInput"
                            Accessible.name: "Invite key"
                            echoMode: TextInput.Password
                            inputMethodHints: Qt.ImhHiddenText | Qt.ImhSensitiveData | Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
                            maximumLength: 128
                            invalid: sheet.connectionPage === "join" && sheet.attempted && !/^[A-Za-z0-9_-]{32,128}$/.test(text.trim())
                            onAccepted: sheet.joinRoom()
                        }
                        ErrorLine { text: relayKey.invalid ? "Enter the invite key from the room host." : "" }
                        CopyText {
                            visible: text.length > 0
                            text: sheet.connectionPage === "join" ? sheet.feedback : ""
                            color: sheet.feedbackIsError ? sheet.red : sheet.titleInk
                        }
                        EmAction {
                            text: sheet.roomHub.joining ? "Checking invite…" : "Join room"
                            enabled: !sheet.roomHub.joining
                            objectName: "joinRelayButton"
                            Layout.fillWidth: true
                            onClicked: sheet.joinRoom()
                        }
                        Helper { text: "Share private invites only with people you trust. Room traffic is not end-to-end encrypted." }
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        visible: sheet.category === 1 && sheet.connectionPage === "host"
                        spacing: 8
                        Eyebrow { text: "HOST A PRIVATE ROOM" }
                        Title { text: "Host local room" }
                        Helper { text: "Host on this device for people on the same trusted Wi‑Fi or private network. The room goes offline when the host device is unreachable." }
                        ColumnLayout {
                            Layout.fillWidth: true
                            CopyText { text: "Room name" }
                            Input {
                                id: hostRoom
                                objectName: "hostRoomNameInput"
                                Accessible.name: "Room name"
                                placeholderText: "e.g. weekend"
                                maximumLength: 64
                                inputMethodHints: Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText
                                invalid: sheet.connectionPage === "host" && sheet.attempted && !/^[A-Za-z0-9_-]{1,64}$/.test(text.trim())
                                onAccepted: sheet.startHosting()
                            }
                            ErrorLine {
                                objectName: "hostRoomNameError"
                                text: hostRoom.invalid ? (hostRoom.text.trim().length ? "Use only letters, numbers, hyphens or underscores." : "Enter a room name to create your server.") : ""
                            }
                            CopyText { text: "Private network address" }
                            RowLayout {
                                Layout.fillWidth: true
                                ComboBox {
                                    id: hostAddress
                                    objectName: "hostNetworkInput"
                                    Accessible.name: "Private network address"
                                    Layout.fillWidth: true
                                    model: sheet.host ? sheet.host.networks : []
                                    palette.base: sheet.panel
                                    palette.text: sheet.titleInk
                                    palette.highlight: sheet.highlight
                                    palette.highlightedText: sheet.highlightInk
                                    implicitHeight: 44
                                    enabled: !sheet.host || !sheet.host.active
                                    displayText: sheet.host && sheet.host.active ? sheet.activeHostIp() : (count ? currentText : "No private network found")
                                    indicator: Item {
                                        objectName: "privateNetworkChevron"
                                        width: 15
                                        height: 12
                                        x: hostAddress.width - width - 12
                                        anchors.verticalCenter: parent.verticalCenter
                                        Accessible.ignored: true
                                        Rectangle { width: 9; height: 2; radius: 1; x: 0; y: 5; rotation: 40; color: sheet.quietInk }
                                        Rectangle { width: 9; height: 2; radius: 1; x: 6; y: 5; rotation: -40; color: sheet.quietInk }
                                    }
                                    contentItem: Text {
                                        text: hostAddress.displayText
                                        color: hostAddress.count ? sheet.titleInk : sheet.quietInk
                                        leftPadding: 11
                                        rightPadding: 27
                                        font.pixelSize: 13
                                        verticalAlignment: Text.AlignVCenter
                                        elide: Text.ElideRight
                                    }
                                    background: Rectangle {
                                        radius: 10
                                        color: sheet.panel
                                        border.color: hostAddress.activeFocus ? sheet.highlight : sheet.line
                                    }
                                }
                                Action {
                                    text: "Refresh"
                                    visible: !sheet.phone
                                    onClicked: if (sheet.host) sheet.host.refreshNetworks()
                                }
                            }
                            ErrorLine {
                                text: sheet.connectionPage === "host" && sheet.feedbackIsError ? sheet.feedback : ""
                            }
                            EmAction {
                                text: "Create room"
                                objectName: "createHostedRoomButton"
                                Layout.fillWidth: true
                                onClicked: sheet.startHosting()
                            }
                        }
                        ColumnLayout {
                            visible: !!sheet.host && sheet.host.active
                            Layout.fillWidth: true
                            CopyText {
                                text: sheet.host && !sheet.host.online ? "Host offline" : "Server online"
                                color: sheet.host && !sheet.host.online ? sheet.red : sheet.titleInk
                                font.weight: Font.DemiBold
                            }
                            ErrorLine { text: sheet.host && sheet.host.active && !sheet.host.online ? sheet.host.error : "" }
                            Helper { text: sheet.host && sheet.host.active ? sheet.host.address.toString() : "" }
                            Helper {
                                visible: !!sheet.host && sheet.host.active
                                         && (sheet.host.usingAlternatePort || sheet.host.inviteEndpointChanged)
                                text: sheet.host && sheet.host.inviteEndpointChanged
                                      ? "This room’s network address or port changed. Share a fresh invite."
                                      : "Using a backup room port. Share a fresh private invite; guests on an older app may need to update."
                            }
                            Helper {
                                text: Qt.platform.os === "android"
                                      ? "Keep this phone on and connected. Use Home to leave Nearline running with its hosting notification. Force-stopping the app takes the room offline."
                                      : Qt.platform.os === "ios" ? "Keep Nearline open and connected. Hosting pauses when this app goes to the background."
                                      : "Keep this computer on and connected. Minimize Nearline to leave it running. Quitting takes the room offline."
                            }
                            Repeater {
                                model: sheet.host ? sheet.host.roomNames : []
                                delegate: ColumnLayout {
                                    id: hostedRow
                                    required property string modelData
                                    readonly property var membership: sheet.hostedMembership(modelData)
                                    Layout.fillWidth: true
                                    CopyText { text: hostedRow.modelData; font.weight: Font.DemiBold }
                                    RowLayout {
                                        Layout.fillWidth: true
                                        Action {
                                            text: "Private invite"
                                            Accessible.name: "Show invite for " + hostedRow.modelData
                                            enabled: !!hostedRow.membership
                                            onClicked: if (sheet.roomHub.showInvite(hostedRow.membership.id)) sheet.close()
                                        }
                                        Action {
                                            text: "Stop room"
                                            Accessible.name: "Stop hosting " + hostedRow.modelData
                                            onClicked: {
                                                sheet.host.stopRoom(hostedRow.modelData)
                                                sheet.clearValidation()
                                            }
                                        }
                                    }
                                }
                            }
                        }
                        Helper { text: "For friends outside your private network, use an HTTPS relay. Do not expose a device-hosted server directly to the internet." }
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        visible: sheet.category === 1 && sheet.connectionPage === "relay"
                        spacing: 8
                        Eyebrow { text: "HOSTED HTTPS RELAY" }
                        Title { text: "Create Internet room" }
                        Helper { text: "Enter the address of a compatible HTTPS relay that allows room creation. Nearline does not include a public relay." }
                        CopyText { text: "Server HTTPS address" }
                        Input {
                            id: createRelayUrl
                            objectName: "createRelayServerInput"
                            Accessible.name: "Server HTTPS address"
                            placeholderText: "https://chat.example.com"
                            inputMethodHints: Qt.ImhUrlCharactersOnly | Qt.ImhNoPredictiveText
                            maximumLength: 255
                            invalid: sheet.connectionPage === "relay" && sheet.attempted && !sheet.validRelayUrl(text.trim())
                            onAccepted: sheet.createOnRelay()
                        }
                        ErrorLine {
                            objectName: "createRelayAddressError"
                            text: createRelayUrl.invalid ? "Enter the HTTPS address of a Nearline relay." : ""
                        }
                        EmAction {
                            text: sheet.roomHub.creating ? "Creating…" : "Create room"
                            objectName: "createRoomButton"
                            Layout.fillWidth: true
                            onClicked: sheet.createOnRelay()
                        }
                        Helper { text: sheet.attempted && !createRelayUrl.invalid ? sheet.roomHub.statusText : "" ; visible: text.length > 0 }
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        visible: sheet.category === 2
                        spacing: 8
                        Eyebrow { text: "COMPOSER" }
                        ToggleRow {
                            text: "Enter sends a message"
                            testName: "sendOnEnterToggle"
                            checked: sheet.prefs.sendOnEnter
                            onToggled: value => sheet.prefs.sendOnEnter = value
                        }
                        Helper { text: "Turn this off to send only with the Send button." }
                        Rule {}
                        Eyebrow { text: "READING" }
                        ToggleRow {
                            text: "Show timestamps"
                            testName: "showMessageTimeToggle"
                            checked: sheet.prefs.showMessageTime
                            onToggled: value => sheet.prefs.showMessageTime = value
                        }
                        ToggleRow {
                            text: "Compact message spacing"
                            testName: "compactMessagesToggle"
                            checked: sheet.prefs.compactMessages
                            onToggled: value => sheet.prefs.compactMessages = value
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            CopyText { text: "Chat font size · " + sheet.prefs.chatFontSize; font.weight: Font.DemiBold }
                            Action { text: "Reset"; objectName: "resetChatFontSize"; onClicked: sheet.prefs.chatFontSize = 15 }
                        }
                        Slider {
                            objectName: "chatFontSizeSlider"
                            Layout.fillWidth: true
                            from: 12
                            to: 24
                            stepSize: 1
                            snapMode: Slider.SnapAlways
                            value: sheet.prefs.chatFontSize
                            Accessible.name: "Chat font size"
                            palette.highlight: sheet.highlight
                            onMoved: sheet.prefs.chatFontSize = Math.round(value)
                            Keys.onLeftPressed: event => { sheet.prefs.chatFontSize -= 1; event.accepted = true }
                            Keys.onRightPressed: event => { sheet.prefs.chatFontSize += 1; event.accepted = true }
                        }
                        CopyText {
                            objectName: "chatFontPreview"
                            text: "Your messages will look like this."
                            font.pixelSize: sheet.prefs.chatFontSize
                        }
                        Rule {}
                        Eyebrow { text: "FILES, VOICE & PRIVACY" }
                        Helper { text: "Voice notes never send until you tap Send. File limits depend on the connection type." }
                        ToggleRow {
                            text: "Automatically approve Internet Shared Files requests"
                            testName: "autoApproveExternalShare"
                            checked: !!sheet.roomHub.active && sheet.roomHub.active.externalShareAutoApprove
                            onToggled: value => {
                                if (sheet.roomHub.active) sheet.roomHub.active.setExternalShareAutoApprove(value)
                            }
                        }
                        Helper { text: "Off by default. When on, people can download files you explicitly offer them in an Internet room without asking again. It does not publish your Nearby list." }
                        Helper { text: "Do not open unfamiliar files. Nearby chat is not encrypted. A room server can read room traffic." }
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        visible: sheet.category === 3
                        spacing: 8
                        Eyebrow { text: "ALERTS" }
                        ToggleRow {
                            text: "In-app alerts"
                            checked: sheet.alertCenter.enabled
                            onToggled: value => sheet.alertCenter.enabled = value
                        }
                        ToggleRow {
                            visible: Qt.platform.os === "android"
                            text: "Android system alerts"
                            checked: sheet.alertCenter.systemAlerts
                            onToggled: value => sheet.alertCenter.systemAlerts = value
                        }
                        ToggleRow {
                            visible: Qt.platform.os === "android"
                            text: "Keep receiving in the background"
                            testName: "androidBackgroundDelivery"
                            checked: sheet.alertCenter.backgroundDelivery
                            onToggled: value => sheet.alertCenter.backgroundDelivery = value
                        }
                        Helper {
                            visible: Qt.platform.os === "android"
                            text: sheet.alertCenter.androidDeliveryStatus.length > 0
                                ? sheet.alertCenter.androidDeliveryStatus
                                : "On by default. Android notification permission is required for the persistent stop control. This won’t work after force-stop or restart until you reopen Nearline."
                        }
                        Action {
                            visible: Qt.platform.os === "android" && sheet.alertCenter.backgroundDelivery
                                && !sheet.alertCenter.deliveryNotificationsAllowed
                            text: "Allow Android notifications"
                            onClicked: sheet.alertCenter.requestDeliveryNotifications()
                        }
                        Action {
                            visible: Qt.platform.os === "android" && sheet.alertCenter.systemAlerts
                                && !sheet.alertCenter.fullScreenCallsAllowed
                            text: "Manage full-screen call alerts"
                            onClicked: sheet.alertCenter.openFullScreenCallSettings()
                        }
                        Helper {
                            visible: Qt.platform.os === "android" && sheet.alertCenter.systemAlerts
                            text: "Incoming room calls can ring through Android. If Android does not allow full-screen alerts, use the normal notification."
                        }
                        Rule {}
                        ToggleRow {
                            text: "Notify me when a room host returns"
                            testName: "notifyHostOnlineToggle"
                            checked: !!sheet.prefs.notifyHostOnline
                            onToggled: value => sheet.prefs.notifyHostOnline = value
                        }
                        Helper { text: "Get an alert when Nearline reconnects to a room that went offline. Nearline needs to be running; these aren’t push alerts." }
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        visible: sheet.category === 4
                        spacing: 8
                        Eyebrow { text: "YOUR PROFILE" }
                        Title { text: "Your name and photo" }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 10
                            Rectangle {
                                Layout.preferredWidth: 62
                                Layout.preferredHeight: 62
                                radius: 12
                                color: sheet.selectedPanel
                                border.color: sheet.line
                                Label {
                                    anchors.centerIn: parent
                                    visible: settingsAvatarImage.status !== Image.Ready
                                    text: sheet.appWindow.initials(settingsProfileName.text)
                                    color: sheet.highlight
                                    font.pixelSize: 21
                                    font.weight: Font.DemiBold
                                }
                                Image {
                                    id: settingsAvatarImage
                                    anchors.fill: parent
                                    source: sheet.prefs.draftProfilePhoto
                                    fillMode: Image.PreserveAspectFit
                                    cache: false
                                }
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 4
                                Action { text: "Choose photo"; objectName: "settingsChoosePhoto"; Layout.fillWidth: true; onClicked: settingsPhotoPicker.open() }
                                Action {
                                    text: "Remove photo"
                                    visible: sheet.prefs.draftProfilePhoto.toString().length > 0
                                    Layout.fillWidth: true
                                    onClicked: {
                                        sheet.prefs.removeProfilePhoto()
                                        sheet.profilePhotoError = ""
                                        sheet.profileFeedback = ""
                                    }
                                }
                            }
                        }
                        ErrorLine { text: sheet.profilePhotoError }
                        Helper {
                            text: "A photo is optional. When you save a photo, nearby peers and people in your joined rooms can see it. Remove the photo and save if you don't want it shown."
                        }
                        CopyText { text: "Display name"; font.weight: Font.DemiBold }
                        Input {
                            id: settingsProfileName
                            objectName: "settingsDisplayName"
                            Accessible.name: "Display name"
                            placeholderText: "Your display name"
                            maximumLength: 80
                            invalid: sheet.profileNameError.length > 0
                            onTextEdited: { sheet.profileNameError = ""; sheet.profileFeedback = "" }
                            onAccepted: sheet.saveProfile()
                        }
                        ErrorLine { text: sheet.profileNameError }
                        EmAction {
                            text: "Save profile"
                            objectName: "saveSettingsProfile"
                            Layout.fillWidth: true
                            onClicked: sheet.saveProfile()
                        }
                        Helper { visible: text.length > 0; text: sheet.profileFeedback }
                        Rule {}
                        Eyebrow { text: "AT A GLANCE" }
                        RowLayout {
                            Layout.fillWidth: true
                            Metric { caption: "Relay rooms"; value: String(sheet.relayCount) }
                            Metric { caption: "Device rooms"; value: String(sheet.hostedCount) }
                            Metric { caption: "Rooms online"; value: String(sheet.onlineRoomCount) }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            Metric { caption: "Nearby online"; value: String(sheet.nearbyOnline) }
                            Metric { caption: "Room peers"; value: String(sheet.appWindow.relay.peers.filter(peer => peer.online).length) }
                            Metric { caption: "Room unread"; value: String(sheet.appWindow.roomUnread) }
                        }
                        Helper {
                            text: "Connection: " + (sheet.appWindow.internetMode ? sheet.appWindow.relayLabel
                                : sheet.appWindow.lanPaused ? "Nearby discovery paused" : "Nearby discovery active")
                                + (sheet.host && sheet.host.active ? (sheet.host.error ? " · Host offline" : " · Hosting a room") : "")
                        }
                        Action {
                            id: profileSharedFilesButton
                            visible: typeof sheet.appWindow.openMySharedFiles === "function"
                            text: "Manage shared files"
                            objectName: "profileSharedFilesButton"
                            Layout.fillWidth: true
                            contentItem: SharedAreaLabel {
                                text: profileSharedFilesButton.text
                                font: profileSharedFilesButton.font
                                ink: sheet.titleInk
                                accent: sheet.highlight
                            }
                            onClicked: { sheet.close(); sheet.appWindow.openMySharedFiles() }
                        }
                    }
                }
            }
        }
    }

    function roomStatus(state, deviceHosted) {
        if (state === "offline" || (state === "retrying" && deviceHosted)) return "Offline · reconnecting"
        if (state === "retrying") return "Reconnecting…"
        if (state === "online") return "Connected"
        if (state === "rejected") return "Connection declined"
        if (state === "connecting") return "Connecting…"
        return "Not connected"
    }
}
