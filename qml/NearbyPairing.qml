pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: root
    required property var app
    required property var bridge

    // The host can route a peer directly into its device controls. The modal
    // remains instantiated even when My Devices is closed so a phone can
    // show an incoming pairing request.
    signal controlsRequested(string peerId)
    signal chatRequested(string peerId)
    property var candidates: bridge.candidates || []
    property var devices: bridge.devices || []
    property var chatPeerIds: []
    readonly property string phase: bridge.state || "idle"
    readonly property var challengePhases: ["connecting", "enterCode", "showCode", "confirmPhone",
        "waitingForPhone", "waitingForPc"]
    readonly property bool busy: challengePhases.indexOf(phase) !== -1
    readonly property bool ready: phase === "ready"
    property bool phone: Qt.platform.os === "android"
    function open() { panel.open() }
    function close() { panel.close() }
    function rowId(row) { return String(row.id || row.peerId || row.device_id || "") }
    function rowName(row) { return row.device_label || row.name || row.device_name || qsTr("Nearby device") }
    function rowPhone(row) { return ["phone", "mobile", "android"].indexOf(row.type || row.device_type || row.deviceType) >= 0 }
    function rowOnline(row) { return !!(row.online ?? row.localSessionAvailable ?? row.available ?? row.reachable) }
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
    function submit(code) {
        const digits = asciiCode(code)
        if (/^[0-9]{6}$/.test(digits)) bridge.confirm(digits)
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

                    Heading { Layout.fillWidth: true; text: qsTr("Me") }
                    Muted {
                        Layout.fillWidth: true
                        visible: !root.devices.length
                        text: qsTr("No paired devices yet.")
                    }

                    Repeater {
                        model: root.devices
                        delegate: Rectangle {
                            id: own
                            required property var modelData
                            Layout.fillWidth: true
                            implicitHeight: ownContent.implicitHeight + 20
                            radius: 9
                            color: root.app.raised
                            border.color: root.app.divider
                            ColumnLayout {
                                id: ownContent
                                anchors.fill: parent
                                anchors.margins: 10
                                Copy {
                                    Layout.fillWidth: true
                                    text: root.rowName(own.modelData)
                                    font.bold: true
                                }
                                Muted {
                                    Layout.fillWidth: true
                                    text: root.rowOnline(own.modelData)
                                        ? qsTr("Paired · Nearby")
                                        : qsTr("Paired · Not nearby")
                                }
                                Flow {
                                    Layout.fillWidth: true
                                    spacing: 5
                                    Action {
                                        objectName: "pairedDeviceTools_" + root.rowId(own.modelData)
                                        text: qsTr("Device Tools")
                                        enabled: !root.busy && root.rowId(own.modelData).length > 0
                                        onClicked: {
                                            panel.close()
                                            root.controlsRequested(root.rowId(own.modelData))
                                        }
                                    }
                                    Action {
                                        text: qsTr("Chat or send files")
                                        enabled: !root.busy && (root.rowOnline(own.modelData)
                                                                 || root.chatPeerIds.includes(root.rowId(own.modelData)))
                                        onClicked: {
                                            panel.close()
                                            root.chatRequested(root.rowId(own.modelData))
                                        }
                                    }
                                    Action {
                                        text: qsTr("Unpair")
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
                text: qsTr("This removes its permission to request device tools or sync Nearby tasks.")
            }
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                Action { text: qsTr("Cancel"); onClicked: unpair.close() }
                Action {
                    text: qsTr("Unpair")
                    onClicked: {
                        const id = unpair.peerId
                        unpair.close()
                        if (id) root.bridge.forget(id)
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
        onClosed: enteredCode.clear()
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
                onAccepted: root.submit(text)
                background: Rectangle {
                    radius: 8
                    color: root.app.raised
                    border.color: enteredCode.activeFocus ? root.app.accent : root.app.divider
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
                    text: qsTr("Pair")
                    enabled: enteredCode.text.length === 6 && enteredCode.acceptableInput
                    onClicked: root.submit(enteredCode.text)
                }
                Action {
                    objectName: "approveNearbyPairingOnPhone"
                    visible: root.phase === "confirmPhone"
                    text: qsTr("Approve")
                    onClicked: root.bridge.approvePhone()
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
