pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: root
    required property var app
    required property var bridge
    property var toolsBridge: null

    // The host can route a peer directly into its device controls. The modal
    // remains instantiated even when My Devices is closed so a phone can
    // show an incoming pairing request.
    signal controlsRequested(string peerId)
    signal chatRequested(string peerId, bool filesOnly)
    property var chatPeers: ({})
    property var candidates: bridge.candidates || []
    property var devices: bridge.devices || []
    readonly property var activeDevices: devices.filter(rowOnline)
    readonly property var unpairedDevices: bridge.unpairedDevices || []
    readonly property var inactiveDevices: devices.filter(row => !rowOnline(row))
    readonly property string phase: bridge.state || "idle"
    readonly property var challengePhases: ["connecting", "enterCode", "showCode", "confirmPhone",
        "waitingForPhone", "waitingForPc"]
    readonly property bool busy: challengePhases.indexOf(phase) !== -1
    readonly property bool ready: phase === "ready"
    property bool phone: Qt.platform.os === "android"
    readonly property bool opened: panel.visible || forgetConfirm.visible
                                    || unpair.visible || deviceConfirm.visible || challenge.visible || templateEditor.visible
    function back() {
        if (challenge.visible) bridge.cancel()
        else if (templateEditor.visible) templateEditor.close()
        else if (forgetConfirm.visible) forgetConfirm.close()
        else if (unpair.visible) unpair.close()
        else if (deviceConfirm.visible) deviceConfirm.close()
        else panel.close()
    }
    function open() { panel.open() }
    function requestUnpair(id, name) {
        unpair.peerId = id
        unpair.peerName = name
        unpair.open()
    }
    function openTemplate() {
        templateEditor.draft = typeof bridge.pairingTemplate === "function" ? bridge.pairingTemplate() : 0
        templateEditor.open()
    }
    function openSavedConversation(id, filesOnly) {
        panel.close()
        root.chatRequested(id, filesOnly)
    }
    function close() { panel.close() }
    function rowId(row) { return String(row.id || row.peerId || row.device_id || "") }
    function rowName(row) { return row.device_label || row.name || row.device_name || qsTr("Nearby device") }
    function rowPhone(row) { return ["phone", "mobile", "android"].indexOf(row.type || row.device_type || row.deviceType) >= 0 }
    function rowOnline(row) { return !row.device_disabled && !!(row.online ?? row.localSessionAvailable ?? row.available ?? row.reachable) }
    function alreadyPaired(peerId) {
        return devices.some(function(device) { return root.rowId(device) === peerId })
    }
    function begin(peerId) {
        if (peerId && !busy) bridge.begin(peerId)
    }
    function asciiCode(value) {
        // Persian and Arabic keyboards can emit localized decimal digits.
        return String(value).replace(/[۰-۹٠-٩]/g, function(digit) {
            const point = digit.charCodeAt(0)
            return String(point >= 0x06f0 ? point - 0x06f0 : point - 0x0660)
        })
    }
    property int presetIndex: 0
    property bool minimumClipboard: false
    readonly property int availableGrants: toolsBridge && typeof toolsBridge.pairingCapabilityMask === "function"
        && (phase === "enterCode" || phase === "confirmPhone") ? toolsBridge.pairingCapabilityMask() : 0
    readonly property var permissionChoices: [
        { bit: 1, title: qsTr("View screen") }, { bit: 2, title: qsTr("Control device") },
        { bit: 4, title: qsTr("Share clipboard") }, { bit: 8, title: qsTr("Listen to playback audio") },
        { bit: 16, title: qsTr("Lock device") }, { bit: 32, title: qsTr("Read and change files") },
        { bit: 64, title: qsTr("Phone touchpad and keyboard"), desktop: true },
        { bit: 512, title: qsTr("View an extended display"), desktop: true },
        { bit: 1024, title: qsTr("Shut down this PC"), desktop: true },
        { bit: 2048, title: qsTr("Use the phone microphone"), desktop: true },
        { bit: 4096, title: qsTr("File access with the screen off"), mobile: true },
        { bit: 8192, title: qsTr("Control presentations"), desktop: true }
    ].filter(option => (!option.desktop || !phone) && (!option.mobile || phone))
    function allowedGrants(requested) {
        let grants = requested & availableGrants
        if (!(grants & 1)) grants &= ~2
        if (!(grants & 32)) grants &= ~4096
        return grants
    }
    function requestedGrants() {
        return presetIndex === 2 ? permissionChoices.reduce((mask, row) => mask | row.bit, 0)
            : presetIndex === 1 && typeof bridge.pairingTemplate === "function" ? bridge.pairingTemplate()
            : 24 | (minimumClipboard ? 4 : 0)
    }
    function summary(mask) {
        const labels = permissionChoices.filter(option => !!(mask & option.bit)).map(option => option.title)
        return labels.length ? labels.join(", ") : qsTr("Chat only")
    }
    function submit(code) {
        const digits = asciiCode(code)
        if (!/^[0-9]{6}$/.test(digits)) return
        if (typeof bridge.setPairingNickname === "function" && !bridge.setPairingNickname(newNickname.text)) return
        bridge.confirm(digits, allowedGrants(requestedGrants()))
    }

    component Copy: Label {
        textFormat: Text.PlainText
        color: root.app.ink
        wrapMode: Text.Wrap
    }

    component Muted: Copy { color: root.app.hint }
    component Heading: Copy {
        font.bold: true
        font.pixelSize: 17
        Accessible.role: Accessible.Heading
    }

    component Action: NLButton {
        base: root.app.raised
        ink: root.app.ink
        stroke: root.app.divider
        focusColor: root.app.accent
    }

    Popup {
        id: panel
        objectName: "nearbyPairingPanel"
        parent: Overlay.overlay
        anchors.centerIn: Overlay.overlay
        width: Math.min(540, Math.max(100, root.app.width - 18))
        height: Math.min(670, Math.max(130, root.app.height - 18))
        padding: 12
        modal: true
        focus: true
        closePolicy: Popup.CloseOnEscape
        onClosed: {
            if (root.phone && (root.ready || root.busy)) root.bridge.cancel()
        }
        background: Rectangle {
            radius: 12
            color: root.app.sidebar
            border.color: root.app.divider
        }
        contentItem: ColumnLayout {
            spacing: 9
            RowLayout {
                Layout.fillWidth: true
                Heading {
                    Layout.fillWidth: true
                    text: qsTr("My Devices")
                }
                Action { text: qsTr("Close"); onClicked: panel.close() }
            }
            Muted {
                Layout.fillWidth: true
                text: qsTr("Pair on the same local network. No online account or server is needed.")
            }
            Muted {
                Layout.fillWidth: true
                objectName: "nearbyPairingStatus"
                visible: text.length > 0
                text: root.bridge.message || ""
                Accessible.name: text
            }

            ScrollView {
                id: scroller
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                contentWidth: availableWidth
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

                ColumnLayout {
                    width: scroller.availableWidth
                    spacing: 8

                    Heading { Layout.fillWidth: true; text: qsTr("Online devices") }
                    Muted {
                        Layout.fillWidth: true
                        visible: !root.activeDevices.length
                        text: qsTr("No paired devices nearby.")
                    }

                    Repeater {
                        model: root.activeDevices
                        delegate: Rectangle {
                            id: own
                            required property var modelData
                            Layout.fillWidth: true
                            implicitHeight: ownContent.implicitHeight + 20
                            radius: 9
                            color: root.app.raised
                            border.color: root.app.divider
                            RowLayout {
                                id: ownContent
                                anchors.fill: parent
                                anchors.margins: 8
                                spacing: 6
                                Action {
                                    objectName: "pairedDeviceTools_" + root.rowId(own.modelData)
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    text: root.rowName(own.modelData)
                                    Accessible.description: qsTr("Open Device Tools")
                                    enabled: !root.busy
                                    onClicked: {
                                        panel.close()
                                        root.controlsRequested(root.rowId(own.modelData))
                                    }
                                }
                                Action {
                                    objectName: "unpairPairedDevice_" + root.rowId(own.modelData)
                                    Layout.alignment: Qt.AlignVCenter
                                    text: qsTr("Unpair")
                                    Accessible.name: qsTr("Unpair %1").arg(root.rowName(own.modelData))
                                    ink: root.app.ink.hslLightness > 0.5 ? "#ffaaa5" : "#953835"
                                    stroke: ink
                                    enabled: !root.busy
                                    onClicked: {
                                        unpair.peerId = root.rowId(own.modelData)
                                        unpair.peerName = root.rowName(own.modelData)
                                        unpair.open()
                                    }
                                }
                            }
                        }
                    }

                    Heading { Layout.fillWidth: true; text: qsTr("Offline devices") }
                    Muted {
                        Layout.fillWidth: true
                        visible: !root.inactiveDevices.length
                        text: qsTr("No offline paired devices.")
                    }
                    Repeater {
                        model: root.inactiveDevices
                        delegate: SavedDeviceRow {
                            required property var modelData
                            device: modelData
                            archived: false
                        }
                    }

                    Heading {
                        visible: root.unpairedDevices.length > 0
                        Layout.fillWidth: true
                        text: qsTr("Unpaired devices")
                    }
                    Repeater {
                        model: root.unpairedDevices
                        delegate: SavedDeviceRow {
                            required property var modelData
                            device: modelData
                            archived: true
                        }
                    }

                    Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: root.app.divider }
                    Heading { Layout.fillWidth: true; text: qsTr("Pair a nearby device") }
                    Muted {
                        Layout.fillWidth: true
                        text: root.phone
                            ? qsTr("Turn on pairing and keep this page open. Your computer can then select this phone.")
                            : qsTr("Turn on pairing in My Devices on your phone, then choose it here.")
                    }
                    Action {
                        Layout.fillWidth: true
                        visible: root.phone
                        objectName: "nearbyPairingPhoneReady"
                        enabled: !root.busy
                        text: root.ready ? qsTr("Stop waiting for a computer") : qsTr("Turn on pairing for two minutes")
                        onClicked: {
                            if (root.ready) root.bridge.cancel()
                            else root.bridge.enablePhonePairing()
                        }
                    }
                    Muted {
                        Layout.fillWidth: true
                        visible: !root.phone && !root.candidates.some(function(candidate) {
                            return root.rowPhone(candidate) && !root.alreadyPaired(root.rowId(candidate))
                        })
                        text: qsTr("No nearby phones have pairing turned on.")
                    }
                    Repeater {
                        model: root.phone ? [] : root.candidates
                        delegate: Action {
                            id: candidate
                            required property var modelData
                            objectName: "nearbyPairCandidate"
                            Layout.fillWidth: true
                            visible: root.rowPhone(modelData) && !root.alreadyPaired(root.rowId(modelData))
                            enabled: !root.busy && !!root.rowId(modelData)
                            text: qsTr("Pair %1").arg(root.rowName(modelData))
                            onClicked: {
                                deviceConfirm.candidate = modelData
                                deviceConfirm.open()
                            }
                        }
                    }
                    Item { Layout.fillHeight: true }
                }
            }
        }
    }

    Popup {
        id: deviceConfirm
        objectName: "nearbyPairingConfirmCandidate"
        property var candidate: null
        parent: Overlay.overlay
        anchors.centerIn: Overlay.overlay
        width: Math.min(430, Math.max(100, root.app.width - 24))
        padding: 14
        modal: true
        focus: true
        closePolicy: Popup.CloseOnEscape
        background: Rectangle {
            radius: 12
            color: root.app.sidebar
            border.color: root.app.divider
        }
        contentItem: ColumnLayout {
            Heading {
                Layout.fillWidth: true
                text: deviceConfirm.candidate ? qsTr("Pair with %1?").arg(root.rowName(deviceConfirm.candidate)) : ""
            }
            Muted {
                Layout.fillWidth: true
                text: deviceConfirm.candidate && deviceConfirm.candidate.address
                    ? qsTr("Device type: Phone\nLocal address: %1").arg(deviceConfirm.candidate.address)
                    : qsTr("Device type: Phone")
            }
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                Action { text: qsTr("Cancel"); onClicked: deviceConfirm.close() }
                Action {
                    objectName: "nearbyPairingSendCode"
                    text: qsTr("Send pairing request")
                    enabled: !!deviceConfirm.candidate && root.candidates.some(function(c) {
                        const reviewed = deviceConfirm.candidate
                        return root.rowId(c) === root.rowId(reviewed)
                            && root.rowName(c) === root.rowName(reviewed) && c.address === reviewed.address
                    })
                    onClicked: {
                        const id = root.rowId(deviceConfirm.candidate)
                        deviceConfirm.close()
                        root.begin(id)
                    }
                }
            }
        }
        onClosed: candidate = null
    }

    component SavedDeviceRow: Rectangle {
        id: saved
        required property var device
        required property bool archived
        readonly property string peer: root.rowId(device)
        objectName: (archived ? "unpairedDevice_" : "offlinePairedDevice_") + peer
        Layout.fillWidth: true
        implicitHeight: savedContent.implicitHeight + 16
        radius: 9
        color: root.app.raised
        border.color: root.app.divider
        ColumnLayout {
            id: savedContent
            anchors.fill: parent
            anchors.margins: 8
            RowLayout {
                Layout.fillWidth: true
                Copy {
                    Layout.fillWidth: true
                    font.bold: true
                    text: root.rowName(saved.device)
                }
                Action {
                    objectName: (saved.archived ? "forgetUnpairedDevice_" : "unpairOfflineDevice_") + saved.peer
                    text: saved.archived ? qsTr("Forget") : qsTr("Unpair")
                    Accessible.name: saved.archived ? qsTr("Forget %1").arg(root.rowName(saved.device))
                        : qsTr("Unpair %1").arg(root.rowName(saved.device))
                    ink: root.app.ink.hslLightness > 0.5 ? "#ffaaa5" : "#953835"
                    stroke: ink
                    enabled: !root.busy
                    onClicked: {
                        if (!saved.archived) root.requestUnpair(saved.peer, root.rowName(saved.device))
                        else {
                            forgetConfirm.peerId = saved.peer
                            forgetConfirm.peerName = root.rowName(saved.device)
                            forgetConfirm.open()
                        }
                    }
                }
            }
            Muted {
                Layout.fillWidth: true
                text: saved.archived ? qsTr("Unpaired")
                    : saved.device.device_disabled ? qsTr("Disabled") : qsTr("Not nearby")
            }
            Flow {
                Layout.fillWidth: true
                Layout.preferredHeight: implicitHeight
                spacing: 5
                visible: !!root.chatPeers[saved.peer]
                Action {
                    objectName: "openSavedDeviceChat_" + saved.peer
                    text: qsTr("Chat history")
                    onClicked: root.openSavedConversation(saved.peer, false)
                }
                Action {
                    objectName: "openSavedDeviceFiles_" + saved.peer
                    text: qsTr("Received files")
                    onClicked: root.openSavedConversation(saved.peer, true)
                }
            }
            Muted {
                Layout.fillWidth: true
                visible: !saved.archived
                text: qsTr("Remote files are unavailable until this device reconnects.")
            }
        }
    }

    Popup {
        id: forgetConfirm
        property string peerId: ""
        property string peerName: ""
        parent: Overlay.overlay
        anchors.centerIn: Overlay.overlay
        width: Math.min(420, root.app.width - 18)
        modal: true
        focus: true
        padding: 12
        background: Rectangle { radius: 12; color: root.app.sidebar; border.color: root.app.divider }
        contentItem: ColumnLayout {
            Heading { Layout.fillWidth: true; text: qsTr("Forget %1?").arg(forgetConfirm.peerName) }
            Muted {
                Layout.fillWidth: true
                text: qsTr("This removes the device record. Your local chat history and downloaded files are kept.")
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Action { text: qsTr("Cancel"); onClicked: forgetConfirm.close() }
                Action {
                    objectName: "confirmForgetUnpairedDevice"
                    text: qsTr("Forget")
                    onClicked: {
                        if (root.unpairedDevices.some(row => root.rowId(row) === forgetConfirm.peerId))
                            root.bridge.forget(forgetConfirm.peerId)
                        forgetConfirm.close()
                    }
                }
            }
        }
    }

    Popup {
        id: unpair
        property string peerId: ""
        property string peerName: ""
        parent: Overlay.overlay
        anchors.centerIn: Overlay.overlay
        width: Math.min(420, Math.max(100, root.app.width - 24))
        padding: 14
        modal: true
        focus: true
        closePolicy: Popup.CloseOnEscape
        background: Rectangle {
            radius: 12
            color: root.app.sidebar
            border.color: root.app.divider
        }
        contentItem: ColumnLayout {
            Heading { Layout.fillWidth: true; text: qsTr("Unpair %1?").arg(unpair.peerName) }
            Muted {
                Layout.fillWidth: true
                text: qsTr("This revokes linked-device access. The device record moves to Unpaired devices; your local chat history and files are kept. Unpair on the other device before pairing again.")
            }
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                Action { text: qsTr("Cancel"); onClicked: unpair.close() }
                Action {
                    objectName: "confirmUnpairDevice"
                    text: qsTr("Unpair")
                    onClicked: {
                        const id = unpair.peerId
                        unpair.close()
                        if (id) root.bridge.unpair(id)
                    }
                }
            }
        }
        onClosed: { peerId = ""; peerName = "" }
    }

    Popup {
        id: challenge
        objectName: "nearbyPairingChallenge"
        parent: Overlay.overlay
        anchors.centerIn: Overlay.overlay
        width: Math.min(430, Math.max(100, root.app.width - 24))
        padding: 16
        modal: true
        focus: true
        closePolicy: Popup.NoAutoClose
        onOpened: {
            if (root.phase === "enterCode") enteredCode.forceActiveFocus()
        }
        onClosed: { enteredCode.clear(); newNickname.clear(); root.presetIndex = 0; root.minimumClipboard = false }
        background: Rectangle {
            radius: 12
            color: root.app.sidebar
            border.color: root.app.accent
        }
        contentItem: ColumnLayout {
            spacing: 11
            Keys.onEscapePressed: function(event) {
                root.bridge.cancel()
                event.accepted = true
            }
            Heading {
                Layout.fillWidth: true
                text: root.bridge.peerName
                    ? (root.phone ? qsTr("%1 [PC] requested pairing").arg(root.bridge.peerName)
                                  : qsTr("Pair with %1").arg(root.bridge.peerName))
                    : qsTr("Pair Nearby devices")
            }
            Muted {
                Layout.fillWidth: true
                text: root.bridge.message || qsTr("Keep both devices nearby and unlocked.")
            }
            Copy {
                objectName: "nearbyPairingPhoneCode"
                Layout.fillWidth: true
                visible: (root.phase === "showCode" || root.phase === "confirmPhone") && text.length > 0
                text: root.bridge.code || ""
                LayoutMirroring.enabled: false
                horizontalAlignment: Text.AlignHCenter
                font.pixelSize: 33
                font.bold: true
                font.letterSpacing: 4
                Accessible.name: qsTr("Pairing code: %1").arg(text.split("").join(" "))
            }
            TextField {
                id: enteredCode
                objectName: "nearbyPairingPcCode"
                Layout.fillWidth: true
                visible: root.phase === "enterCode"
                placeholderText: qsTr("Six-digit code")
                inputMethodHints: Qt.ImhDigitsOnly | Qt.ImhNoPredictiveText
                maximumLength: 6
                validator: RegularExpressionValidator { regularExpression: /^[0-9۰-۹٠-٩]{0,6}$/ }
                color: root.app.ink
                placeholderTextColor: root.app.hint
                Accessible.name: placeholderText
                background: Rectangle {
                    radius: 8
                    color: root.app.raised
                    border.color: enteredCode.activeFocus ? root.app.accent : root.app.divider
                }
            }
            TextField {
                id: newNickname
                objectName: "nearbyPairingNickname"
                Layout.fillWidth: true
                visible: root.phase === "enterCode"
                maximumLength: 60
                placeholderText: qsTr("Optional device nickname")
                Accessible.name: placeholderText
                color: root.app.ink
                placeholderTextColor: root.app.hint
                background: Rectangle {
                    radius: 8
                    color: root.app.raised
                    border.color: newNickname.activeFocus ? root.app.accent : root.app.divider
                }
            }
            NLComboBox {
                objectName: "nearbyPairingPermissionPreset"
                Layout.fillWidth: true
                theme: root.app
                visible: root.phase === "enterCode" || root.phase === "confirmPhone"
                model: [qsTr("Minimum"), qsTr("Custom"), qsTr("Maximum available")]
                currentIndex: root.presetIndex
                onActivated: function(index) { root.presetIndex = index }
                Accessible.name: qsTr("Pairing permission preset")
            }
            CheckBox {
                Layout.fillWidth: true
                visible: (root.phase === "enterCode" || root.phase === "confirmPhone")
                    && root.presetIndex === 0 && !!(root.availableGrants & 4)
                text: qsTr("Include clipboard permission")
                checked: root.minimumClipboard
                onToggled: root.minimumClipboard = checked
                palette.windowText: root.app.ink
                palette.highlight: root.app.accent
            }
            Muted {
                Layout.fillWidth: true
                visible: root.phase === "enterCode" || root.phase === "confirmPhone"
                text: {
                    const requested = root.requestedGrants()
                    const allowed = root.allowedGrants(requested)
                    const omitted = requested & ~allowed
                    return qsTr("Allowed here: %1. Chat is always available.").arg(root.summary(allowed))
                        + (omitted ? "\n" + qsTr("Not enabled: %1. These need platform support, OS permission, or a driver or display selected in Device Settings.").arg(root.summary(omitted)) : "")
                }
            }
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                Action {
                    objectName: "cancelNearbyPairing"
                    text: qsTr("Cancel")
                    onClicked: root.bridge.cancel()
                }
                Action {
                    objectName: "confirmNearbyPairing"
                    visible: root.phase === "enterCode"
                    text: qsTr("Save permissions and pair")
                    enabled: enteredCode.text.length === 6 && enteredCode.acceptableInput
                    onClicked: root.submit(enteredCode.text)
                }
                Action {
                    objectName: "approveNearbyPairingOnPhone"
                    visible: root.phase === "confirmPhone"
                    text: qsTr("Save permissions and approve")
                    onClicked: root.bridge.approvePhone(root.allowedGrants(root.requestedGrants()))
                }
            }
        }
    }

    Popup {
        id: templateEditor
        objectName: "pairingPermissionTemplate"
        parent: Overlay.overlay
        anchors.centerIn: Overlay.overlay
        width: Math.min(510, root.app.width - 22)
        height: Math.min(590, root.app.height - 22)
        padding: 14
        modal: true
        focus: true
        property int draft: 0
        property string error: ""
        onClosed: error = ""
        background: Rectangle { radius: 12; color: root.app.sidebar; border.color: root.app.divider }
        contentItem: ColumnLayout {
            Heading { Layout.fillWidth: true; text: qsTr("Custom pairing permissions") }
            Muted {
                Layout.fillWidth: true
                text: qsTr("This template is offered for future pairings. Actual access depends on this device’s capabilities and permissions.")
            }
            ScrollView {
                id: templateScroll
                Layout.fillWidth: true
                Layout.fillHeight: true
                contentWidth: availableWidth
                clip: true
                ColumnLayout {
                    width: templateScroll.availableWidth
                    Repeater {
                        model: root.permissionChoices
                        delegate: CheckBox {
                            required property var modelData
                            text: modelData.title
                            palette.windowText: root.app.ink
                            palette.highlight: root.app.accent
                            enabled: modelData.bit !== 2 || !!(templateEditor.draft & 1)
                            checked: !!(templateEditor.draft & modelData.bit)
                            onToggled: {
                                if (checked) templateEditor.draft |= modelData.bit
                                else templateEditor.draft &= ~(modelData.bit === 1 ? 3 : modelData.bit)
                            }
                        }
                    }
                }
            }
            Muted { Layout.fillWidth: true; visible: text.length > 0; text: templateEditor.error }
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                Action { text: qsTr("Cancel"); onClicked: templateEditor.close() }
                Action {
                    text: qsTr("Save template")
                    onClicked: {
                        if (root.bridge.savePairingTemplate(templateEditor.draft)) templateEditor.close()
                        else templateEditor.error = qsTr("Could not save the permission template.")
                    }
                }
            }
        }
    }

    function syncChallenge() {
        if (challengePhases.indexOf(phase) !== -1) {
            if (!challenge.visible) challenge.open()
            if (phase === "enterCode") Qt.callLater(function() {
                if (root.phase === "enterCode" && challenge.visible) enteredCode.forceActiveFocus()
            })
        } else if (challenge.visible) challenge.close()
    }

    Connections {
        target: root.bridge
        function onLinkEstablished(deviceId) {
            if (!panel.opened) return
            panel.close()
            Qt.callLater(function() { root.controlsRequested(deviceId) })
        }
    }

    onPhaseChanged: syncChallenge()
    Component.onCompleted: syncChallenge()
}
