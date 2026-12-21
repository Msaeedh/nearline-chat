pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "ThemePresets.js" as Themes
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
    property bool deviceToolsAvailable: false
    signal deviceToolsRequested()
    signal deviceSettingsRequested()
    signal pairingTemplateRequested()

    property int category: -1
    property string connectionPage: "main"
    property string joinNetwork: ""
    property bool roomEntry: false
    property bool attempted: false
    property string feedback: ""
    property bool feedbackIsError: false
    readonly property bool wide: width >= 610
    readonly property bool phone: Qt.platform.os === "android" || Qt.platform.os === "ios"
    readonly property bool light: Themes.isLight(prefs.themeMode)
    readonly property bool hacker: prefs.themeMode === "hacker"
    readonly property var preset: appWindow.themePreset || null
    readonly property color surface: preset ? preset.settings : hacker ? appWindow.sidebar : light ? "#f5f4ed" : "#101814"
    readonly property color panel: preset ? preset.raised : hacker ? appWindow.raised : light ? "#ffffff" : "#18241f"
    readonly property color line: preset ? preset.divider : hacker ? appWindow.divider : light ? "#cbd3c8" : "#34473e"
    readonly property color titleInk: preset ? preset.ink : hacker ? appWindow.ink : light ? "#1d2b24" : "#f0f7f1"
    readonly property color quietInk: preset ? preset.hint : hacker ? appWindow.hint : light ? "#4c5f54" : "#bacbc1"
    readonly property color red: light ? "#a62827" : "#ff9f9e"
    readonly property color highlight: appWindow.accent
    readonly property color highlightInk: appWindow.accentInk
    readonly property color selectedPanel: appWindow.tone
    readonly property int nearbyOnline: localMesh.peers.filter(peer => peer.online).length
    readonly property int hostedCount: roomHub.roomList.filter(room => room.deviceHosted).length
    readonly property int relayCount: roomHub.roomList.length - hostedCount
    readonly property int onlineRoomCount: roomHub.roomList.filter(room => room.state === "online").length
    property string wallpaperError: ""
    property string profileNameError: ""
    property string profilePhotoError: ""
    property string profileFeedback: ""
    function hostedMembership(name) {
        return host && host.active ? roomHub.roomList.find(function(room) {
            return room.address === sheet.host.address && room.room === name
        }) || null : null
    }
    readonly property var categories: [
        {title: qsTr("Appearance"), detail: qsTr("Theme and palette"), test: "appearanceSettingsTab"},
        {title: qsTr("Connection"), detail: qsTr("Join or host a room"), test: "connectionSettingsTab"},
        {title: qsTr("Chat"), detail: qsTr("Composer and attachments"), test: "chatSettingsTab"},
        {title: qsTr("Alerts"), detail: qsTr("Messages and room activity"), test: "alertsSettingsTab"},
        {title: qsTr("Profile"), detail: qsTr("Name and profile picture"), test: "profileSettingsTab"}
    ]

    objectName: "settingsSheet"
    width: Math.min(780, appWindow.width - 22)
    height: Math.max(168, Math.min(category === 1 ? 655 : category === 4 ? 630 : 510,
                                   appWindow.height - appWindow.keyboardLift - 24))
    padding: wide ? 17 : 12
    x: Math.round((appWindow.width - width) / 2)
    y: Math.max(8, Math.round((appWindow.height - appWindow.keyboardLift - height) / 2))
    modal: true
    focus: true
    closePolicy: Popup.CloseOnPressOutside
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
    onCategoryChanged: {
        if (category === 4) beginProfile()
        wallpaperError = ""
    }
    Timer {
        interval: 10000
        repeat: true
        running: sheet.opened && sheet.connectionPage === "host" && !!sheet.host
                 && Qt.application.state === Qt.ApplicationActive
        onTriggered: if (!hostAddress.popup.visible) sheet.host.refreshNetworks()
    }

    function beginProfile() {
        settingsProfileName.text = localMesh.savedDisplayName
        prefs.beginProfileEdit()
        profileNameError = ""
        profilePhotoError = ""
        profileFeedback = ""
    }
    function saveProfile() {
        const name = localMesh.normalizedDisplayName(settingsProfileName.text)
        profileFeedback = ""
        if (!name.length) {
            profileNameError = qsTr("Enter a display name.")
            settingsProfileName.forceActiveFocus()
            return
        }
        if (!prefs.saveProfilePhoto()) {
            profilePhotoError = qsTr("Could not save your photo on this device.")
            return
        }
        localMesh.displayName = name
        settingsProfileName.text = name
        profileNameError = ""
        profilePhotoError = ""
        profileFeedback = qsTr("Profile saved.")
        Qt.inputMethod.hide()
    }
    FileDialog {
        id: settingsPhotoPicker
        objectName: "settingsProfilePhotoPicker"
        title: qsTr("Choose a profile photo")
        fileMode: FileDialog.OpenFile
        nameFilters: [qsTr("Images (*.jpg *.jpeg *.png)")]
        onAccepted: {
            if (sheet.opened && sheet.category === 4) {
                sheet.profileFeedback = ""
                sheet.profilePhotoError = sheet.prefs.chooseProfilePhoto(selectedFile) ? ""
                    : qsTr("Choose a readable JPEG or PNG image up to 12 MiB.")
            }
        }
    }

    FileDialog {
        id: chatWallpaperPicker
        objectName: "chatWallpaperPicker"
        title: qsTr("Choose a chat background")
        fileMode: FileDialog.OpenFile
        nameFilters: [qsTr("Images (*.jpg *.jpeg *.png)")]
        onAccepted: {
            if (sheet.opened && sheet.category === 0)
                sheet.wallpaperError = sheet.prefs.chooseChatWallpaper(selectedFile) ? ""
                    : qsTr("Choose a readable JPEG or PNG image up to 15 MiB.")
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
            && !inviteTools.validDeviceHostAddress(value)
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
            feedback = qsTr("This is not a valid Nearline invite.")
            return false
        }
        relayUrl.text = String(fields.address)
        relayRoom.text = String(fields.room)
        relayKey.text = String(fields.key)
        pastedInvite.clear()
        feedback = fields.title ? qsTr("Invite for ") + fields.title + qsTr(". Review the server address, then choose Join room.")
                                : qsTr("Invite loaded. Review the server address, then choose Join room.")
        return true
    }
    function validAddressForJoin(value) {
        if (!validJoinAddress(value)) return false
        if (joinNetwork === "internet") return validRelayUrl(value)
        if (joinNetwork === "local") return inviteTools.validDeviceHostAddress(value)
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
            feedback = qsTr("Checking the room and invite…")
        } else if (opened) {
            feedbackIsError = true
            feedback = roomHub.statusText || qsTr("Could not join this room. Check the address and invite key.")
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
                sheet.feedback = sheet.roomHub.statusText || qsTr("Could not join this room. Check the address and invite key.")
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
        const match = host && host.active ? /^https:\/\/([0-9.]+):\d+$/.exec(String(host.address)) : null
        return match ? match[1] : ""
    }
    function startHosting() {
        attempted = true
        const name = hostRoom.text.trim()
        if (!/^[A-Za-z0-9_-]{1,64}$/.test(name)) { hostRoom.forceActiveFocus(); return }
        if (!host) {
            feedbackIsError = true
            feedback = qsTr("Device hosting is not available here.")
            return
        }
        const selectedAddress = host.active ? activeHostIp() : hostAddress.currentText
        if (!selectedAddress.length) {
            feedbackIsError = true
            feedback = qsTr("Connect to a trusted Wi‑Fi or private network and refresh the list.")
            return
        }
        const localRoomKnown = roomHub.roomList.some(function(entry) {
            return entry.deviceHosted && entry.room === name
                && String(entry.address).startsWith("https://" + selectedAddress + ":")
        })
        if (roomHub.roomList.length >= roomHub.roomCapacity && !localRoomKnown) {
            feedbackIsError = true
            feedback = qsTr("Leave a joined room before hosting another.")
            return
        }
        if (!appWindow.canNavigateCall()) return
        if (!host.start(name, selectedAddress)) {
            feedbackIsError = true
            feedback = host.error || qsTr("Nearline couldn’t start a server on this device.")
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
        if (quitPrompt.opened) quitPrompt.close()
        else if (category === 1 && connectionPage !== "main") openConnectionPage("main")
        else if (roomEntry || wide || category < 0) close()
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
        property bool technical: false
        LayoutMirroring.enabled: technical ? false : !!sheet.appWindow.rtl
        horizontalAlignment: TextInput.AlignLeft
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
            Label { text: sheet.appWindow.rtl ? "‹" : "›"; color: sheet.highlight; font.pixelSize: 21 }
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
        Eyebrow { text: qsTr("YOUR PREFERENCES") }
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
            LayoutMirroring.enabled: !!sheet.appWindow.rtl
            LayoutMirroring.childrenInherit: true
            spacing: 10
            Title { text: qsTr("Quit Nearline?") }
            Helper { text: qsTr("This closes Nearline and stops its background work and any rooms you’re hosting. On Windows, it also turns off Nearline startup and scheduled reminders for this copy.") }
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                Action {
                    text: qsTr("Cancel")
                    enabled: quitNearlineAction.enabled
                    onClicked: quitPrompt.close()
                }
                EmAction {
                    objectName: "confirmQuitNearline"
                    text: quitNearlineAction.enabled ? qsTr("Quit") : qsTr("Quitting…")
                    enabled: quitNearlineAction.enabled
                    onClicked: quitNearlineAction.trigger()
                }
            }
        }
    }

    contentItem: ColumnLayout {
        LayoutMirroring.enabled: !!sheet.appWindow.rtl
        LayoutMirroring.childrenInherit: true
        spacing: 12
        Shortcut {
            sequences: sheet.appWindow.handheld ? ["Esc", "Back"] : ["Esc", "Alt+Left"]
            enabled: sheet.opened && !quitPrompt.opened
            onActivated: sheet.navigateBack()
        }
        TapHandler {
            acceptedDevices: PointerDevice.Mouse
            acceptedButtons: Qt.BackButton
            enabled: sheet.opened && !quitPrompt.opened
            onTapped: sheet.navigateBack()
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 9
            Action {
                text: sheet.category === 1 && sheet.connectionPage !== "main" && sheet.wide ? qsTr("Back") : sheet.appWindow.rtl ? "›" : "‹"
                objectName: "settingsBackButton"
                Accessible.name: qsTr("Back")
                onClicked: sheet.navigateBack()
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2
                Eyebrow { text: sheet.roomEntry ? qsTr("NEARLINE ROOMS") : qsTr("MAKE NEARLINE YOURS") }
                Title { text: sheet.roomEntry ? qsTr("Room setup") : !sheet.wide && sheet.category >= 0 ? sheet.categories[sheet.category].title : qsTr("Settings") }
            }
            Action {
                visible: !sheet.roomEntry
                text: qsTr("Quit")
                objectName: "quitNearlineSettings"
                Accessible.name: qsTr("Quit Nearline and stop background activity")
                onClicked: quitPrompt.open()
            }
            Action { text: qsTr("Done"); objectName: "closeSettings"; onClicked: sheet.close() }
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
                        Eyebrow { text: qsTr("SETTINGS") }
                        Title { text: qsTr("Make it yours") }
                        Helper { text: qsTr("Choose a category to manage Nearline’s look, network, chat and alerts.") }
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        visible: sheet.category === 0
                        spacing: 10
                        Eyebrow { text: qsTr("APPEARANCE") }
                        Helper { text: qsTr("Choose a theme and palette. Hacker Dark uses a black background and terminal-style text. Aurora gives it electric-green highlights.") }
                        CopyText { text: qsTr("App language"); font.weight: Font.DemiBold }
                        RowLayout {
                            Layout.fillWidth: true
                            Action {
                                objectName: "selectEnglish"
                                text: "English"
                                Layout.fillWidth: true
                                checked: sheet.prefs.language === "en"
                                base: checked ? sheet.selectedPanel : sheet.panel
                                stroke: checked ? sheet.highlight : sheet.line
                                onClicked: sheet.prefs.language = "en"
                            }
                            Action {
                                objectName: "selectPersian"
                                text: "فارسی"
                                Layout.fillWidth: true
                                checked: sheet.prefs.language === "fa"
                                base: checked ? sheet.selectedPanel : sheet.panel
                                stroke: checked ? sheet.highlight : sheet.line
                                onClicked: sheet.prefs.language = "fa"
                            }
                        }
                        Rule {}
                        CopyText { text: qsTr("Theme"); font.weight: Font.DemiBold }
                        NLComboBox {
                            theme: sheet.appWindow
                            id: themeDropdown
                            objectName: "themeDropdown"
                            Layout.fillWidth: true
                            Accessible.name: qsTr("Theme")
                            textRole: "title"
                            valueRole: "key"
                            readonly property var themeChoices: [
                                { title: qsTr("Light"), key: "light" },
                                { title: qsTr("Daylight Blue"), key: "daylight" },
                                { title: qsTr("Ink & Peach"), key: "peach" },
                                { title: qsTr("Violet Signal"), key: "violet" },
                                { title: qsTr("Midnight Chrome"), key: "chrome" },
                                { title: qsTr("Dark"), key: "dark" },
                                { title: qsTr("Hacker"), key: "hacker" }
                            ]
                            model: themeChoices
                            // indexOfValue() sees an empty internal model during
                            // construction. Bind to the actual choices instead.
                            currentIndex: Math.max(0, themeChoices.findIndex(choice => choice.key === sheet.prefs.themeMode))
                            onActivated: function(index) {
                                if (index >= 0 && index < themeChoices.length)
                                    sheet.prefs.themeMode = themeChoices[index].key
                            }
                            palette.base: sheet.panel
                            palette.button: sheet.panel
                            palette.window: sheet.panel
                            palette.text: sheet.titleInk
                            palette.buttonText: sheet.titleInk
                            palette.windowText: sheet.titleInk
                            palette.highlight: sheet.highlight
                        }
                        CopyText { text: qsTr("Palette"); font.weight: Font.DemiBold }
                        RowLayout {
                            Layout.fillWidth: true
                            PaletteChoice { key: "aurora"; text: qsTr("Aurora"); swatch: sheet.hacker ? "#00ff00" : "#72b88d" }
                            PaletteChoice { key: "ember"; text: qsTr("Ember"); swatch: "#df9a72" }
                            PaletteChoice { key: "iris"; text: qsTr("Iris"); swatch: "#ae91dd" }
                        }
                        Rule {}
                        CopyText { text: qsTr("Chat background"); font.weight: Font.DemiBold }
                        Helper { text: qsTr("Every theme has its own background. A custom image stays on this device and is saved for the active theme.") }
                        Rectangle {
                            id: preview
                            objectName: "chatWallpaperPreview"
                            Layout.fillWidth: true
                            Layout.preferredHeight: 72
                            color: sheet.panel
                            border.color: sheet.line
                            ChatWallpaper {
                                objectName: "settingsWallpaperSwatch"
                                anchors.fill: parent
                                anchors.margins: 1
                                preferences: sheet.prefs
                            }
                            Label {
                                anchors.centerIn: parent
                                text: String(sheet.prefs.chatWallpaper).length > 0
                                      ? qsTr("Custom background") : qsTr("Theme default")
                                color: sheet.titleInk
                                font.pixelSize: 13
                                padding: 5
                                background: Rectangle { radius: 5; color: sheet.panel; border.color: sheet.line }
                            }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            Action {
                                objectName: "chooseChatBackground"
                                text: qsTr("Choose image…")
                                Layout.fillWidth: true
                                onClicked: chatWallpaperPicker.open()
                            }
                            Action {
                                objectName: "resetChatBackground"
                                text: qsTr("Restore default")
                                enabled: String(sheet.prefs.chatWallpaper).length > 0
                                onClicked: sheet.wallpaperError = sheet.prefs.resetChatWallpaper() ? ""
                                    : qsTr("Could not remove the custom background.")
                            }
                        }
                        ErrorLine { text: sheet.wallpaperError }

                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        visible: sheet.category === 1 && sheet.connectionPage === "main"
                        spacing: 10
                        Eyebrow { text: qsTr("CONNECTION") }
                        Helper { text: qsTr("Join someone else’s room, host on your own device, or create a room on an existing relay.") }
                        Destination {
                            objectName: "settingsOpenDeviceTools"
                            visible: sheet.deviceToolsAvailable
                            text: qsTr("Device Tools")
                            detail: qsTr("Manage linked devices and open their tools.")
                            onClicked: {
                                sheet.close()
                                sheet.deviceToolsRequested()
                            }
                        }
                        Destination {
                            visible: sheet.deviceToolsAvailable
                            text: qsTr("Linked Device Settings")
                            detail: qsTr("Edit access or disable a paired device.")
                            onClicked: { sheet.close(); sheet.deviceSettingsRequested() }
                        }
                        Destination {
                            visible: sheet.deviceToolsAvailable
                            text: qsTr("Custom pairing permissions")
                            detail: qsTr("Save a permission preset for future pairings.")
                            onClicked: { sheet.close(); sheet.pairingTemplateRequested() }
                        }
                        Eyebrow { text: qsTr("LOCAL ROOMS") }
                        Destination {
                            objectName: "settingsJoinLocalRoom"
                            text: qsTr("Join local room")
                            detail: qsTr("Use an invite from someone on the same trusted network.")
                            onClicked: { sheet.joinNetwork = "local"; sheet.openConnectionPage("join") }
                        }
                        Destination {
                            objectName: "settingsHostLocalRoom"
                            text: qsTr("Host local room")
                            detail: qsTr("Host a private room on this phone or computer.")
                            onClicked: sheet.openConnectionPage("host")
                        }
                        Rule {}
                        Eyebrow { text: qsTr("INTERNET ROOMS") }
                        Destination {
                            objectName: "settingsJoinInternetRoom"
                            text: qsTr("Join Internet room")
                            detail: qsTr("Connect with a private invite on a compatible HTTPS relay.")
                            onClicked: { sheet.joinNetwork = "internet"; sheet.openConnectionPage("join") }
                        }
                        Destination {
                            objectName: "settingsCreateInternetRoom"
                            text: qsTr("Create Internet room")
                            detail: qsTr("Use an existing HTTPS relay that allows room creation.")
                            onClicked: sheet.openConnectionPage("relay")
                        }
                        Rule { visible: sheet.roomHub.roomList.length > 0 }
                        Eyebrow { text: qsTr("JOINED ROOMS"); visible: sheet.roomHub.roomList.length > 0 }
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
                                        text: (roomRow.modelData.active ? qsTr("Selected · ") : "") +
                                              sheet.roomStatus(roomRow.modelData.state, roomRow.modelData.deviceHosted) +
                                              (roomRow.modelData.unread > 0 ? " · " + roomRow.modelData.unread + " unread" : "")
                                    }
                                    RowLayout {
                                        Layout.fillWidth: true
                                        Action {
                                            text: qsTr("Open")
                                            objectName: "openRoom_" + roomRow.modelData.room
                                            Accessible.name: qsTr("Open room ") + roomRow.modelData.room
                                            onClicked: if (sheet.appWindow.switchRoom(roomRow.modelData.id)) sheet.close()
                                        }
                                        Action {
                                            text: qsTr("Invite")
                                            Accessible.name: qsTr("Show private invite for ") + roomRow.modelData.room
                                            onClicked: sheet.roomHub.showInvite(roomRow.modelData.id)
                                        }
                                        Action {
                                            text: qsTr("Leave")
                                            Accessible.name: qsTr("Leave room ") + roomRow.modelData.room
                                            onClicked: sheet.appWindow.requestLeave(roomRow.modelData.id, roomRow.modelData.room)
                                        }
                                    }
                                }
                            }
                        }
                        Rule {}
                        ToggleRow {
                            text: qsTr("Pause local discovery")
                            testName: "pauseLocalDiscoveryToggle"
                            checked: sheet.appWindow.lanPaused
                            onToggled: value => {
                                sheet.appWindow.lanPaused = value
                                if (value && !sheet.appWindow.internetMode) sheet.appWindow.leaveConversation()
                            }
                        }
                        Helper { text: qsTr("Nearby stays available while you use Internet rooms. Pause it here to hide this device and stop listening for nearby chats for this session.") }
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        visible: sheet.category === 1 && sheet.connectionPage === "join"
                        spacing: 8
                        Eyebrow { text: qsTr("JOIN AN EXISTING ROOM") }
                        Title { text: sheet.joinNetwork === "local" ? qsTr("Join local room") : sheet.joinNetwork === "internet" ? qsTr("Join Internet room") : qsTr("Join room") }
                        Helper {
                            text: sheet.joinNetwork === "local" ? qsTr("Connect to the host’s trusted Wi-Fi first, then open their private invite.")
                                  : sheet.joinNetwork === "internet" ? qsTr("Use a private invite for a compatible HTTPS relay.")
                                  : qsTr("Use a private invite or enter the server address, room ID and key.")
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            Input {
                                id: pastedInvite
                                technical: true
                                objectName: "pasteRoomInvite"
                                Accessible.name: qsTr("Private invite link")
                                placeholderText: qsTr("Paste private invite link")
                                echoMode: TextInput.Password
                                inputMethodHints: Qt.ImhHiddenText | Qt.ImhSensitiveData | Qt.ImhNoPredictiveText
                                maximumLength: 900
                                onAccepted: sheet.fillInvite(text.trim())
                            }
                            Action {
                                text: qsTr("Load")
                                Accessible.name: qsTr("Load private invite")
                                onClicked: sheet.fillInvite(pastedInvite.text.trim())
                            }
                        }
                        Action {
                            text: qsTr("Paste invite")
                            objectName: "pasteClipboardInviteButton"
                            Layout.fillWidth: true
                            onClicked: {
                                const value = sheet.inviteTools.clipboardInvite()
                                if (value) sheet.fillInvite(value)
                                else {
                                    sheet.feedbackIsError = true
                                    sheet.feedback = qsTr("No valid Nearline invite was found on the clipboard.")
                                }
                            }
                        }
                        Action {
                            text: qsTr("Scan QR")
                            objectName: "scanRoomInviteButton"
                            Layout.fillWidth: true
                            onClicked: sheet.appWindow.openInviteScanner()
                        }
                        CopyText { text: qsTr("Server address") }
                        Input {
                            id: relayUrl
                            technical: true
                            objectName: "relayServerInput"
                            Accessible.name: qsTr("Server address")
                            placeholderText: "https://chat.example.com"
                            inputMethodHints: Qt.ImhUrlCharactersOnly | Qt.ImhNoPredictiveText
                            maximumLength: 255
                            invalid: sheet.connectionPage === "join" && sheet.attempted && !sheet.validAddressForJoin(text.trim())
                        }
                        ErrorLine {
                            text: !relayUrl.invalid ? "" : sheet.joinNetwork === "local" ? qsTr("Enter the private local address from this room’s invite.")
                                  : sheet.joinNetwork === "internet" ? qsTr("Enter the HTTPS relay address from this room’s invite.")
                                  : qsTr("Enter the server address from your invite.")
                        }
                        CopyText { text: qsTr("Room ID") }
                        Input {
                            id: relayRoom
                            technical: true
                            objectName: "relayRoomInput"
                            Accessible.name: qsTr("Room ID")
                            placeholderText: "e.g. weekend"
                            inputMethodHints: Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText
                            maximumLength: 64
                            invalid: sheet.connectionPage === "join" && sheet.attempted && !/^[A-Za-z0-9_-]{1,64}$/.test(text.trim())
                        }
                        ErrorLine { text: relayRoom.invalid ? qsTr("Enter the room ID from your invite.") : "" }
                        CopyText { text: qsTr("Invite key") }
                        Input {
                            id: relayKey
                            technical: true
                            objectName: "relayKeyInput"
                            Accessible.name: qsTr("Invite key")
                            echoMode: TextInput.Password
                            inputMethodHints: Qt.ImhHiddenText | Qt.ImhSensitiveData | Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
                            maximumLength: 128
                            invalid: sheet.connectionPage === "join" && sheet.attempted && !/^[A-Za-z0-9_-]{32,128}$/.test(text.trim())
                            onAccepted: sheet.joinRoom()
                        }
                        ErrorLine { text: relayKey.invalid ? qsTr("Enter the invite key from the room host.") : "" }
                        CopyText {
                            visible: text.length > 0
                            text: sheet.connectionPage === "join" ? sheet.feedback : ""
                            color: sheet.feedbackIsError ? sheet.red : sheet.titleInk
                        }
                        EmAction {
                            text: sheet.roomHub.joining ? qsTr("Checking invite…") : qsTr("Join room")
                            enabled: !sheet.roomHub.joining
                            objectName: "joinRelayButton"
                            Layout.fillWidth: true
                            onClicked: sheet.joinRoom()
                        }
                        Helper { text: qsTr("Share private invites only with people you trust. Room traffic is not end-to-end encrypted.") }
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        visible: sheet.category === 1 && sheet.connectionPage === "host"
                        spacing: 8
                        Eyebrow { text: qsTr("HOST A PRIVATE ROOM") }
                        Title { text: qsTr("Host local room") }
                        Helper { text: qsTr("Host on this device for people on the same trusted Wi‑Fi or private network. The room goes offline when the host device is unreachable.") }
                        ColumnLayout {
                            Layout.fillWidth: true
                            CopyText { text: qsTr("Room name") }
                            Input {
                                id: hostRoom
                                technical: true
                                objectName: "hostRoomNameInput"
                                Accessible.name: qsTr("Room name")
                                placeholderText: "e.g. weekend"
                                maximumLength: 64
                                inputMethodHints: Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText
                                invalid: sheet.connectionPage === "host" && sheet.attempted && !/^[A-Za-z0-9_-]{1,64}$/.test(text.trim())
                                onAccepted: sheet.startHosting()
                            }
                            ErrorLine {
                                objectName: "hostRoomNameError"
                                text: hostRoom.invalid ? (hostRoom.text.trim().length ? qsTr("Use only letters, numbers, hyphens or underscores.") : qsTr("Enter a room name to create your server.")) : ""
                            }
                            CopyText { text: qsTr("Private network address") }
                            RowLayout {
                                Layout.fillWidth: true
                                NLComboBox {
                                    theme: sheet.appWindow
                                    id: hostAddress
                                    objectName: "hostNetworkInput"
                                    Accessible.name: qsTr("Private network address")
                                    Layout.fillWidth: true
                                    model: sheet.host ? sheet.host.networks : []
                                    palette.base: sheet.panel
                                    palette.text: sheet.titleInk
                                    palette.highlight: sheet.highlight
                                    palette.highlightedText: sheet.highlightInk
                                    implicitHeight: 44
                                    enabled: !sheet.host || !sheet.host.active
                                    displayText: sheet.host && sheet.host.active ? sheet.activeHostIp() : (count ? currentText : qsTr("No private network found"))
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
                                    text: qsTr("Refresh")
                                    visible: !sheet.phone
                                    onClicked: if (sheet.host) sheet.host.refreshNetworks()
                                }
                            }
                            ErrorLine {
                                text: sheet.connectionPage === "host" && sheet.feedbackIsError ? sheet.feedback : ""
                            }
                            EmAction {
                                text: qsTr("Create room")
                                objectName: "createHostedRoomButton"
                                Layout.fillWidth: true
                                onClicked: sheet.startHosting()
                            }
                        }
                        ColumnLayout {
                            visible: !!sheet.host && sheet.host.active
                            Layout.fillWidth: true
                            CopyText {
                                text: sheet.host && !sheet.host.online ? qsTr("Host offline") : qsTr("Server online")
                                color: sheet.host && !sheet.host.online ? sheet.red : sheet.titleInk
                                font.weight: Font.DemiBold
                            }
                            ErrorLine { text: sheet.host && sheet.host.active && !sheet.host.online ? sheet.host.error : "" }
                            Helper { text: sheet.host && sheet.host.active ? sheet.host.address.toString() : "" }
                            Helper {
                                visible: !!sheet.host && sheet.host.active
                                         && (sheet.host.usingAlternatePort || sheet.host.inviteEndpointChanged)
                                text: sheet.host && sheet.host.inviteEndpointChanged
                                      ? qsTr("This room’s network address or port changed. Share a fresh invite.")
                                      : qsTr("Using a backup room port. Share a fresh private invite; guests on an older app may need to update.")
                            }
                            Helper {
                                text: Qt.platform.os === "android"
                                      ? qsTr("Keep this phone on and connected. Use Home to leave Nearline running with its hosting notification. Force-stopping the app takes the room offline.")
                                      : Qt.platform.os === "ios" ? qsTr("Keep Nearline open and connected. Hosting pauses when this app goes to the background.")
                                      : qsTr("Keep this computer on and connected. Minimize Nearline to leave it running. Quitting takes the room offline.")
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
                                            text: qsTr("Private invite")
                                            Accessible.name: qsTr("Show invite for ") + hostedRow.modelData
                                            enabled: !!hostedRow.membership
                                            onClicked: if (sheet.roomHub.showInvite(hostedRow.membership.id)) sheet.close()
                                        }
                                        Action {
                                            text: qsTr("Stop room")
                                            Accessible.name: qsTr("Stop hosting ") + hostedRow.modelData
                                            onClicked: {
                                                sheet.host.stopRoom(hostedRow.modelData)
                                                sheet.clearValidation()
                                            }
                                        }
                                    }
                                }
                            }
                        }
                        Helper { text: qsTr("For friends outside your private network, use an HTTPS relay. Do not expose a device-hosted server directly to the internet.") }
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        visible: sheet.category === 1 && sheet.connectionPage === "relay"
                        spacing: 8
                        Eyebrow { text: qsTr("HOSTED HTTPS RELAY") }
                        Title { text: qsTr("Create Internet room") }
                        Helper { text: qsTr("Enter the address of a compatible HTTPS relay that allows room creation. Nearline does not include a public relay.") }
                        CopyText { text: qsTr("Server HTTPS address") }
                        Input {
                            id: createRelayUrl
                            technical: true
                            objectName: "createRelayServerInput"
                            Accessible.name: qsTr("Server HTTPS address")
                            placeholderText: "https://chat.example.com"
                            inputMethodHints: Qt.ImhUrlCharactersOnly | Qt.ImhNoPredictiveText
                            maximumLength: 255
                            invalid: sheet.connectionPage === "relay" && sheet.attempted && !sheet.validRelayUrl(text.trim())
                            onAccepted: sheet.createOnRelay()
                        }
                        ErrorLine {
                            objectName: "createRelayAddressError"
                            text: createRelayUrl.invalid ? qsTr("Enter the HTTPS address of a Nearline relay.") : ""
                        }
                        EmAction {
                            text: sheet.roomHub.creating ? qsTr("Creating…") : qsTr("Create room")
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
                        Eyebrow { text: qsTr("COMPOSER") }
                        ToggleRow {
                            text: qsTr("Enter sends a message")
                            testName: "sendOnEnterToggle"
                            checked: sheet.prefs.sendOnEnter
                            onToggled: value => sheet.prefs.sendOnEnter = value
                        }
                        Helper { text: qsTr("Turn this off to send only with the Send button.") }
                        Rule {}
                        Eyebrow { text: qsTr("READING") }
                        ToggleRow {
                            text: qsTr("Show timestamps")
                            testName: "showMessageTimeToggle"
                            checked: sheet.prefs.showMessageTime
                            onToggled: value => sheet.prefs.showMessageTime = value
                        }
                        ToggleRow {
                            text: qsTr("Compact message spacing")
                            testName: "compactMessagesToggle"
                            checked: sheet.prefs.compactMessages
                            onToggled: value => sheet.prefs.compactMessages = value
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            CopyText { text: qsTr("Chat font size · ") + sheet.prefs.chatFontSize; font.weight: Font.DemiBold }
                            Action { text: qsTr("Reset"); objectName: "resetChatFontSize"; onClicked: sheet.prefs.chatFontSize = 15 }
                        }
                        Slider {
                            objectName: "chatFontSizeSlider"
                            Layout.fillWidth: true
                            from: 12
                            to: 24
                            stepSize: 1
                            snapMode: Slider.SnapAlways
                            value: sheet.prefs.chatFontSize
                            Accessible.name: qsTr("Chat font size")
                            palette.highlight: sheet.highlight
                            onMoved: sheet.prefs.chatFontSize = Math.round(value)
                            Keys.onLeftPressed: event => { sheet.prefs.chatFontSize -= 1; event.accepted = true }
                            Keys.onRightPressed: event => { sheet.prefs.chatFontSize += 1; event.accepted = true }
                        }
                        CopyText {
                            objectName: "chatFontPreview"
                            text: qsTr("Your messages will look like this.")
                            font.pixelSize: sheet.prefs.chatFontSize
                        }
                        Rule {}
                        Eyebrow { text: qsTr("FILES, VOICE & PRIVACY") }
                        Helper { text: qsTr("Voice notes never send until you tap Send. File limits depend on the connection type.") }
                        ToggleRow {
                            text: qsTr("Automatically approve Internet Shared Files requests")
                            testName: "autoApproveExternalShare"
                            checked: !!sheet.roomHub.active && sheet.roomHub.active.externalShareAutoApprove
                            onToggled: value => {
                                if (sheet.roomHub.active) sheet.roomHub.active.setExternalShareAutoApprove(value)
                            }
                        }
                        Helper { text: qsTr("Off by default. When on, people can download files you explicitly offer them in an Internet room without asking again. It does not publish your Nearby list.") }
                        Helper { text: qsTr("Do not open unfamiliar files. Nearby chat and file connections require encryption. A Room server can still read Room traffic.") }
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        visible: sheet.category === 3
                        spacing: 8
                        Eyebrow { text: qsTr("ALERTS") }
                        ToggleRow {
                            text: qsTr("In-app alerts")
                            checked: sheet.alertCenter.enabled
                            onToggled: value => sheet.alertCenter.enabled = value
                        }
                        ToggleRow {
                            visible: Qt.platform.os === "android"
                            text: qsTr("Android system alerts")
                            checked: sheet.alertCenter.systemAlerts
                            onToggled: value => sheet.alertCenter.systemAlerts = value
                        }
                        ToggleRow {
                            visible: Qt.platform.os === "android" || Qt.platform.os === "windows"
                            text: qsTr("Keep receiving in the background")
                            testName: "androidBackgroundDelivery"
                            checked: sheet.alertCenter.backgroundDelivery
                            onToggled: value => sheet.alertCenter.backgroundDelivery = value
                        }
                        ToggleRow {
                            visible: Qt.platform.os === "windows" && canHostInTray
                            text: qsTr("Start Nearline when I sign in to Windows")
                            testName: "windowsStartAtSignIn"
                            checked: sheet.alertCenter.windowsStartAtSignIn
                            onToggled: value => sheet.alertCenter.setWindowsStartAtSignIn(value)
                        }
                        Helper {
                            visible: Qt.platform.os === "windows" && sheet.alertCenter.windowsStartupStatus.length > 0
                            text: sheet.alertCenter.windowsStartupStatus
                        }
                        ToggleRow {
                            text: qsTr("Notify me about direct messages")
                            checked: sheet.alertCenter.directMessageAlerts
                            onToggled: value => sheet.alertCenter.directMessageAlerts = value
                        }
                        ToggleRow {
                            text: qsTr("Notify me when mentioned in a Room")
                            checked: sheet.alertCenter.roomMentionAlerts
                            onToggled: value => sheet.alertCenter.roomMentionAlerts = value
                        }
                        Helper {
                            visible: Qt.platform.os === "windows"
                            text: qsTr("Closing the window keeps Nearline in the system tray while this is on. Use Quit Nearline to stop receiving.")
                        }
                        Helper {
                            visible: Qt.platform.os === "android"
                            text: sheet.alertCenter.androidDeliveryStatus.length > 0
                                ? sheet.alertCenter.androidDeliveryStatus
                                : qsTr("On by default. Android notification permission is required for the persistent stop control. This won’t work after force-stop or restart until you reopen Nearline.")
                        }
                        Action {
                            visible: Qt.platform.os === "android" && sheet.alertCenter.backgroundDelivery
                                && !sheet.alertCenter.deliveryNotificationsAllowed
                            text: qsTr("Allow Android notifications")
                            onClicked: sheet.alertCenter.requestDeliveryNotifications()
                        }
                        Action {
                            visible: Qt.platform.os === "android" && sheet.alertCenter.systemAlerts
                                && !sheet.alertCenter.fullScreenCallsAllowed
                            text: qsTr("Manage full-screen call alerts")
                            onClicked: sheet.alertCenter.openFullScreenCallSettings()
                        }
                        Helper {
                            visible: Qt.platform.os === "android" && sheet.alertCenter.systemAlerts
                            text: qsTr("Incoming room calls can ring through Android. If Android does not allow full-screen alerts, use the normal notification.")
                        }
                        Rule {}
                        ToggleRow {
                            text: qsTr("Notify me when a room host returns")
                            testName: "notifyHostOnlineToggle"
                            checked: !!sheet.prefs.notifyHostOnline
                            onToggled: value => sheet.prefs.notifyHostOnline = value
                        }
                        Helper { text: qsTr("Get an alert when Nearline reconnects to a room that went offline. Nearline needs to be running; these aren’t push alerts.") }
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        visible: sheet.category === 4
                        spacing: 8
                        Eyebrow { text: qsTr("YOUR PROFILE") }
                        Title { text: qsTr("Your name and photo") }
                        Helper {
                            visible: sheet.localMesh.temporaryProfile
                            objectName: "settingsTemporaryPcProfileNotice"
                            text: qsTr("Temporary PC profile: %1. Your saved phone profile returns when the PC disconnects. Changes below update only your saved phone profile.").arg(sheet.localMesh.displayName)
                        }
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
                                Action { text: qsTr("Choose photo"); objectName: "settingsChoosePhoto"; Layout.fillWidth: true; onClicked: settingsPhotoPicker.open() }
                                Action {
                                    text: qsTr("Remove photo")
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
                            text: qsTr("A photo is optional. When you save a photo, nearby peers and people in your joined rooms can see it. Remove the photo and save if you don't want it shown.")
                        }
                        CopyText { text: qsTr("Display name"); font.weight: Font.DemiBold }
                        Input {
                            id: settingsProfileName
                            objectName: "settingsDisplayName"
                            Accessible.name: qsTr("Display name")
                            placeholderText: qsTr("Your display name")
                            maximumLength: 80
                            invalid: sheet.profileNameError.length > 0
                            onTextEdited: { sheet.profileNameError = ""; sheet.profileFeedback = "" }
                            onAccepted: sheet.saveProfile()
                        }
                        ErrorLine { text: sheet.profileNameError }
                        EmAction {
                            text: qsTr("Save profile")
                            objectName: "saveSettingsProfile"
                            Layout.fillWidth: true
                            onClicked: sheet.saveProfile()
                        }
                        Helper { visible: text.length > 0; text: sheet.profileFeedback }
                        Action {
                            text: qsTr("Backup and restore")
                            objectName: "profileBackupButton"
                            Layout.fillWidth: true
                            onClicked: {
                                sheet.close()
                                sheet.appWindow.openAccountBackup()
                            }
                        }
                        Rule {}
                        Eyebrow { text: qsTr("AT A GLANCE") }
                        RowLayout {
                            Layout.fillWidth: true
                            Metric { caption: qsTr("Relay rooms"); value: String(sheet.relayCount) }
                            Metric { caption: qsTr("Device rooms"); value: String(sheet.hostedCount) }
                            Metric { caption: qsTr("Rooms online"); value: String(sheet.onlineRoomCount) }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            Metric { caption: qsTr("Nearby online"); value: String(sheet.nearbyOnline) }
                            Metric { caption: qsTr("Room peers"); value: String(sheet.appWindow.relay.peers.filter(peer => peer.online).length) }
                            Metric { caption: qsTr("Room unread"); value: String(sheet.appWindow.roomUnread) }
                        }
                        Helper {
                            text: qsTr("Connection: ") + (sheet.appWindow.internetMode ? sheet.appWindow.relayLabel
                                : sheet.appWindow.lanPaused ? qsTr("Nearby discovery paused") : qsTr("Nearby discovery active"))
                                + (sheet.host && sheet.host.active ? (sheet.host.error ? qsTr(" · Host offline") : qsTr(" · Hosting a room")) : "")
                        }
                        Action {
                            id: profileSharedFilesButton
                            visible: typeof sheet.appWindow.openMySharedFiles === "function"
                            text: qsTr("Manage shared files")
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
        if (state === "offline" || (state === "retrying" && deviceHosted)) return qsTr("Offline · reconnecting")
        if (state === "retrying") return qsTr("Reconnecting…")
        if (state === "online") return qsTr("Connected")
        if (state === "rejected") return qsTr("Connection declined")
        if (state === "connecting") return qsTr("Connecting…")
        return qsTr("Not connected")
    }
}
