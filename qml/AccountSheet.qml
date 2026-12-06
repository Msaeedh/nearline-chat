pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs

Popup {
    id: sheet
    required property var app
    required property var account
    objectName: "accountSheet"
    anchors.centerIn: Overlay.overlay
    width: Math.min(720, Math.max(292, app.width - 18))
    height: Math.min(790, Math.max(240, app.height - 24 - (app.keyboardLift || 0)))
    padding: width < 400 ? 8 : 13
    modal: true
    focus: true
    closePolicy: Popup.CloseOnEscape
    font.family: app.font.family
    palette.window: app.sidebar
    palette.windowText: app.ink
    palette.base: app.canvas
    palette.text: app.ink
    palette.button: app.raised
    palette.buttonText: app.ink
    palette.highlight: app.accent
    palette.highlightedText: app.accentInk

    property int page: 0
    property bool showId: false
    property bool selectingContacts: false
    property var selectedContacts: []
    readonly property var sortedContacts: app.sortedChats(account.contacts || [], "account:")
    function chooseContact(key) {
        const chosen = selectedContacts.slice()
        const index = chosen.indexOf(key)
        if (index < 0) chosen.push(key)
        else chosen.splice(index, 1)
        selectedContacts = chosen
    }
    function saveContactPins(pinned) {
        app.setChatPins(selectedContacts, pinned)
        selectedContacts = []
    }
    function moveContactPin(direction) {
        if (selectedContacts.length !== 1) return
        app.moveChatPin(selectedContacts[0], sortedContacts.map(peer => "account:" + peer.account_id), direction)
    }
    property bool ownsVoice: false
    property bool autoSendVoice: false
    property string voiceTarget: ""
    property string notice: ""
    property string deviceTarget: ""
    property bool pickingFile: false
    property string pickDestination: ""
    property bool pickForDevice: false
    property var outgoingFile: null
    readonly property int maxFile: 4 * 1024 * 1024
    readonly property bool serverSelected: !!account.serviceUrl && serviceInput.text.trim() === account.serviceUrl
    readonly property bool ownConversation: account.authenticated && !!account.accountId && account.selectedAccount === account.accountId
    readonly property var contact: (account.contacts || []).find(c => c.account_id === account.selectedAccount) || null
    readonly property var targetDevice: (account.devices || []).find(d => d.device_id === deviceTarget) || null
    readonly property bool inChat: page === 2 && (ownConversation || contact !== null) && account.authenticated
    readonly property bool haveVoice: ownsVoice && !!attachments.voiceDraft.kind
    readonly property bool canSend: inChat && !account.busy && !pickingFile &&
        (outgoingFile || haveVoice || (ownsVoice && attachments.recording) || composer.text.trim().length > 0)

    function openMyDevices() { page = account.authenticated ? 1 : 0; open() }
    function openContacts() { page = account.authenticated ? 2 : 0; open() }
    function cancelVoice() {
        autoSendVoice = false
        voiceDeadline.stop()
        if (ownsVoice && attachments.fileStageBlockedByAudio()) attachments.cancelRecording()
        if (ownsVoice) attachments.clearVoiceDraft()
        ownsVoice = false
        voiceTarget = ""
    }
    function resetSelection() {
        cancelVoice()
        outgoingFile = null
        deviceTarget = ""
        pickDestination = ""
        pickingFile = false
        composer.clear()
        selectingContacts = false
        selectedContacts = []
        Qt.inputMethod.hide()
    }
    function goContacts() {
        const devices = ownConversation
        resetSelection()
        account.selectAccount("")
        page = devices ? 1 : 2
    }
    function deviceDescription(device) {
        const type = device.device_type === "phone" || device.device_type === "mobile" ? qsTr("Phone") : qsTr("Computer")
        const last = displayTime(device.last_seen)
        return type + " · " + (device.version || qsTr("Unknown"))
            + " · " + (device.online ? qsTr("Online") : last ? qsTr("Last seen: %1").arg(last) : qsTr("Offline"))
    }
    function displayTime(value) {
        if (!value) return ""
        const numeric = Number(value)
        const date = isNaN(numeric) ? new Date(value) : new Date(numeric < 100000000000 ? numeric * 1000 : numeric)
        return isNaN(date.getTime()) ? "" : Qt.locale().toString(date, Locale.ShortFormat)
    }
    function messageStatus(value) {
        switch (value) {
        case "queued": return qsTr("Queued")
        case "sending": return qsTr("Sending")
        case "sent": return qsTr("Sent")
        case "delivered": return qsTr("Delivered")
        case "seen": return qsTr("Seen")
        case "timeout":
        case "failed": return qsTr("Not sent")
        default: return ""
        }
    }
    function formatBytes(value) {
        const size = Number(value)
        if (!size) return ""
        if (size < 1024) return qsTr("%1 B").arg(size)
        if (size < 1024 * 1024) return qsTr("%1 KB").arg((size / 1024).toFixed(1))
        return qsTr("%1 MB").arg((size / (1024 * 1024)).toFixed(1))
    }
    function chooseFile(forDevice, destination) {
        if (!destination.length || pickingFile || outgoingFile || ownsVoice || attachments.fileStageBlockedByAudio()) return
        Qt.inputMethod.hide()
        notice = ""
        pickingFile = true
        pickDestination = destination
        pickForDevice = forDevice
        // Native Android chat picker returns an app-readable content URL via Attachments.
        if (Qt.platform.os === "android") {
            if (!attachments.chooseChatFiles()) finishFile([], qsTr("Could not open the file picker."))
        } else if (forDevice) {
            filePicker.open()
        } else {
            filesPicker.open()
        }
    }
    function finishFile(urls, error) {
        if (!pickingFile) return
        pickingFile = false
        if (!visible || !pickDestination.length) return
        const limit = pickForDevice ? 1 : 10
        if (error || !urls.length || urls.length > limit) {
            notice = error || (urls.length > limit ? (pickForDevice
                     ? qsTr("Choose one file for this transfer.") : qsTr("Choose up to 10 files.")) : "")
            pickDestination = ""
            return
        }
        const payloads = []
        for (const url of urls) {
            const payload = attachments.prepareFileWithLimit(url, maxFile)
            if (!payload.kind) {
                notice = qsTr("Choose readable files up to 4 MiB each.")
                pickDestination = ""
                return
            }
            payloads.push(payload)
        }
        outgoingFile = { payloads: payloads, id: pickDestination, device: pickForDevice }
        pickDestination = ""
    }
    function removeStaged(index) {
        if (!outgoingFile) return
        const batch = outgoingFile.payloads.slice()
        batch.splice(index, 1)
        outgoingFile = batch.length ? { payloads: batch, id: outgoingFile.id, device: outgoingFile.device } : null
    }
    function sendFile() {
        const pending = outgoingFile
        if (!pending || account.busy) return
        let sent = 0
        for (const payload of pending.payloads) {
            const submitted = pending.device ? account.sendToDevice(pending.id, payload)
                                             : account.sendPayload(pending.id, payload)
            if (!submitted) break
            ++sent
        }
        const remaining = pending.payloads.slice(sent)
        outgoingFile = remaining.length ? { payloads: remaining, id: pending.id, device: pending.device } : null
    }
    function sendVoice() {
        if (!haveVoice || !voiceTarget.length || account.busy) return
        if (account.sendPayload(voiceTarget, attachments.voiceDraft)) cancelVoice()
    }
    function submit() {
        if (!canSend) return
        if (outgoingFile && !outgoingFile.device) {
            sendFile()
        } else if (ownsVoice && attachments.recording) {
            autoSendVoice = true
            voiceDeadline.restart()
            attachments.stopRecording()
        } else if (haveVoice) {
            sendVoice()
        } else if (account.sendText(account.selectedAccount, composer.text.trim())) {
            composer.clear()
        }
    }

    onInChatChanged: if (inChat) {
        timeline.keepEnd = true
        Qt.callLater(timeline.positionViewAtEnd)
    }
    onAboutToShow: {
        if (!account.authenticated) page = 0
        serviceInput.text = account.serviceUrl || ""
        profileInput.text = account.name || ""
        notice = ""
        if (account.authenticated) account.refresh()
    }
    onClosed: {
        resetSelection()
        showId = false
        pairInput.clear()
        contactInput.clear()
    }
    readonly property bool sessionAuthenticated: account.authenticated
    onSessionAuthenticatedChanged: {
        if (!sessionAuthenticated) {
            resetSelection()
            page = 0
        } else {
            profileInput.text = account.name || ""
            newName.clear()
            enrollment.clear()
        }
    }
    Connections {
        target: attachments
        function onChatFilesChosen(urls, error) { sheet.finishFile(urls, error) }
        function onStateChanged() {
            if (!sheet.autoSendVoice || attachments.recording || !sheet.haveVoice) return
            sheet.autoSendVoice = false
            voiceDeadline.stop()
            if (sheet.inChat && sheet.voiceTarget === sheet.account.selectedAccount) sheet.sendVoice()
        }
    }
    Timer {
        interval: 450
        running: sheet.opened && sheet.inChat && sheet.app.active && timeline.atYEnd && !timeline.moving
                 && !linkedFiles.opened && !contactDetails.opened
                 && (sheet.account.messages || []).some(row => row.direction === "incoming" && !row.read)
        onTriggered: sheet.account.markRead(sheet.account.selectedAccount)
    }
    Timer {
        id: voiceDeadline
        interval: 6000
        onTriggered: sheet.autoSendVoice = false
    }
    FileDialog {
        id: filePicker
        title: qsTr("Choose a file")
        fileMode: FileDialog.OpenFile
        onAccepted: sheet.finishFile([selectedFile], "")
        onRejected: sheet.finishFile([], "")
    }
    FileDialog {
        id: filesPicker
        title: qsTr("Choose files")
        fileMode: FileDialog.OpenFiles
        onAccepted: sheet.finishFile(selectedFiles, "")
        onRejected: sheet.finishFile([], "")
    }
    Dialog {
        id: contactDetails
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(440, sheet.width - 14)
        height: Math.min(425, sheet.height - 18)
        title: qsTr("Contact devices")
        modal: true
        standardButtons: Dialog.Close
        background: Rectangle { radius: 13; color: sheet.app.raised; border.color: sheet.app.divider }
        contentItem: ListView {
            clip: true
            model: (sheet.account.contactDetails || {}).devices || []
            spacing: 6
            ScrollBar.vertical: ScrollBar {}
            delegate: Column {
                id: offeredDevice
                required property var modelData
                width: ListView.view.width
                spacing: 3
                Caption {
                    width: parent.width
                    text: offeredDevice.modelData.device_name || qsTr("Linked device")
                }
                Muted {
                    width: parent.width
                    text: sheet.deviceDescription(offeredDevice.modelData)
                }
                Divider { width: parent.width }
            }
        }
    }
    ConversationFiles {
        id: linkedFiles
        appWindow: sheet.app
        transferStore: localTransfers
        activeKey: sheet.opened && sheet.inChat ? "account:" + sheet.account.selectedAccount : ""
    }
    Dialog {
        id: confirmAccess
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(440, sheet.width - 14)
        modal: true
        title: qsTr("Confirm account change")
        contentHeight: 84
        standardButtons: Dialog.Yes | Dialog.No
        property string deviceId: ""
        property string displayName: ""
        contentItem: Label {
            text: confirmAccess.deviceId.length
                ? qsTr("Remove %1 from your account? It will no longer receive new messages or files.").arg(confirmAccess.displayName)
                : qsTr("Sign out of this device? To sign in again you will need another linked device to approve it.")
            color: sheet.app.ink
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
        }
        background: Rectangle { radius: 13; color: sheet.app.raised; border.color: sheet.app.divider }
        onAccepted: {
            if (deviceId.length) sheet.account.revokeDevice(deviceId)
            else sheet.account.signOut()
        }
    }

    background: Rectangle {
        color: sheet.app.sidebar
        border.color: sheet.app.divider
        radius: 16
    }
    component Caption: Label {
        color: sheet.app.ink
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
        font.pixelSize: 14
    }
    component Title: Caption {
        font.pixelSize: 17
        font.weight: Font.DemiBold
    }
    component Muted: Caption {
        color: sheet.app.hint
        font.pixelSize: 13
    }
    component Field: TextField {
        color: sheet.app.ink
        placeholderTextColor: sheet.app.hint
        selectByMouse: true
        background: Rectangle {
            radius: 8
            color: sheet.app.canvas
            border.color: parent.activeFocus ? sheet.app.accent : sheet.app.divider
        }
    }
    component Action: NLButton {
        base: sheet.app.raised
        ink: sheet.app.ink
        stroke: sheet.app.divider
        focusColor: sheet.app.accent
    }
    component Icon: ChatIconButton {
        base: sheet.app.raised
        ink: sheet.app.accent
        stroke: sheet.app.divider
        focusColor: sheet.app.accent
        ToolTip.visible: hovered
        ToolTip.text: Accessible.name
    }
    component DiscardVoice: ToolButton {
        id: discardVoice
        implicitWidth: 44
        implicitHeight: 44
        hoverEnabled: true
        Accessible.name: qsTr("Discard voice draft")
        ToolTip.visible: hovered
        ToolTip.text: Accessible.name
        background: Rectangle {
            anchors.centerIn: parent
            width: 31
            height: 31
            radius: 8
            color: discardVoice.hovered || discardVoice.down ? sheet.app.tone : sheet.app.raised
            border.color: discardVoice.visualFocus ? sheet.app.accent : sheet.app.divider
        }
        contentItem: Item {
            Canvas {
                anchors.centerIn: parent
                width: 18
                height: 18
                readonly property color ink: sheet.app.dark ? "#ff8e88" : "#b5302b"
                onInkChanged: requestPaint()
                onPaint: {
                    const ctx = getContext("2d")
                    ctx.clearRect(0, 0, width, height)
                    ctx.strokeStyle = ink
                    ctx.lineWidth = 1.65
                    ctx.lineJoin = "round"
                    ctx.lineCap = "round"
                    ctx.beginPath()
                    ctx.moveTo(3, 5); ctx.lineTo(15, 5)
                    ctx.moveTo(6, 5); ctx.lineTo(7, 3); ctx.lineTo(11, 3); ctx.lineTo(12, 5)
                    ctx.moveTo(5, 6); ctx.lineTo(6, 15); ctx.lineTo(12, 15); ctx.lineTo(13, 6)
                    ctx.moveTo(8, 8); ctx.lineTo(8, 12)
                    ctx.moveTo(10, 8); ctx.lineTo(10, 12)
                    ctx.stroke()
                }
            }
        }
        onClicked: sheet.cancelVoice()
    }
    component Divider: Rectangle { color: sheet.app.divider; implicitHeight: 1 }

    contentItem: ColumnLayout {
        LayoutMirroring.enabled: !!sheet.app.rtl
        LayoutMirroring.childrenInherit: true
        spacing: 6
        RowLayout {
            Layout.fillWidth: true
            Icon {
                glyph: "back"
                visible: sheet.inChat
                Accessible.name: sheet.ownConversation ? qsTr("Back to my devices") : qsTr("Back to contacts")
                onClicked: sheet.goContacts()
            }
            Title {
                Layout.fillWidth: true
                maximumLineCount: 1
                elide: Text.ElideRight
                text: sheet.inChat ? (sheet.ownConversation ? qsTr("My device transfers") : sheet.contact.name) : qsTr("Nearline account")
            }
            Icon {
                glyph: "menu"
                visible: sheet.inChat && !sheet.ownConversation
                Accessible.name: qsTr("Contact devices")
                onClicked: contactDetails.open()
            }
            Icon {
                objectName: "accountConversationFiles"
                visible: sheet.inChat
                glyph: "clip"
                Accessible.name: qsTr("Received files")
                onClicked: linkedFiles.showLinkedAccount(sheet.account, sheet.account.selectedAccount, linkedFiles.activeKey)
            }
            Icon { glyph: "close"; Accessible.name: qsTr("Close"); onClicked: sheet.close() }
        }
        RowLayout {
            visible: !sheet.inChat && sheet.account.authenticated
            Layout.fillWidth: true
            spacing: 4
            Repeater {
                model: [qsTr("Account"), qsTr("My devices"), qsTr("Contacts")]
                delegate: Action {
                    required property int index
                    required property string modelData
                    Layout.fillWidth: true
                    text: modelData
                    leftPadding: 5
                    rightPadding: 5
                    base: sheet.page === index ? sheet.app.tone : sheet.app.raised
                    onClicked: { sheet.resetSelection(); sheet.page = index }
                }
            }
        }
        Muted {
            visible: text.length > 0
            text: sheet.notice || sheet.account.statusText || ""
            Layout.fillWidth: true
            maximumLineCount: 3
            elide: Text.ElideRight
        }

        StackLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            currentIndex: sheet.inChat ? 3 : sheet.page

            ScrollView {
                id: accountPage
                clip: true
                contentWidth: availableWidth
                ColumnLayout {
                    width: accountPage.availableWidth
                    spacing: 7
                    Title { Layout.fillWidth: true; text: qsTr("Account server") }
                    Muted {
                        Layout.fillWidth: true
                        text: qsTr("Accounts link your devices across networks through an HTTPS Nearline service you trust. Nearby and Rooms work without an account. No hosted account service is bundled.")
                    }
                    Field {
                        id: serviceInput
                        objectName: "accountServiceUrlInput"
                        Layout.fillWidth: true
                        readOnly: sheet.account.authenticated || sheet.account.busy || sheet.account.state === "pairing"
                        inputMethodHints: Qt.ImhUrlCharactersOnly | Qt.ImhNoPredictiveText
                        placeholderText: "https://"
                        Accessible.name: qsTr("HTTPS account server address")
                    }
                    Action {
                        id: saveService
                        objectName: "accountConfigureButton"
                        visible: !sheet.account.authenticated && sheet.account.state !== "pairing"
                        enabled: !sheet.account.busy && serviceInput.text.trim().startsWith("https://")
                        text: qsTr("Use this server")
                        onClicked: {
                            if (sheet.account.configure(serviceInput.text.trim()))
                                serviceInput.text = sheet.account.serviceUrl
                        }
                    }
                    Title { Layout.fillWidth: true; visible: !sheet.account.authenticated; text: qsTr("Choose how to start") }
                    Field {
                        id: deviceName
                        objectName: "accountDeviceNameInput"
                        visible: !sheet.account.authenticated
                        Layout.fillWidth: true
                        text: sheet.app.handheld ? qsTr("My phone") : qsTr("My computer")
                        maximumLength: 60
                        Accessible.name: qsTr("Device name")
                    }
                    Field {
                        id: newName
                        objectName: "accountNewNameInput"
                        visible: !sheet.account.authenticated
                        Layout.fillWidth: true
                        maximumLength: 60
                        placeholderText: qsTr("Your name")
                    }
                    Field {
                        id: enrollment
                        objectName: "accountEnrollmentKeyInput"
                        visible: !sheet.account.authenticated
                        Layout.fillWidth: true
                        maximumLength: 160
                        echoMode: TextInput.Password
                        selectByMouse: false
                        inputMethodHints: Qt.ImhSensitiveData | Qt.ImhNoPredictiveText
                        placeholderText: qsTr("Enrollment key (if required)")
                    }
                    Action {
                        objectName: "accountCreateButton"
                        visible: !sheet.account.authenticated
                        enabled: sheet.serverSelected && sheet.account.state !== "pairing" && !sheet.account.busy
                                 && newName.text.trim().length > 0 && deviceName.text.trim().length > 0
                        text: qsTr("Create an account")
                        onClicked: if (sheet.account.createAccount(newName.text.trim(), deviceName.text.trim(), enrollment.text.trim()))
                            enrollment.clear()
                    }
                    Divider { visible: !sheet.account.authenticated; Layout.fillWidth: true }
                    Title { Layout.fillWidth: true; visible: !sheet.account.authenticated; text: qsTr("Link this device") }
                    Muted {
                        visible: !sheet.account.authenticated
                        Layout.fillWidth: true
                        text: qsTr("On a device already on your account, open My devices and generate a code. Enter it here and approve the request on the original device.")
                    }
                    Field {
                        id: pairInput
                        objectName: "accountPairCodeInput"
                        visible: !sheet.account.authenticated
                        Layout.fillWidth: true
                        readOnly: sheet.account.state === "pairing"
                        maximumLength: 80
                        inputMethodHints: Qt.ImhNoPredictiveText | Qt.ImhPreferUppercase
                        placeholderText: qsTr("One-time pairing code")
                    }
                    Action {
                        objectName: "accountRequestPairingButton"
                        visible: !sheet.account.authenticated
                        enabled: sheet.serverSelected && sheet.account.state !== "pairing" && !sheet.account.busy
                                 && pairInput.text.trim().length > 0 && deviceName.text.trim().length > 0
                        text: qsTr("Request pairing")
                        onClicked: if (sheet.account.requestPairing(pairInput.text.trim(), deviceName.text.trim())) pairInput.clear()
                    }
                    Action {
                        visible: !sheet.account.authenticated && sheet.account.state === "pairing"
                        text: qsTr("Cancel pairing")
                        onClicked: sheet.account.signOut()
                    }
                    Title { Layout.fillWidth: true; visible: sheet.account.authenticated; text: qsTr("Shared profile") }
                    Image {
                        visible: sheet.account.authenticated && !!sheet.account.avatar
                        Layout.preferredHeight: 54
                        Layout.preferredWidth: 54
                        source: sheet.account.avatar || ""
                        sourceSize.width: 192
                        sourceSize.height: 192
                        fillMode: Image.PreserveAspectFit
                    }
                    Field { id: profileInput; Layout.fillWidth: true; visible: sheet.account.authenticated; maximumLength: 60; Accessible.name: qsTr("Account name") }
                    Action {
                        visible: sheet.account.authenticated
                        enabled: !sheet.account.busy && profileInput.text.trim().length > 0
                        text: qsTr("Save name")
                        onClicked: sheet.account.setProfile(profileInput.text.trim(), sheet.account.avatar || "")
                    }
                    Action {
                        visible: sheet.account.authenticated && String(preferences.profilePhoto).length > 0
                        enabled: !sheet.account.busy && profileInput.text.trim().length > 0
                        text: qsTr("Use my device profile photo")
                        onClicked: sheet.account.setProfile(profileInput.text.trim(), String(preferences.profilePhoto))
                    }
                    Action {
                        visible: sheet.account.authenticated && !!sheet.account.avatar
                        enabled: !sheet.account.busy
                        text: qsTr("Remove profile photo")
                        onClicked: sheet.account.setProfile(sheet.account.name, "")
                    }
                    Divider { visible: sheet.account.authenticated; Layout.fillWidth: true }
                    Action {
                        visible: sheet.account.authenticated
                        text: sheet.showId ? qsTr("Hide my contact ID") : qsTr("Show my contact ID")
                        onClicked: sheet.showId = !sheet.showId
                    }
                    Muted {
                        visible: sheet.account.authenticated && sheet.showId
                        Layout.fillWidth: true
                        text: qsTr("Share this ID only with people you want to contact you on this service. It is not a pairing code.")
                    }
                    Field {
                        id: myContactId
                        visible: sheet.account.authenticated && sheet.showId
                        Layout.fillWidth: true
                        readOnly: true
                        text: sheet.showId ? sheet.account.accountId || "" : ""
                        Accessible.name: qsTr("My account contact ID")
                    }
                    Action {
                        visible: sheet.account.authenticated && sheet.showId
                        text: qsTr("Copy contact ID")
                        onClicked: { myContactId.selectAll(); myContactId.copy(); myContactId.deselect() }
                    }
                    Action {
                        visible: sheet.account.authenticated
                        enabled: !sheet.account.busy
                        text: qsTr("Sign out here")
                        onClicked: { confirmAccess.deviceId = ""; confirmAccess.open() }
                    }
                }
            }

            ScrollView {
                id: devicesPage
                clip: true
                contentWidth: availableWidth
                ColumnLayout {
                    width: devicesPage.availableWidth
                    spacing: 7
                    Title { Layout.fillWidth: true; text: qsTr("Linked devices") }
                    Muted {
                        Layout.fillWidth: true
                        text: qsTr("Set where you receive files from other people. They send to you, not to a device. If the preferred computer is offline the service tries an available linked phone.")
                    }
                    ComboBox {
                        id: destination
                        objectName: "accountFileDestination"
                        Layout.fillWidth: true
                        enabled: !sheet.account.busy
                        textRole: "device_name"
                        valueRole: "device_id"
                        model: sheet.account.devices || []
                        currentIndex: (sheet.account.devices || []).findIndex(d => d.device_id === sheet.account.preferredDevice)
                        displayText: currentIndex < 0 ? qsTr("File destination: automatic") : qsTr("File destination: %1").arg(currentText)
                        Accessible.name: qsTr("Preferred incoming file device")
                        onActivated: sheet.account.setPreferredDevice(String(currentValue))
                    }
                    Action {
                        Layout.fillWidth: true
                        text: qsTr("My device transfers")
                        onClicked: {
                            sheet.resetSelection()
                            sheet.account.selectAccount(sheet.account.accountId)
                            sheet.page = 2
                        }
                    }
                    Repeater {
                        model: sheet.account.devices || []
                        delegate: ColumnLayout {
                            id: deviceRow
                            required property var modelData
                            Layout.fillWidth: true
                            spacing: 3
                            Caption {
                                Layout.fillWidth: true
                                text: deviceRow.modelData.device_name + (deviceRow.modelData.device_id === sheet.account.deviceId ? qsTr(" · This device") : "")
                                font.weight: Font.DemiBold
                            }
                            Muted {
                                Layout.fillWidth: true
                                text: sheet.deviceDescription(deviceRow.modelData)
                            }
                            RowLayout {
                                visible: deviceRow.modelData.device_id !== sheet.account.deviceId
                                Layout.fillWidth: true
                                Action {
                                    text: qsTr("Send a file")
                                    enabled: !sheet.account.busy && !sheet.outgoingFile && !sheet.pickingFile
                                    onClicked: {
                                        sheet.deviceTarget = deviceRow.modelData.device_id
                                        sheet.chooseFile(true, sheet.deviceTarget)
                                    }
                                }
                                Action {
                                    text: qsTr("Unlink")
                                    enabled: !sheet.account.busy
                                    onClicked: {
                                        confirmAccess.deviceId = deviceRow.modelData.device_id
                                        confirmAccess.displayName = deviceRow.modelData.device_name
                                        confirmAccess.open()
                                    }
                                }
                            }
                            Divider { Layout.fillWidth: true }
                        }
                    }
                    Muted {
                        visible: sheet.outgoingFile !== null && sheet.outgoingFile.device
                        Layout.fillWidth: true
                        text: sheet.outgoingFile ? qsTr("%1 → %2").arg(sheet.outgoingFile.payloads[0].name)
                            .arg(sheet.targetDevice ? sheet.targetDevice.device_name : qsTr("Linked device")) : ""
                    }
                    RowLayout {
                        visible: sheet.outgoingFile !== null && sheet.outgoingFile.device
                        Layout.fillWidth: true
                        Icon { glyph: "close"; Accessible.name: qsTr("Remove staged file"); onClicked: sheet.outgoingFile = null }
                        Icon { glyph: "send"; Accessible.name: qsTr("Send file to my device"); enabled: !sheet.account.busy; onClicked: sheet.sendFile() }
                    }
                    Title { Layout.fillWidth: true; text: qsTr("Link another device") }
                    Action {
                        objectName: "accountStartPairingButton"
                        visible: !sheet.account.pairCode
                        enabled: !sheet.account.busy
                        text: qsTr("Generate pairing code")
                        onClicked: sheet.account.startPairing()
                    }
                    Field {
                        objectName: "accountPairCodeDisplay"
                        visible: !!sheet.account.pairCode
                        Layout.fillWidth: true
                        readOnly: true
                        text: sheet.account.pairCode || ""
                        Accessible.name: qsTr("One-time pairing code")
                    }
                    Muted {
                        visible: !!sheet.account.pairCode
                        Layout.fillWidth: true
                        text: qsTr("Enter the code on the new device. Approve only a request you just started.")
                    }
                    Repeater {
                        model: sheet.account.pendingPairings || []
                        delegate: RowLayout {
                            id: pairing
                            required property var modelData
                            Layout.fillWidth: true
                            Caption { Layout.fillWidth: true; text: pairing.modelData.device_name + " · " + (pairing.modelData.version || qsTr("Unknown")) }
                            Action {
                                objectName: "accountApprovePairingButton"
                                text: qsTr("Approve")
                                enabled: !sheet.account.busy
                                onClicked: sheet.account.approvePairing(pairing.modelData.request_id)
                            }
                        }
                    }
                }
            }

            ColumnLayout {
                spacing: 6
                RowLayout {
                    Layout.fillWidth: true
                    Field {
                        id: contactInput
                        objectName: "accountContactIdInput"
                        Layout.fillWidth: true
                        maximumLength: 100
                        placeholderText: qsTr("Contact ID")
                        inputMethodHints: Qt.ImhNoPredictiveText
                    }
                    Action {
                        text: qsTr("Add contact")
                        enabled: !sheet.account.busy && contactInput.text.trim().length > 0
                        onClicked: if (sheet.account.lookup(contactInput.text.trim())) contactInput.clear()
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 4
                    Icon {
                        glyph: sheet.selectingContacts ? "close" : "menu"
                        Accessible.name: sheet.selectingContacts ? qsTr("End selection") : qsTr("Select conversations")
                        onClicked: {
                            sheet.selectingContacts = !sheet.selectingContacts
                            sheet.selectedContacts = []
                        }
                    }
                    Action { visible: sheet.selectingContacts; enabled: sheet.selectedContacts.length > 0; text: qsTr("Pin"); onClicked: sheet.saveContactPins(true) }
                    Action { visible: sheet.selectingContacts; enabled: sheet.selectedContacts.length > 0; text: qsTr("Unpin"); onClicked: sheet.saveContactPins(false) }
                    Action { visible: sheet.selectingContacts; enabled: sheet.selectedContacts.length === 1; text: "↑"; Accessible.name: qsTr("Move selected pin up"); onClicked: sheet.moveContactPin(-1) }
                    Action { visible: sheet.selectingContacts; enabled: sheet.selectedContacts.length === 1; text: "↓"; Accessible.name: qsTr("Move selected pin down"); onClicked: sheet.moveContactPin(1) }
                    Item { Layout.fillWidth: true }
                }
                ListView {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    spacing: 2
                    model: sheet.sortedContacts
                    ScrollBar.vertical: ScrollBar {}
                    delegate: Action {
                        id: contactRow
                        required property var modelData
                        width: ListView.view.width
                        readonly property string chatKey: "account:" + modelData.account_id
                        readonly property bool chosen: sheet.selectedContacts.indexOf(chatKey) >= 0
                        readonly property bool pinned: preferences.conversationPins.indexOf(chatKey) >= 0
                        base: chosen ? sheet.app.tone : sheet.app.raised
                        Accessible.name: modelData.name + (modelData.unread ? ", " + qsTr("%1 unread").arg(modelData.unread) : "")
                        onClicked: {
                            if (sheet.selectingContacts) sheet.chooseContact(chatKey)
                            else {
                                sheet.resetSelection()
                                sheet.account.selectAccount(modelData.account_id)
                            }
                        }
                        contentItem: RowLayout {
                            spacing: 8
                            Caption { visible: sheet.selectingContacts; text: contactRow.chosen ? "☑" : "☐"; color: sheet.app.accent }
                            Image {
                                Layout.preferredWidth: 27
                                Layout.preferredHeight: 27
                                source: contactRow.modelData.avatar || ""
                                sourceSize.width: 192
                                sourceSize.height: 192
                                visible: status === Image.Ready
                                fillMode: Image.PreserveAspectFit
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 1
                                Caption {
                                    Layout.fillWidth: true
                                    text: contactRow.modelData.name
                                    maximumLineCount: 1
                                    elide: Text.ElideRight
                                }
                                Muted {
                                    Layout.fillWidth: true
                                    text: sheet.app.previewChat(contactRow.modelData)
                                    visible: text.length > 0
                                    maximumLineCount: 1
                                    elide: Text.ElideRight
                                }
                            }
                            Muted { visible: contactRow.pinned; text: "◆"; color: sheet.app.accent; Accessible.ignored: true }
                            Rectangle {
                                visible: contactRow.modelData.unread > 0
                                Layout.preferredHeight: 19
                                Layout.preferredWidth: Math.max(19, unreadBadge.implicitWidth + 8)
                                radius: height / 2
                                color: sheet.app.accent
                                Caption {
                                    id: unreadBadge
                                    anchors.centerIn: parent
                                    color: sheet.app.accentInk
                                    font.pixelSize: 11
                                    text: contactRow.modelData.unread > 99 ? "99+" : String(contactRow.modelData.unread || 0)
                                    Accessible.ignored: true
                                }
                            }
                        }
                    }
                }
            }

            ColumnLayout {
                spacing: 4
                Muted {
                    visible: sheet.ownConversation
                    Layout.fillWidth: true
                    text: qsTr("Files sent between your linked devices appear here. Choose a device from My devices to start a transfer.")
                }
                ListView {
                    id: timeline
                    objectName: "accountChatMessages"
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    spacing: 3
                    model: sheet.account.messages || []
                    property bool keepEnd: true
                    onMovementEnded: keepEnd = atYEnd
                    onCountChanged: if (keepEnd) Qt.callLater(positionViewAtEnd)
                    ScrollBar.vertical: ScrollBar {}
                    delegate: Item {
                        id: message
                        required property var modelData
                        width: ListView.view.width
                        height: bubble.height
                        readonly property bool outgoing: modelData.direction ? modelData.direction === "outgoing" : modelData.from_account === sheet.account.accountId
                        readonly property string currentStatus: modelData.status || ""
                        readonly property bool attachMessage: modelData.kind === "file" || modelData.kind === "voice"
                        Rectangle {
                            id: bubble
                            anchors.right: message.outgoing ? parent.right : undefined
                            anchors.left: message.outgoing ? undefined : parent.left
                            width: Math.min(message.width, Math.max(110, rows.implicitWidth + 18))
                            height: rows.implicitHeight + 10
                            color: message.outgoing ? sheet.app.tone : sheet.app.raised
                            radius: 11
                            ColumnLayout {
                                id: rows
                                anchors.fill: parent
                                anchors.margins: 5
                                spacing: 1
                                Caption {
                                    Layout.fillWidth: true
                                    text: message.attachMessage ? message.modelData.filename || qsTr("Attachment") : message.modelData.text || ""
                                }
                                Muted {
                                    Layout.fillWidth: true
                                    text: [sheet.formatBytes(message.modelData.size), sheet.displayTime(message.modelData.created_at), message.outgoing ? sheet.messageStatus(message.currentStatus) : ""].filter(Boolean).join(" · ")
                                }
                                RowLayout {
                                    Layout.fillWidth: true
                                    visible: (message.attachMessage && !message.outgoing)
                                        || (message.outgoing && (message.currentStatus === "failed" || message.currentStatus === "timeout"))
                                    Action {
                                        visible: message.attachMessage && !message.outgoing
                                        text: message.modelData.kind === "voice" ? qsTr("Play") : qsTr("Open")
                                        onClicked: {
                                            const payload = sheet.account.receivedPayload(message.modelData.id)
                                            if (!payload.kind) sheet.notice = qsTr("This attachment is not available yet.")
                                            else if (payload.kind === "voice") attachments.togglePlayback(payload, "account-" + message.modelData.id)
                                            else attachments.openInViewer(payload)
                                        }
                                    }
                                    Action {
                                        visible: message.attachMessage && !message.outgoing
                                        text: qsTr("Save as")
                                        onClicked: {
                                            const payload = sheet.account.receivedPayload(message.modelData.id)
                                            if (!payload.kind) { sheet.notice = qsTr("This attachment is not available yet."); return }
                                            sheet.app.saveAttachment(payload)
                                        }
                                    }
                                    Action {
                                        visible: message.outgoing && (message.currentStatus === "failed" || message.currentStatus === "timeout")
                                        text: qsTr("Retry")
                                        enabled: !sheet.account.busy
                                        onClicked: sheet.account.retry(message.modelData.id)
                                    }
                                }
                            }
                        }
                    }
                }
                ListView {
                    clip: true
                    visible: !!sheet.outgoingFile && !sheet.outgoingFile.device
                    Layout.fillWidth: true
                    Layout.preferredHeight: Math.min(count, 3) * 44
                    model: sheet.outgoingFile && !sheet.outgoingFile.device ? sheet.outgoingFile.payloads : []
                    delegate: RowLayout {
                        id: stagedRow
                        required property int index
                        required property var modelData
                        width: ListView.view.width
                        height: 44
                        Muted {
                            Layout.fillWidth: true
                            maximumLineCount: 1
                            elide: Text.ElideRight
                            text: stagedRow.modelData.name + " · " + sheet.formatBytes(stagedRow.modelData.size)
                        }
                        Icon { glyph: "close"; Accessible.name: qsTr("Remove staged file"); onClicked: sheet.removeStaged(stagedRow.index) }
                    }
                }
                VoiceNoteControls {
                    visible: sheet.haveVoice
                    Layout.fillWidth: true
                    app: sheet.app
                    note: sheet.haveVoice ? attachments.voiceDraft : null
                    playbackId: "account-voice-draft"
                    onMenuRequested: voiceDraftMenu.popup()
                }
                Menu {
                    id: voiceDraftMenu
                    MenuItem { text: qsTr("Discard voice draft"); onTriggered: sheet.cancelVoice() }
                }
                Muted {
                    visible: sheet.ownsVoice && (attachments.recording || attachments.statusText.length > 0)
                    Layout.fillWidth: true
                    text: attachments.recording ? qsTr("Recording · %1 s").arg(attachments.recordingSeconds) : attachments.statusText
                }
                RowLayout {
                    visible: !sheet.ownConversation
                    Layout.fillWidth: true
                    spacing: 2
                    Field {
                        id: composer
                        objectName: "accountMessageInput"
                        Layout.fillWidth: true
                        enabled: !sheet.ownsVoice && !sheet.outgoingFile
                        placeholderText: qsTr("Message")
                        maximumLength: 4000
                        onAccepted: if (preferences.sendOnEnter) sheet.submit()
                    }
                    Icon {
                        glyph: "clip"
                        enabled: !sheet.account.busy && !sheet.ownsVoice && !sheet.outgoingFile && !sheet.pickingFile
                        Accessible.name: qsTr("Attach a file")
                        onClicked: sheet.chooseFile(false, sheet.account.selectedAccount)
                    }
                    Icon {
                        glyph: sheet.ownsVoice ? "stop" : "mic"
                        visible: !sheet.haveVoice
                        enabled: !sheet.autoSendVoice && (sheet.ownsVoice
                                 || (!sheet.outgoingFile && !sheet.pickingFile && !attachments.fileStageBlockedByAudio() && !attachments.voiceDraft.kind))
                        Accessible.name: sheet.ownsVoice ? qsTr("Stop recording") : qsTr("Record voice note")
                        onClicked: {
                            if (sheet.ownsVoice) {
                                if (attachments.recording) attachments.stopRecording()
                                else sheet.cancelVoice()
                            } else {
                                sheet.ownsVoice = true
                                sheet.voiceTarget = sheet.account.selectedAccount
                                attachments.startRecording()
                            }
                        }
                    }
                    DiscardVoice { visible: sheet.haveVoice }
                    Icon {
                        objectName: "accountSendButton"
                        glyph: "send"
                        enabled: sheet.canSend && !sheet.autoSendVoice
                        Accessible.name: qsTr("Send")
                        onClicked: sheet.submit()
                    }
                }
            }
        }
    }
}
