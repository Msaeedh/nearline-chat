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
    property Item desktopDock
    readonly property bool docked: !!desktopDock && inChat
    readonly property alias toastViewport: timeline
    parent: docked ? desktopDock : Overlay.overlay
    x: docked ? 0 : (app.width - width) / 2
    y: docked ? 0 : Math.max(0, (app.height - (app.keyboardLift || 0) - height) / 2)
    width: docked ? desktopDock.width : Math.min(720, Math.max(292, app.width - 18))
    height: docked ? desktopDock.height : Math.min(790, Math.max(240, app.height - 24 - (app.keyboardLift || 0)))
    padding: width < 400 ? 8 : 13
    modal: !docked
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
    property bool savedFromContacts: false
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
    readonly property string draftKey: opened && inChat ? "account:" + account.selectedAccount : ""
    property bool loadingDraft: false
    property string pendingLinkedComposeKey: ""
    Timer {
        id: linkedComposeDeadline
        interval: 1200
        onTriggered: {
            const destination = sheet.pendingLinkedComposeKey
            sheet.pendingLinkedComposeKey = ""
            if (destination.length && destination === sheet.draftKey)
                sheet.notice = qsTr("Finish composing with your keyboard, then tap Send again.")
        }
    }
    function finishPendingLinkedCompose() {
        if (!pendingLinkedComposeKey.length || composer.preeditText.length) return
        const destination = pendingLinkedComposeKey
        pendingLinkedComposeKey = ""
        linkedComposeDeadline.stop()
        if (destination === draftKey) submit()
    }
    onDraftKeyChanged: {
        pendingLinkedComposeKey = ""
        linkedComposeDeadline.stop()
        if (!composer) return
        loadingDraft = true
        composer.text = draftKey.length ? app.chatState(draftKey).draft || "" : ""
        loadingDraft = false
        app.enterConversationState(draftKey)
    }
    readonly property var timelineRows: (account.messages || []).map(row => Object.assign({}, row, {
        messageId: row.direction + ":" + row.id,
        homeUnread: row.direction === "incoming" && !row.read
    }))
    property bool ownsVoice: false
    property bool autoSendVoice: false
    property string voiceTarget: ""
    property string notice: ""
    onNoticeChanged: if (notice.length) noticeExpiry.restart(); else noticeExpiry.stop()
    Timer { id: noticeExpiry; interval: 6000; onTriggered: notice = "" }
    property string linkedQuoteContext: ""
    property var linkedQuoteMessage: null
    readonly property var activeLinkedQuote: linkedQuoteContext === account.selectedAccount ? linkedQuoteMessage : null
    function chooseLinkedQuote(row) {
        if (!inChat || !row.id) return
        linkedQuoteContext = account.selectedAccount
        linkedQuoteMessage = row
        composer.forceActiveFocus()
    }
    function clearLinkedQuote() {
        linkedQuoteContext = ""
        linkedQuoteMessage = null
    }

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
        (outgoingFile || haveVoice || (ownsVoice && attachments.recording) || composer.text.trim().length > 0 || composer.preeditText.length > 0)

    readonly property var localDeviceMatches: (lanMesh.peers || []).filter(peer =>
        peer.online && peer.canPairNearby && peer.verifiedPairingName === lanMesh.displayName)
    function openLocalDevices() { page = 4; open() }
    function openMyDevices() { if (account.authenticated) { page = 1; open() } else openLocalDevices() }
    function openContacts() { page = account.authenticated ? 2 : 0; open() }
    function openNearbyPairing() {
        openMyDevices()
        if (account.authenticated) {
            pairNearby.candidate = null
            pairNearby.pinText = ""
            pairNearby.open()
        }
    }
    function openSavedMessages() {
        savedFromContacts = page === 2
        resetSelection()
        account.selectAccount(account.accountId)
        page = 2
    }
    readonly property bool shouldShowNearbyInvitation: app.handheld && app.active
        && (account.nearbyPairingState === "invited" || account.nearbyPairingState === "display-code")
    onShouldShowNearbyInvitationChanged: if (shouldShowNearbyInvitation && !pairNearby.opened) pairNearby.open()

    function cancelVoice() {
        autoSendVoice = false
        voiceDeadline.stop()
        if (ownsVoice && attachments.fileStageBlockedByAudio()) attachments.cancelRecording()
        if (ownsVoice) attachments.clearVoiceDraft()
        ownsVoice = false
        voiceTarget = ""
    }
    function resetSelection() {
        clearLinkedQuote()
        cancelVoice()
        outgoingFile = null
        deviceTarget = ""
        pickDestination = ""
        pickingFile = false
        selectingContacts = false
        selectedContacts = []
        Qt.inputMethod.hide()
    }
    function goContacts() {
        const devices = ownConversation
        resetSelection()
        account.selectAccount("")
        page = devices && !savedFromContacts ? 1 : 2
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
    function stageIncomingText(target, plain) {
        if (!account.authenticated || !plain.length
                || !(account.contacts || []).some(contact => contact.account_id === target))
            return false
        if (composer.text.length) {
            notice = qsTr("Finish your current linked-chat draft first.")
            return false
        }
        if (!account.selectAccount(target)) return false
        page = 2
        if (!opened) open()
        if (composer.text.length) {
            notice = qsTr("This chat has a draft. Send or clear it first.")
            return false
        }
        composer.text = plain
        return true
    }

    function pasteComposerPhoto() {
        const payload = attachments.prepareClipboardPhoto(maxFile)
        if (!payload.kind && !payload.clipboardImage) return false
        if (!payload.kind) notice = qsTr("Nearline could not read this clipboard image. Try attaching it as a file.")
        else if (!inChat || pickingFile || outgoingFile || ownsVoice || attachments.fileStageBlockedByAudio())
            notice = qsTr("Send or discard the current attachment first.")
        else {
            outgoingFile = { payloads: [payload], id: account.selectedAccount, device: false }
            notice = ""
        }
        return true
    }
    function stageIncomingFiles(target, urls) {
        if (!account.authenticated || !urls.length || urls.length > 10
                || !(account.contacts || []).some(contact => contact.account_id === target))
            return false
        // Check before switching to avoid displaying an empty attachment draft.
        const payloads = []
        for (const url of urls) {
            const payload = attachments.prepareFileWithLimit(url, maxFile)
            if (!payload.kind) {
                notice = qsTr("Choose readable files up to 4 MiB each.")
                return false
            }
            payloads.push(payload)
        }
        if (!account.selectAccount(target)) return false
        page = 2
        if (!opened) open()
        outgoingFile = {payloads: payloads, id: target, device: false}
        return true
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
    function sendFile(confirmed) {
        const pending = outgoingFile
        if (!pending || account.busy) return
        if (pending.payloads.length > 1 && confirmed !== true) {
            accountBatchReview.present(pending.payloads, pending.id)
            return
        }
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
        } else {
            if (composer.preeditText.length) {
                pendingLinkedComposeKey = draftKey
                linkedComposeDeadline.restart()
                Qt.inputMethod.commit()
                if (!composer.preeditText.length) Qt.callLater(sheet.finishPendingLinkedCompose)
                return
            }
            if (pendingLinkedComposeKey.length) {
                finishPendingLinkedCompose()
                return
            }
            const text = composer.text.trim()
            if (!text.length) return
            const sentDraftKey = draftKey
            const sent = activeLinkedQuote
                ? account.sendReply(account.selectedAccount, text, activeLinkedQuote.id)
                : account.sendText(account.selectedAccount, text)
            if (sent) {
                loadingDraft = true
                linkedEditing.clearSent()
                if (sentDraftKey.length) preferences.saveConversationDraft(sentDraftKey, "")
                loadingDraft = false
                clearLinkedQuote()
            }
        }
    }

    onAboutToShow: {
        if (!account.authenticated && page !== 4) page = 0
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
        id: voiceDeadline
        interval: 6000
        onTriggered: sheet.autoSendVoice = false
    }
    AttachmentBatchReview {
        id: accountBatchReview
        app: sheet.app
        onConfirmed: draft => {
            if (sheet.visible && sheet.outgoingFile && draft.owner === sheet.outgoingFile.id) sheet.sendFile(true)
        }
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
            header: Action {
                width: ListView.view.width
                text: sheet.app.chatState(sheet.draftKey).muted ? qsTr("Unmute notifications") : qsTr("Mute notifications")
                enabled: sheet.draftKey.length > 0
                onClicked: sheet.app.toggleMute(sheet.draftKey)
            }
            model: (sheet.account.contactDetails || {}).devices || []
            spacing: 6
            ScrollBar.vertical: ScrollBar { LayoutMirroring.enabled: false; anchors.right: parent.right }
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
                : sheet.app.handheld
                    ? qsTr("Sign out and unlink this device? Other linked devices will stay signed in. To sign in again you need another linked device.")
                    : qsTr("Sign out of this computer? To sign in again you need another linked device.")
            color: sheet.app.ink
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
        }
        background: Rectangle { radius: 13; color: sheet.app.raised; border.color: sheet.app.divider }
        onAccepted: {
            if (deviceId.length) sheet.account.revokeDevice(deviceId)
            else if (sheet.app.handheld) sheet.account.signOutCurrentDevice()
            else sheet.account.signOut()
        }
    }

    Dialog {
        id: pairNearby
        objectName: "nearbyAccountPairing"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(480, sheet.app.width - 22)
        height: Math.min(530, sheet.app.height - 30 - (sheet.app.keyboardLift || 0))
        modal: true
        focus: true
        closePolicy: Popup.NoAutoClose
        title: qsTr("Link a Nearby device")
        property var candidate: null
        property alias pinText: enteredPin.text
        readonly property string stage: sheet.account.nearbyPairingState || ""
        readonly property var phones: (lanMesh.peers || []).filter(p => p.online && p.canPairNearby && p.deviceType === "mobile")
        onClosed: { pinText = ""; candidate = null }
        onStageChanged: if (!stage) { pinText = ""; candidate = null }
        background: Rectangle { radius: 13; color: sheet.app.sidebar; border.color: sheet.app.divider }
        contentItem: ScrollView {
            id: pairScroll
            clip: true
            contentWidth: availableWidth
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
            ColumnLayout {
                width: pairScroll.availableWidth
                spacing: 8
                Muted {
                    visible: !sheet.app.handheld && !pairNearby.stage && !pairNearby.candidate
                    Layout.fillWidth: true
                    text: qsTr("Choose your phone. Open Nearline on it and use the exact same profile name on both devices.")
                }
                Muted {
                    visible: !sheet.app.handheld && !pairNearby.stage && !pairNearby.candidate && !pairNearby.phones.length
                    Layout.fillWidth: true
                    text: qsTr("No compatible, securely reachable phone found.")
                }
                Repeater {
                    model: !sheet.app.handheld && !pairNearby.stage && !pairNearby.candidate ? pairNearby.phones : []
                    delegate: Action {
                        required property var modelData
                        Layout.fillWidth: true
                        text: [modelData.verifiedPairingName, qsTr("Phone"), modelData.appVersion, modelData.lanAddress].filter(Boolean).join(" · ")
                        onClicked: pairNearby.candidate = modelData
                    }
                }
                Caption {
                    visible: !!pairNearby.candidate && !pairNearby.stage
                    Layout.fillWidth: true
                    text: qsTr("Are you sure you want to add this phone to this computer's account?")
                }
                Muted {
                    visible: !!pairNearby.candidate && !pairNearby.stage
                    Layout.fillWidth: true
                    text: pairNearby.candidate ? [pairNearby.candidate.verifiedPairingName, pairNearby.candidate.appVersion, pairNearby.candidate.lanAddress].filter(Boolean).join(" · ") : ""
                }
                Muted {
                    visible: !!pairNearby.candidate && !pairNearby.stage && (pairNearby.candidate.verifiedPairingName !== lanMesh.displayName || sheet.account.name !== lanMesh.displayName)
                    Layout.fillWidth: true
                    text: qsTr("Names do not match. Make the Nearby display names and the computer's account name identical, then reopen pairing.")
                }
                Action {
                    visible: !!pairNearby.candidate && !pairNearby.stage
                    enabled: visible && !sheet.account.busy && pairNearby.candidate.verifiedPairingName === lanMesh.displayName && sheet.account.name === lanMesh.displayName
                    text: qsTr("Yes, add this phone")
                    onClicked: sheet.account.startNearbyPairing(pairNearby.candidate.id)
                }
                Muted {
                    visible: pairNearby.stage === "starting" || pairNearby.stage === "sending" || pairNearby.stage === "registering"
                    Layout.fillWidth: true
                    text: qsTr("Preparing a secure pairing request…")
                }
                Caption {
                    visible: pairNearby.stage === "invited"
                    Layout.fillWidth: true
                    text: qsTr("Is this your computer?")
                }
                Muted {
                    visible: pairNearby.stage === "invited"
                    Layout.fillWidth: true
                    text: qsTr("Join the account from %1 (%2) on %3. Continue only if you recognize that computer and trust this HTTPS account server.")
                        .arg(sheet.account.nearbyPairingInfo.name || "").arg(sheet.account.nearbyPairingInfo.address || "")
                        .arg(sheet.account.nearbyPairingInfo.service || "")
                }
                Muted {
                    visible: pairNearby.stage === "invited" && !!sheet.account.nearbyPairingInfo.serviceConflict
                    Layout.fillWidth: true
                    text: qsTr("This phone uses a different account server. Change it in account settings yourself, then ask for another invitation.")
                }
                Action {
                    visible: pairNearby.stage === "invited"
                    enabled: !sheet.account.busy && !sheet.account.nearbyPairingInfo.serviceConflict
                    text: qsTr("Accept and show code")
                    onClicked: sheet.account.acceptNearbyPairing()
                }
                Caption {
                    visible: pairNearby.stage === "display-code"
                    Layout.fillWidth: true
                    text: qsTr("Enter this six-digit code only on your computer.")
                }
                Field {
                    visible: pairNearby.stage === "display-code"
                    Layout.fillWidth: true
                    readOnly: true
                    selectByMouse: false
                    font.pixelSize: 24
                    text: sheet.account.nearbyPairingCode || ""
                    Accessible.name: qsTr("Nearby pairing verification code")
                }
                Muted {
                    visible: pairNearby.stage === "awaiting-code"
                    Layout.fillWidth: true
                    text: qsTr("Accept the invitation on the phone first. The code is shown there and expires shortly.")
                }
                Field {
                    id: enteredPin
                    visible: pairNearby.stage === "awaiting-code"
                    Layout.fillWidth: true
                    maximumLength: 6
                    validator: RegularExpressionValidator { regularExpression: /[0-9]{0,6}/ }
                    inputMethodHints: Qt.ImhDigitsOnly | Qt.ImhSensitiveData | Qt.ImhNoPredictiveText
                    placeholderText: qsTr("Six-digit code")
                    onAccepted: if (text.length === 6) sheet.account.verifyNearbyPairing(text)
                }
                Action {
                    visible: pairNearby.stage === "awaiting-code"
                    enabled: !sheet.account.busy && enteredPin.text.length === 6
                    text: qsTr("Verify and link")
                    onClicked: sheet.account.verifyNearbyPairing(enteredPin.text)
                }
                Muted {
                    Layout.fillWidth: true
                    visible: !!sheet.account.statusText
                    text: sheet.account.statusText || ""
                }
                Action {
                    Layout.alignment: Qt.AlignRight
                    enabled: !sheet.account.busy
                    text: pairNearby.stage ? qsTr("Cancel pairing") : qsTr("Done")
                    onClicked: { sheet.account.cancelNearbyPairing(); pairNearby.close() }
                }
            }
        }
    }

    background: Rectangle {
        color: sheet.app.sidebar
        border.color: sheet.app.divider
        radius: sheet.docked ? 0 : 16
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

    ReactionPicker {
        id: accountMessageMenu
        app: sheet.app
        contextKey: sheet.inChat ? "account:" + sheet.account.selectedAccount : ""
        messages: (sheet.account.messages || []).map(row => Object.assign({}, row, {
            outgoing: row.direction === "outgoing", delivery: row.status === "seen" ? "read" : row.status
        }))
        messageSelection: linkedSelection
        reactionAvailable: false
        blockedReason: ""
        submitReaction: () => false
        copyText: text => notices.copyText(text)
        replyToMessage: sheet.account.accountReplySupported && typeof sheet.account.sendReply === "function"
            ? row => sheet.chooseLinkedQuote(row) : null
        openWithAttachment: sheet.app.nativeFileChooser ? (row => {
            const payload = sheet.account.receivedPayload(row.id)
            if (payload.kind) attachments.openWith(payload)
            else sheet.notice = qsTr("This attachment is not available yet.")
        }) : null
        forwardSenderName: row => row.direction === "outgoing" ? sheet.account.name
            : sheet.contact ? sheet.contact.name : sheet.ownConversation ? sheet.account.name : ""
        forwardMessage: (row, sender) => {
            const media = row.kind === "file" || row.kind === "voice"
            const payload = media ? sheet.account.receivedPayload(row.id) : row
            if (media && !payload.kind) sheet.notice = qsTr("This attachment is not available yet.")
            else sheet.app.openForwardChooser(payload, sender)
        }
        saveAttachment: row => {
            const payload = sheet.account.receivedPayload(row.id)
            if (payload.kind) sheet.app.saveAttachment(payload)
            else sheet.notice = qsTr("This attachment is not available yet.")
        }
        quickSaveLabel: row => attachments.quickSaveLabel(row)
        quickSaveAttachment: row => {
            const payload = sheet.account.receivedPayload(row.id)
            if (payload.kind) attachments.quickSave(payload)
            else sheet.notice = qsTr("This attachment is not available yet.")
        }
        setPinned: (id, value) => sheet.account.setMessagePinnedHere(id, value)
        deleteHere: id => sheet.account.hideMessageHere(id)
        editForEveryone: sheet.account.messageMutationSupported ? (id, text) => sheet.account.editMessageForEveryone(id, text) : null
        deleteForEveryone: sheet.account.messageMutationSupported ? id => sheet.account.deleteMessageForEveryone(id) : null
    }
    ConversationBrowser {
        id: accountPins
        app: sheet.app
        mode: "pins"
        rows: (sheet.account.messages || []).filter(row => row.pinnedLocal)
        unpinLocal: row => sheet.account.setMessagePinnedHere(row.id, false)
        onChosen: row => sheet.app.jumpConversationMessage(timeline, linkedHistoryScroll.displayedRows, row.id, true)
    }
    ConversationBrowser {
        id: accountSearch
        objectName: "linkedConversationSearch"
        app: sheet.app
        rows: sheet.account.messages || []
        onChosen: row => sheet.app.jumpConversationMessage(timeline, sheet.account.messages, row.id)
    }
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
                text: sheet.inChat ? (sheet.ownConversation ? qsTr("Saved messages") : sheet.contact.name) : qsTr("Nearline account")
            }
            Icon {
                glyph: "menu"
                visible: sheet.inChat && !sheet.ownConversation
                Accessible.name: qsTr("Contact devices")
                onClicked: contactDetails.open()
            }
            Icon {
                objectName: "accountSearchMessages"
                visible: sheet.inChat
                glyph: "menu"
                Accessible.name: qsTr("Search in chat")
                ToolTip.visible: hovered
                ToolTip.text: Accessible.name
                onClicked: accountSearch.open()
            }
            Icon {
                objectName: "accountPinnedMessages"
                visible: sheet.inChat
                glyph: "menu"
                Accessible.name: qsTr("Pinned messages")
                ToolTip.visible: hovered
                ToolTip.text: Accessible.name
                onClicked: accountPins.open()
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
                model: [qsTr("Online sync"), qsTr("My devices"), qsTr("Contacts")]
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
                    Title { Layout.fillWidth: true; text: qsTr("Optional online sync") }
                    Muted {
                        Layout.fillWidth: true
                        text: qsTr("Use a trusted HTTPS service only if you want to sync linked chats across networks. Nearby chats, local Rooms, and local file transfer do not need an account.")
                    }
                    Action {
                        text: qsTr("Send to a nearby device instead")
                        onClicked: sheet.openLocalDevices()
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
                    Action {
                        visible: sheet.account.state === "revoked"
                        enabled: !sheet.account.busy
                        text: qsTr("Clear this device's old sign-in")
                        onClicked: sheet.account.signOut()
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
                    Action {
                        Layout.fillWidth: true
                        text: qsTr("Send to a nearby device instead")
                        onClicked: sheet.openLocalDevices()
                    }
                    Muted {
                        Layout.fillWidth: true
                        text: qsTr("Set where you receive files from other people. They send to you, not to a device. If the preferred computer is offline the service tries an available linked phone.")
                    }
                    NLComboBox {
                        theme: sheet.app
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
                        text: qsTr("Saved messages")
                        onClicked: sheet.openSavedMessages()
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
                        visible: !sheet.app.handheld
                        enabled: !sheet.account.busy
                        text: qsTr("Add a Nearby device")
                        onClicked: sheet.openNearbyPairing()
                    }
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
                Action {
                    Layout.fillWidth: true
                    text: qsTr("Saved messages")
                    onClicked: sheet.openSavedMessages()
                }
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
                Flow {
                    Layout.fillWidth: true
                    visible: sheet.selectingContacts
                    spacing: 4
                    Action { text: qsTr("Select all"); onClicked: sheet.selectedContacts = sheet.sortedContacts.map(peer => "account:" + peer.account_id) }
                    Action { text: qsTr("Mark as read"); enabled: sheet.selectedContacts.length > 0; onClicked: { sheet.app.markChatsRead(sheet.selectedContacts); sheet.selectedContacts = [] } }
                    Action { text: qsTr("Mark as unread"); enabled: sheet.selectedContacts.length > 0; onClicked: { for (const key of sheet.selectedContacts) sheet.app.flagUnread(key); sheet.selectedContacts = [] } }
                }
                ListView {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    spacing: 2
                    model: sheet.sortedContacts
                    ScrollBar.vertical: ScrollBar { LayoutMirroring.enabled: false; anchors.right: parent.right }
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
                        TapHandler { acceptedButtons: Qt.RightButton; onTapped: linkedContactMenu.popup() }
                        Menu {
                            id: linkedContactMenu
                            MenuItem { text: qsTr("Mark as read"); onTriggered: sheet.app.markChatsRead([contactRow.chatKey]) }
                            MenuItem { text: qsTr("Mark as unread"); onTriggered: sheet.app.flagUnread(contactRow.chatKey) }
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
                                    text: sheet.app.previewConversation(contactRow.modelData, contactRow.chatKey)
                                    visible: text.length > 0
                                    maximumLineCount: 1
                                    elide: Text.ElideRight
                                }
                            }
                            Muted { visible: !!sheet.app.chatState(contactRow.chatKey).unread; text: "●"; color: sheet.app.accent; Accessible.name: qsTr("Marked unread") }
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
                    text: qsTr("Save notes, links, or files to this account. To send a file only to a particular device, choose that device under My devices.")
                }
                MessageSelectionBar {
                    id: linkedSelection
                    Layout.fillWidth: true
                    app: sheet.app
                    conversation: sheet.opened && sheet.inChat ? sheet.draftKey : ""
                    rows: accountMessageMenu.messages
                    deleteHere: id => sheet.account.hideMessageHere(id)
                    deleteEveryone: sheet.account.messageMutationSupported ? id => sheet.account.deleteMessageForEveryone(id) : null
                    asynchronous: true
                    Connections {
                        target: sheet.account
                        function onMessageDeleteFinished(id, ok) { linkedSelection.complete(id, ok) }
                    }
                }
                Item {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    ChatHistoryScroll {
                        id: linkedHistoryScroll
                        history: timeline
                        conversation: sheet.draftKey
                        rows: sheet.timelineRows
                        foreground: sheet.app.active && Qt.application.state === Qt.ApplicationActive
                        base: sheet.app.raised
                        ink: sheet.app.accent
                        stroke: sheet.app.divider
                        focusColor: sheet.app.accent
                        onClicked: linkedAutoscroll.stop()
                        onReadBatch: (targetConversation, ids) => {
                            if (targetConversation === sheet.draftKey && sheet.inChat)
                                sheet.account.markVisibleRead(sheet.account.selectedAccount, ids)
                        }
                    }
                    ChatAutoscroll {
                        id: linkedAutoscroll
                        history: timeline
                        conversation: linkedHistoryScroll.displayedConversation
                        windowActive: sheet.opened && sheet.inChat && sheet.app.active
                        accent: sheet.app.accent
                        surface: sheet.app.sidebar
                    }
                    ListView {
                    id: timeline
                    readonly property var historyNavigation: linkedHistoryScroll
                    objectName: "accountChatMessages"
                    anchors.fill: parent
                    clip: true
                    spacing: 3
                    bottomMargin: 42
                    boundsBehavior: Flickable.StopAtBounds
                    opacity: linkedHistoryScroll.canShowTimeline ? 1 : 0
                    model: linkedHistoryScroll.historyModel
                    ScrollBar.vertical: ScrollBar { LayoutMirroring.enabled: false; anchors.right: parent.right }
                    delegate: Item {
                        id: message
                        required property var messageRowData
                        readonly property var modelData: messageRowData
                        width: ListView.view.width
                        height: bubble.height + linkedDivider.height
                        UnreadDivider {
                            id: linkedDivider
                            width: parent.width
                            ink: sheet.app.accent
                            visible: linkedHistoryScroll.unreadBoundary.length > 0
                                && linkedHistoryScroll.unreadBoundary === message.modelData.messageId
                        }
                        ChatReadTracker {
                            viewport: timeline
                            row: message
                            messageId: message.modelData.messageId || ""
                            leadingInset: linkedDivider.height
                            eligible: sheet.opened && sheet.inChat && sheet.app.active && !message.outgoing
                                && !message.modelData.read && !linkedFiles.opened && !contactDetails.opened
                                && !confirmAccess.opened && !linkedSelection.confirming && linkedHistoryScroll.canTrackRead
                            onViewed: linkedHistoryScroll.reportViewed(message.modelData.id)
                        }
                        readonly property bool outgoing: modelData.direction ? modelData.direction === "outgoing" : modelData.from_account === sheet.account.accountId
                        readonly property string currentStatus: modelData.status || ""
                        readonly property bool attachMessage: modelData.kind === "file" || modelData.kind === "voice"
                        Rectangle {
                            id: bubble
                            anchors.top: linkedDivider.bottom
                            anchors.right: message.outgoing ? parent.right : undefined
                            anchors.left: message.outgoing ? undefined : parent.left
                            width: Math.min(message.width, Math.max(110, rows.implicitWidth + 18))
                            height: rows.implicitHeight + 10
                            color: message.outgoing ? sheet.app.tone : sheet.app.raised
                            radius: 11
                            Rectangle {
                                anchors.fill: parent
                                visible: linkedHistoryScroll.highlightedMessageId === message.modelData.id
                                z: 3
                                radius: bubble.radius
                                color: Qt.rgba(sheet.app.accent.r, sheet.app.accent.g, sheet.app.accent.b, 0.18)
                                border.width: 2
                                border.color: sheet.app.accent
                            }
                            MessageMenuTrigger {
                                anchors.fill: parent
                                z: 2
                                messageId: message.modelData.id
                                selection: linkedSelection
                                focusColor: sheet.app.accent
                                onMenuRequested: (id, pos) => accountMessageMenu.openFor(id, pos)
                            }
                            ColumnLayout {
                                id: rows
                                enabled: !linkedSelection.active
                                anchors.fill: parent
                                anchors.margins: 5
                                spacing: 1
                                ReplyQuote {
                                    Layout.fillWidth: true
                                    visible: !!message.modelData.reply_to
                                    app: sheet.app
                                    message: visible ? (sheet.account.messages || []).find(row => row.id === message.modelData.reply_to) || null : null
                                    onNavigate: sheet.app.jumpConversationMessage(timeline, sheet.account.messages, message.modelData.reply_to, true)
                                }
                                ExpandableMessageText {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    app: sheet.app
                                    historyController: linkedHistoryScroll
                                    messageId: message.modelData.id
                                    bodyText: message.attachMessage ? message.modelData.filename || qsTr("Attachment") : message.modelData.text || ""
                                    textSize: preferences.chatFontSize || 15
                                }
                                Muted {
                                    Layout.fillWidth: true
                                    text: [sheet.formatBytes(message.modelData.size), sheet.displayTime(message.modelData.created_at),
                                           message.outgoing ? sheet.messageStatus(message.currentStatus) : "",
                                           message.modelData.messageEdited ? qsTr("Edited") : ""].filter(Boolean).join(" · ")
                                }
                                RowLayout {
                                    Layout.fillWidth: true
                                    visible: (message.attachMessage && (!message.outgoing || sheet.ownConversation))
                                        || (message.outgoing && (message.currentStatus === "failed" || message.currentStatus === "timeout"))
                                    Action {
                                        visible: message.attachMessage && (!message.outgoing || sheet.ownConversation)
                                        text: message.modelData.kind === "voice" ? qsTr("Play") : qsTr("Open")
                                        onClicked: {
                                            const payload = sheet.account.receivedPayload(message.modelData.id)
                                            if (!payload.kind) sheet.notice = qsTr("This attachment is not available yet.")
                                            else if (payload.kind === "voice") attachments.togglePlayback(payload, "account-" + message.modelData.id)
                                            else attachments.openInViewer(payload)
                                        }
                                    }
                                    Action {
                                        visible: message.attachMessage && (!message.outgoing || sheet.ownConversation)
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
                        Image {
                            source: (stagedRow.modelData.clipboardPreview) || ""
                            visible: source.toString().length > 0
                            Layout.preferredWidth: 42
                            Layout.preferredHeight: 36
                            sourceSize: Qt.size(84, 72)
                            fillMode: Image.PreserveAspectFit
                            cache: false
                        }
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
                    MenuItem { text: qsTr("Save as"); onTriggered: sheet.app.saveAttachment(attachments.voiceDraft) }
                    MenuItem { text: qsTr("Discard voice draft"); onTriggered: sheet.cancelVoice() }
                }
                Muted {
                    visible: sheet.ownsVoice && (attachments.recording || attachments.statusText.length > 0)
                    Layout.fillWidth: true
                    text: attachments.recording ? qsTr("Recording · %1 s").arg(attachments.recordingSeconds) : attachments.statusText
                }
                RowLayout {
                    visible: !!sheet.activeLinkedQuote
                    Layout.fillWidth: true
                    ReplyQuote {
                        Layout.fillWidth: true
                        app: sheet.app
                        message: sheet.activeLinkedQuote
                        onNavigate: if (sheet.activeLinkedQuote)
                            sheet.app.jumpConversationMessage(timeline, sheet.account.messages, sheet.activeLinkedQuote.id, true)
                    }
                    Icon {
                        glyph: "close"
                        Accessible.name: qsTr("Cancel reply")
                        onClicked: sheet.clearLinkedQuote()
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 2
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
                            persistentSelection: true
                            Keys.onShortcutOverride: event => {
                                if (event.matches(StandardKey.Paste)) event.accepted = true
                            }
                            Keys.onPressed: event => {
                                if (event.matches(StandardKey.Paste)) { linkedEditing.paste(); event.accepted = true }
                                else if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
                                         && !(event.modifiers & Qt.ShiftModifier) && preferences.sendOnEnter) {
                                    event.accepted = true
                                    sheet.submit()
                                }
                            }
                            ComposerEditingMenu {
                                id: linkedEditing
                                field: composer
                                app: sheet.app
                                pastePhoto: sheet.pasteComposerPhoto
                            }
                            onTextChanged: if (!sheet.loadingDraft && sheet.draftKey.length)
                                preferences.saveConversationDraft(sheet.draftKey, text)
                            objectName: "accountMessageInput"
                            enabled: !sheet.ownsVoice && !sheet.outgoingFile
                            placeholderText: qsTr("Message")
                            color: sheet.app.ink
                            placeholderTextColor: sheet.app.hint
                            selectByMouse: true
                            background: Item {}
                            implicitHeight: Math.max(42, contentHeight + topPadding + bottomPadding + 3)

                            onPreeditTextChanged: {
                                if (sheet.pendingLinkedComposeKey.length && !preeditText.length)
                                    Qt.callLater(sheet.finishPendingLinkedCompose)
                            }
                        }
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
                        // Pointer taps must not move focus away from the editor on a phone.
                        focusPolicy: sheet.app.handheld ? Qt.TabFocus : Qt.StrongFocus
                        enabled: sheet.canSend && !sheet.autoSendVoice
                        Accessible.name: qsTr("Send")
                        onClicked: sheet.submit()
                    }
                }
            }
            ScrollView {
                id: localDevicesPage
                objectName: "accountLocalDevices"
                clip: true
                contentWidth: availableWidth
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                ColumnLayout {
                    width: localDevicesPage.availableWidth
                    spacing: 8
                    Title { Layout.fillWidth: true; text: qsTr("Send to my nearby devices") }
                    Muted {
                        Layout.fillWidth: true
                        text: qsTr("On the same Wi-Fi, open Nearline on both devices and use the same profile name. Choose a device you recognize, then attach a file in its Nearby chat. No account or server is needed.")
                    }
                    Muted {
                        Layout.fillWidth: true
                        text: qsTr("A matching name does not prove ownership. This opens a local chat; it does not merge accounts or sync history.")
                    }
                    Muted {
                        Layout.fillWidth: true
                        visible: !sheet.localDeviceMatches.length
                        text: qsTr("No securely reachable device with your name was found.")
                    }
                    Repeater {
                        model: sheet.localDeviceMatches
                        delegate: Action {
                            required property var modelData
                            Layout.fillWidth: true
                            text: [modelData.verifiedPairingName,
                                modelData.deviceType === "mobile" ? qsTr("Phone") : qsTr("Computer"),
                                modelData.lanAddress, modelData.appVersion].filter(Boolean).join(" · ")
                            onClicked: {
                                if (!sheet.app.chooseNetwork(false)) return
                                sheet.close()
                                sheet.app.homeTab = 0
                                sheet.app.enterPeer(modelData.id)
                            }
                        }
                    }

                }
            }
        }
    }
}
