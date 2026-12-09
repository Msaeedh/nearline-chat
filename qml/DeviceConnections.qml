pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic as Basic
import QtQuick.Layouts

Item {
    id: devicePanel
    objectName: "deviceConnectionsPanel"
    required property var app
    required property var bridge

    signal pairRequested()
    property bool opened: false
    property string selectedId: ""
    property string toolId: ""
    readonly property bool pc: !["android", "ios"].includes(Qt.platform.os)
    readonly property bool android: Qt.platform.os === "android"
    readonly property bool idle: bridge.state === "idle"
    readonly property bool wide: width >= 820
    readonly property var device: (bridge.devices || []).find(item => String(item.device_id) === selectedId) || null
    readonly property bool targetPc: !!device && device.device_type === "pc"
    readonly property bool reachable: !!device && !!device.localSessionAvailable
    readonly property bool wakeReady: targetPc && !!device.wakeConfigured
    readonly property var tools: [
        {id:"view", tag:"VIEW", title:qsTr("Screen viewer"), detail:qsTr("Watch the other device without sending input."), tone:"#6da5cf"},
        {id:"control", tag:"CTRL", title:qsTr("Remote control"), detail:qsTr("Request permission to type and interact remotely."), tone:"#8b90d9", shown: targetPc || !!device && device.device_type === "phone"},
        {id:"pointer", tag:"PAD", title:qsTr("Phone touchpad"), detail:qsTr("Use this phone as a mouse for your PC."), tone:"#b695d8", shown: android && targetPc},
        {id:"display", tag:"EXT", title:qsTr("Extended display"), detail:qsTr("View one approved extra display from your PC."), tone:"#83a8dc", shown: android && targetPc},
        {id:"storage", tag:"FILE", title:qsTr("Device storage"), detail:qsTr("Browse and manage storage the other device allows."), tone:"#68b6a5"},
        {id:"audio", tag:"AUDIO", title:qsTr("Playback audio"), detail:qsTr("Listen to audio from the other device."), tone:"#d19875"},
        {id:"wake", tag:"WAKE", title:qsTr("Wake-on-LAN"), detail:qsTr("Set up or wake a compatible PC on the local network."), tone:"#c5a669", shown: targetPc},
        {id:"lock", tag:"LOCK", title:qsTr("Device lock"), detail:qsTr("Send a lock request to the selected device."), tone:"#c88789", shown: targetPc || !!device && device.canRequestPhoneLock === true}
    ]
    readonly property var tool: tools.find(item => item.id === toolId) || null
    visible: opened
    focus: opened
    function open(peerId) {
        if (!opened) {
            toolId = ""
            opened = true
            bridge.watchLockStatus(true)
        }
        if (peerId && (bridge.devices || []).some(row => String(row.device_id) === peerId))
            selectedId = peerId
        ensureSelection()
    }
    function ensureSelection() {
        const rows = bridge.devices || []
        if (!rows.some(row => String(row.device_id) === selectedId))
            selectedId = rows.length ? String((rows.find(row => row.localSessionAvailable) || rows[0]).device_id) : ""
    }
    function close() {
        if (!opened) return
        // Keep the page marked open until stop clears any incoming offer. The
        // lock watcher emits changed synchronously and must not reopen this page.
        bridge.watchLockStatus(false)
        remoteText.clear()
        bridge.stop()
        toolId = ""
        opened = false
    }
    function back() {
        if (idle && toolId) {
            toolId = ""
        } else {
            close()
        }
    }
    function startTool(id) {
        if (!idle || !device || (!reachable && !(id === "wake" && wakeReady))) return
        switch (id) {
        case "view": bridge.startViewing(selectedId, false); break
        case "control": bridge.startViewing(selectedId, true); break
        case "pointer": bridge.startTouchpad(selectedId); break
        case "display": bridge.requestExtendedDisplay(selectedId); break
        case "storage": bridge.requestStorage(selectedId); break
        case "audio": bridge.requestAudio(selectedId); break
        case "lock": bridge.requestLock(selectedId); break
        case "wake": wakeReady ? bridge.wakePc(selectedId) : bridge.configureWake(selectedId); break
        }
    }
    function actionLabel(id) {
        switch (id) {
        case "view": return qsTr("Request screen view")
        case "control": return qsTr("Request control")
        case "pointer": return qsTr("Connect touchpad")
        case "display": return qsTr("Request extended display")
        case "storage": return qsTr("Browse device storage")
        case "audio": return qsTr("Request playback audio")
        case "lock": return qsTr("Request device lock")
        case "wake": return wakeReady ? qsTr("Wake PC") : qsTr("Set up Wake-on-LAN")
        }
        return qsTr("Connect")
    }
    Connections {
        target: devicePanel.bridge
        function onChanged() { if (devicePanel.opened && devicePanel.idle) devicePanel.ensureSelection() }
    }

    component Action: NLButton {
        base: devicePanel.app.raised
        ink: devicePanel.app.ink
        stroke: devicePanel.app.divider
        focusColor: devicePanel.app.accent
    }
    component Primary: Action {
        filled: true
        base: devicePanel.app.accent
        ink: devicePanel.app.accentInk
    }
    component Copy: Label {
        color: devicePanel.app.ink
        wrapMode: Text.Wrap
        textFormat: Text.PlainText
    }
    component Muted: Copy { color: devicePanel.app.hint }
    component Badge: Rectangle {
        property string label: ""
        property color tint: devicePanel.app.accent
        implicitWidth: 62
        implicitHeight: 34
        color: devicePanel.app.tone
        border.color: tint
        radius: 8
        Text {
            anchors.centerIn: parent
            text: parent.label
            color: devicePanel.app.ink
            font.pixelSize: 11
            font.weight: Font.DemiBold
            font.letterSpacing: 0.9
        }
    }

    component ClipboardToggle: Basic.CheckBox {
        id: clipboardToggle
        objectName: "linkedClipboardToggle"
        Layout.fillWidth: true
        Layout.minimumHeight: 44
        spacing: 9
        text: qsTr("Sync text clipboard during approved PC control")
        checked: devicePanel.bridge.clipboardEnabled
        palette.text: devicePanel.app.ink
        palette.windowText: devicePanel.app.ink
        palette.highlight: devicePanel.app.accent
        palette.highlightedText: devicePanel.app.accentInk
        indicator: Rectangle {
            implicitWidth: 22
            implicitHeight: 22
            x: clipboardToggle.mirrored ? clipboardToggle.width - width - clipboardToggle.rightPadding
                                         : clipboardToggle.leftPadding
            y: (clipboardToggle.height - height) / 2
            radius: 5
            color: clipboardToggle.checked ? (clipboardToggle.down ? Qt.darker(devicePanel.app.accent, 1.15)
                                                                  : devicePanel.app.accent) : devicePanel.app.raised
            border.width: clipboardToggle.visualFocus ? 2 : 1
            border.color: clipboardToggle.visualFocus || clipboardToggle.checked
                ? devicePanel.app.accent : devicePanel.app.hint
            opacity: clipboardToggle.enabled ? 1 : 0.6
            Text {
                anchors.centerIn: parent
                visible: clipboardToggle.checked
                text: "✓"
                color: devicePanel.app.accentInk
                font.pixelSize: 16
                font.bold: true
            }
        }
        contentItem: Label {
            objectName: "linkedClipboardLabel"
            text: clipboardToggle.text
            font: clipboardToggle.font
            color: clipboardToggle.enabled ? devicePanel.app.ink : devicePanel.app.hint
            wrapMode: Text.WordWrap
            verticalAlignment: Text.AlignVCenter
            leftPadding: clipboardToggle.mirrored ? 0 : clipboardToggle.indicator.width + clipboardToggle.spacing
            rightPadding: clipboardToggle.mirrored ? clipboardToggle.indicator.width + clipboardToggle.spacing : 0
        }
        onToggled: devicePanel.bridge.clipboardEnabled = checked
    }

    Rectangle { anchors.fill: parent; color: devicePanel.app.canvas }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: devicePanel.wide ? 26 : 12
        spacing: 12

        RowLayout {
            Layout.fillWidth: true
            spacing: 9
            Action {
                objectName: "deviceConnectionsBack"
                text: qsTr("Back")
                Accessible.name: devicePanel.idle && devicePanel.toolId ? qsTr("Back to connection tools") : qsTr("Leave Device Connections")
                onClicked: devicePanel.back()
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2
                Muted {
                    Layout.fillWidth: true
                    text: qsTr("LINKED DEVICES")
                    font.pixelSize: 10
                    font.letterSpacing: 1.3
                }
                Copy {
                    Layout.fillWidth: true
                    text: devicePanel.idle ? (devicePanel.tool ? devicePanel.tool.title : qsTr("Device Connections"))
                          : devicePanel.bridge.state === "offer" ? qsTr("Incoming device request")
                          : qsTr("Device session")
                    Accessible.role: Accessible.Heading
                    font.pixelSize: devicePanel.wide ? 24 : 19
                    font.weight: Font.DemiBold
                }
            }
        }

        ScrollView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: devicePanel.idle
            contentWidth: availableWidth
            clip: true
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

            ColumnLayout {
                width: Math.min(900, parent ? parent.width : 900)
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: 12

                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: deviceHeader.implicitHeight + 24
                    color: devicePanel.app.sidebar
                    border.color: devicePanel.app.divider
                    radius: 13
                    ColumnLayout {
                        id: deviceHeader
                        anchors.fill: parent
                        anchors.margins: 12
                        spacing: 7
                        Copy { Layout.fillWidth: true; text: qsTr("Choose a device"); font.bold: true }
                        Basic.ComboBox {
                            id: devicePicker
                            objectName: "deviceConnectionsPicker"
                            Layout.fillWidth: true
                            visible: count > 0
                            model: devicePanel.bridge.devices
                            textRole: "device_name"
                            currentIndex: (devicePanel.bridge.devices || []).findIndex(device => String(device.device_id) === devicePanel.selectedId)
                            Accessible.name: qsTr("Linked device")
                            palette.text: devicePanel.app.ink
                            palette.buttonText: devicePanel.app.ink
                            palette.base: devicePanel.app.sidebar
                            palette.button: devicePanel.app.raised
                            palette.highlight: devicePanel.app.accent
                            palette.highlightedText: devicePanel.app.accentInk
                            onActivated: function(index) {
                                devicePanel.selectedId = String(devicePanel.bridge.devices[index].device_id)
                                devicePanel.toolId = ""
                            }
                        }
                        Muted {
                            Layout.fillWidth: true
                            text: !devicePanel.device ? qsTr("Pair another device in My Devices. It will appear here.")
                                : !devicePanel.reachable ? (devicePanel.device.localSessionHint || qsTr("Not reachable on this network"))
                                : devicePanel.device.lockState === 1 ? qsTr("Reachable · Locked")
                                : devicePanel.device.lockState === 2 ? qsTr("Reachable · Unlocked")
                                : qsTr("Reachable · Lock status unknown")
                        }
                        Action {
                            visible: !devicePanel.device
                            text: qsTr("Open My Devices")
                            onClicked: devicePanel.pairRequested()
                        }
                    }
                }
                Muted {
                    Layout.fillWidth: true
                    text: devicePanel.bridge.message || ""
                    visible: text.length > 0
                }
                Muted {
                    Layout.fillWidth: true
                    visible: !devicePanel.toolId && !!devicePanel.device
                    text: qsTr("Choose a tool below. The other device approves new access requests.")
                }
                GridLayout {
                    objectName: "deviceToolsGrid"
                    Layout.fillWidth: true
                    visible: !devicePanel.toolId && !!devicePanel.device
                    columns: devicePanel.wide ? 3 : devicePanel.width >= 525 ? 2 : 1
                    columnSpacing: 11
                    rowSpacing: 9
                    Repeater {
                        model: devicePanel.tools.filter(item => item.shown !== false)
                        Button {
                            id: toolCard
                            required property var modelData
                            objectName: "deviceTool_" + modelData.id
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            Layout.preferredWidth: 1
                            padding: 11
                            hoverEnabled: true
                            Accessible.name: modelData.title
                            Accessible.description: modelData.detail
                            onClicked: devicePanel.toolId = modelData.id
                            background: Rectangle {
                                color: toolCard.hovered || toolCard.down ? devicePanel.app.tone : devicePanel.app.sidebar
                                border.color: toolCard.visualFocus ? devicePanel.app.accent : devicePanel.app.divider
                                border.width: toolCard.visualFocus ? 2 : 1
                                radius: 12
                            }
                            contentItem: ColumnLayout {
                                spacing: 6
                                Badge { label: toolCard.modelData.tag; tint: toolCard.modelData.tone }
                                Copy {
                                    Layout.fillWidth: true
                                    text: toolCard.modelData.title
                                    font.weight: Font.DemiBold
                                }
                                Muted { Layout.fillWidth: true; text: toolCard.modelData.detail; font.pixelSize: 12 }
                            }
                        }
                    }
                }
                Rectangle {
                    Layout.fillWidth: true
                    visible: !!devicePanel.tool
                    implicitHeight: toolContent.implicitHeight + 24
                    radius: 13
                    color: devicePanel.app.sidebar
                    border.color: devicePanel.app.divider
                    ColumnLayout {
                        id: toolContent
                        anchors.fill: parent
                        anchors.margins: 12
                        spacing: 10
                        Badge { label: devicePanel.tool ? devicePanel.tool.tag : ""; tint: devicePanel.tool ? devicePanel.tool.tone : devicePanel.app.accent }
                        Copy { Layout.fillWidth: true; text: devicePanel.tool ? devicePanel.tool.detail : "" }
                        Muted {
                            Layout.fillWidth: true
                            text: {
                                switch (devicePanel.toolId) {
                                case "view": return qsTr("View-only access cannot click or type on the remote device.")
                                case "control": return qsTr("The other device can share its screen without approving input.")
                                case "pointer": return qsTr("Tap, drag and scroll on a dedicated touchpad after the PC approves.")
                                case "display": return qsTr("The PC chooses which extended display to share.")
                                case "storage": return qsTr("An approved session grants read and write access to storage the operating system permits. It ends when you disconnect or the host revokes access.")
                                case "audio": return qsTr("Only playback audio is shared. Protected apps may block capture.")
                                case "wake": return qsTr("A PC needs compatible network and power settings before it can be woken.")
                                case "lock": return qsTr("The other device must accept before it locks.")
                                }
                                return ""
                            }
                            visible: text.length > 0
                        }
                        Primary {
                            objectName: "runDeviceTool"
                            text: devicePanel.actionLabel(devicePanel.toolId)
                            enabled: devicePanel.reachable || devicePanel.toolId === "wake" && devicePanel.wakeReady
                            onClicked: devicePanel.startTool(devicePanel.toolId)
                        }
                        Action {
                            text: qsTr("Forget wake setup")
                            visible: devicePanel.toolId === "wake" && devicePanel.wakeReady
                            onClicked: devicePanel.bridge.forgetWake(devicePanel.selectedId)
                        }
                        ClipboardToggle {
                            visible: devicePanel.pc && devicePanel.toolId === "control"
                        }
                        Action {
                            visible: devicePanel.android && devicePanel.toolId === "control"
                            text: qsTr("Android input settings")
                            onClicked: devicePanel.bridge.openAndroidInputSettings()
                        }
                        Action {
                            visible: devicePanel.android && devicePanel.toolId === "lock"
                            text: devicePanel.bridge.androidLockAllowed ? qsTr("Disable local lock permission") : qsTr("Enable local lock permission")
                            onClicked: devicePanel.bridge.setAndroidLockPermission(!devicePanel.bridge.androidLockAllowed)
                        }
                    }
                }
            }
        }

        ColumnLayout {
            objectName: "deviceSessionStage"
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: !devicePanel.idle
            spacing: 10
            Muted {
                Layout.fillWidth: true
                text: devicePanel.bridge.message || ""
                visible: text.length > 0
            }
            ColumnLayout {
                Layout.fillWidth: true
                visible: devicePanel.bridge.state === "offer" && devicePanel.bridge.requestedExtendedDisplay
                Basic.ComboBox {
                    id: extendedDisplayPicker
                    Layout.fillWidth: true
                    model: devicePanel.bridge.extendedDisplays
                    textRole: "label"
                    valueRole: "token"
                    Accessible.name: qsTr("Extended display to share")
                    palette.text: devicePanel.app.ink
                    palette.buttonText: devicePanel.app.ink
                    palette.base: devicePanel.app.sidebar
                    palette.button: devicePanel.app.raised
                    palette.highlight: devicePanel.app.accent
                    palette.highlightedText: devicePanel.app.accentInk
                }
                NLButton {
                    text: qsTr("Share this display only")
                    enabled: extendedDisplayPicker.currentIndex >= 0
                    base: devicePanel.app.raised; ink: devicePanel.app.ink
                    stroke: devicePanel.app.divider; focusColor: devicePanel.app.accent
                    onClicked: devicePanel.bridge.approveExtendedDisplay(extendedDisplayPicker.currentValue)
                }
            }

            Flow {
                visible: devicePanel.bridge.state === "offer"
                Layout.fillWidth: true
                Layout.preferredHeight: implicitHeight
                spacing: 8
                NLButton {
                    visible: !devicePanel.bridge.requestedExtendedDisplay && !devicePanel.bridge.requestedPointer && !devicePanel.bridge.requestedLock && !devicePanel.bridge.requestedWakeSetup && !devicePanel.bridge.requestedAudio && !devicePanel.bridge.requestedStorage
                    text: qsTr("Share screen only")
                    base: devicePanel.app.raised; ink: devicePanel.app.ink
                    stroke: devicePanel.app.divider; focusColor: devicePanel.app.accent
                    onClicked: devicePanel.bridge.approve(false)
                }
                NLButton {
                    objectName: "approveDeviceStorage"
                    text: qsTr("Allow read/write storage access")
                    visible: devicePanel.bridge.requestedStorage
                    base: devicePanel.app.raised; ink: devicePanel.app.ink
                    stroke: devicePanel.app.divider; focusColor: devicePanel.app.accent
                    onClicked: devicePanel.bridge.approve(true)
                }
                NLButton {
                    text: qsTr("Share playback audio")
                    visible: devicePanel.bridge.requestedAudio
                    base: devicePanel.app.raised; ink: devicePanel.app.ink
                    stroke: devicePanel.app.divider; focusColor: devicePanel.app.accent
                    onClicked: devicePanel.bridge.approve(true)
                }
                NLButton {
                    text: qsTr("Allow Wake-on-LAN setup")
                    visible: Qt.platform.os === "windows" && devicePanel.bridge.requestedWakeSetup
                    base: devicePanel.app.raised; ink: devicePanel.app.ink
                    stroke: devicePanel.app.divider; focusColor: devicePanel.app.accent
                    onClicked: devicePanel.bridge.approve(true)
                }
                NLButton {
                    text: Qt.platform.os === "android" ? qsTr("Lock this phone now") : qsTr("Lock this PC now")
                    visible: (Qt.platform.os === "windows" || Qt.platform.os === "android") && devicePanel.bridge.requestedLock
                    base: devicePanel.app.raised; ink: devicePanel.app.ink
                    stroke: devicePanel.app.divider; focusColor: devicePanel.app.accent
                    onClicked: devicePanel.bridge.approve(true)
                }
                NLButton {
                    text: qsTr("Allow touchpad")
                    visible: Qt.platform.os === "windows" && devicePanel.bridge.requestedPointer
                    base: devicePanel.app.raised; ink: devicePanel.app.ink
                    stroke: devicePanel.app.divider; focusColor: devicePanel.app.accent
                    onClicked: devicePanel.bridge.approve(true)
                }
                NLButton {
                    text: qsTr("Allow requested input")
                    visible: devicePanel.bridge.requestedControl
                          && (Qt.platform.os === "windows" || (Qt.platform.os === "android" && devicePanel.bridge.androidInputEnabled))
                    base: devicePanel.app.raised; ink: devicePanel.app.ink
                    stroke: devicePanel.app.divider; focusColor: devicePanel.app.accent
                    onClicked: devicePanel.bridge.approve(true)
                }
            }

            NLButton {
                visible: devicePanel.bridge.state === "androidInputApproval"
                text: qsTr("Review phone control request")
                base: devicePanel.app.raised; ink: devicePanel.app.ink
                stroke: devicePanel.app.divider; focusColor: devicePanel.app.accent
                onClicked: devicePanel.bridge.chooseAndroidInputApp()
            }
            Label {
                visible: devicePanel.bridge.controlling && devicePanel.bridge.androidTarget
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: qsTr("Tap or drag across the screen. Android can block input on protected screens or in unsupported text fields.")
                color: devicePanel.app.hint
            }

            LinkedStorageBrowser {
                Layout.fillWidth: true
                Layout.fillHeight: true
                visible: devicePanel.bridge.state === "storageBrowsing"
                app: devicePanel.app
                bridge: devicePanel.bridge
            }
            Loader {
                Layout.fillWidth: true
                Layout.fillHeight: true
                visible: active
                active: devicePanel.bridge.state === "touchpad"
                sourceComponent: PhoneTouchpad { app: devicePanel.app; bridge: devicePanel.bridge }
            }

            Image {
                id: remoteImage
                objectName: "linkedRemoteImage"
                Layout.fillWidth: true
                Layout.fillHeight: true
                visible: devicePanel.bridge.state === "viewing"
                fillMode: Image.PreserveAspectFit
                source: devicePanel.bridge.imageUrl
                cache: false
                asynchronous: true
                retainWhileLoading: true
                focus: devicePanel.bridge.controlling
                function normalized(point) {
                    if (paintedWidth <= 0 || paintedHeight <= 0) return Qt.point(-1, -1)
                    return Qt.point((point.x - (width - paintedWidth) / 2) / paintedWidth,
                                    (point.y - (height - paintedHeight) / 2) / paintedHeight)
                }
                Keys.onPressed: function(event) {
                    if (!devicePanel.bridge.controlling) return
                    const keys = [Qt.Key_Backspace, Qt.Key_Tab, Qt.Key_Return, Qt.Key_Escape,
                                  Qt.Key_Delete, Qt.Key_Left, Qt.Key_Right, Qt.Key_Up, Qt.Key_Down,
                                  Qt.Key_Home, Qt.Key_End, Qt.Key_PageUp, Qt.Key_PageDown]
                    if (event.key === Qt.Key_Escape) {
                        devicePanel.bridge.stop()
                        event.accepted = true
                        return
                    }
                    const index = keys.indexOf(event.key)
                    if (index >= 0) event.accepted = devicePanel.bridge.key(index)
                }
                TapHandler {
                    enabled: devicePanel.bridge.controlling && remoteImage.paintedWidth > 0
                    onTapped: function(point) {
                        const position = remoteImage.normalized(point.position)
                        if (devicePanel.bridge.tap(position.x, position.y)) remoteImage.forceActiveFocus()
                    }
                }
                DragHandler {
                    id: remoteSwipe
                    target: null
                    enabled: devicePanel.bridge.controlling && devicePanel.bridge.androidTarget
                             && remoteImage.paintedWidth > 0
                    property point swipeStart
                    property point swipeEnd
                    onActiveChanged: {
                        if (active) {
                            swipeStart = remoteImage.normalized(centroid.pressPosition)
                            swipeEnd = remoteImage.normalized(centroid.position)
                        }
                    }
                    onTranslationChanged: {
                        if (active) swipeEnd = remoteImage.normalized(centroid.position)
                    }
                    onGrabChanged: function(transition) {
                        if (transition === PointerDevice.UngrabExclusive && enabled)
                            devicePanel.bridge.androidSwipe(swipeStart.x, swipeStart.y, swipeEnd.x, swipeEnd.y)
                    }
                }
            }
            RowLayout {
                visible: devicePanel.bridge.controlling && devicePanel.bridge.androidTarget
                NLButton {
                    text: qsTr("Back")
                    base: devicePanel.app.raised; ink: devicePanel.app.ink
                    stroke: devicePanel.app.divider; focusColor: devicePanel.app.accent
                    onClicked: devicePanel.bridge.androidNavigate(0)
                }
                NLButton {
                    text: qsTr("Home")
                    base: devicePanel.app.raised; ink: devicePanel.app.ink
                    stroke: devicePanel.app.divider; focusColor: devicePanel.app.accent
                    onClicked: devicePanel.bridge.androidNavigate(1)
                }
                NLButton {
                    text: qsTr("Recents")
                    objectName: "linkedPhoneRecents"
                    base: devicePanel.app.raised; ink: devicePanel.app.ink
                    stroke: devicePanel.app.divider; focusColor: devicePanel.app.accent
                    onClicked: devicePanel.bridge.androidNavigate(2)
                }
            }
            RowLayout {
                visible: devicePanel.bridge.controlling
                Layout.fillWidth: true
                TextField {
                    id: remoteText
                    Layout.fillWidth: true
                    visible: devicePanel.bridge.controlling
                    placeholderText: qsTr("Type on the other device")
                    maximumLength: 160
                    color: devicePanel.app.ink
                    onAccepted: {
                        if (devicePanel.bridge.typeText(text)) clear()
                    }
                }
                NLButton {
                    text: qsTr("Type")
                    base: devicePanel.app.raised; ink: devicePanel.app.ink
                    stroke: devicePanel.app.divider; focusColor: devicePanel.app.accent
                    onClicked: { if (devicePanel.bridge.typeText(remoteText.text)) remoteText.clear() }
                }
            }
            ClipboardToggle {
                visible: devicePanel.pc && devicePanel.bridge.state === "offer" && devicePanel.bridge.requestedClipboard
            }
            Item {
                Layout.fillHeight: true
                visible: !["viewing", "touchpad", "storageBrowsing"].includes(devicePanel.bridge.state)
            }
            Action {
                objectName: "stopDeviceSession"
                text: devicePanel.bridge.state === "offer" ? qsTr("Decline") : qsTr("Stop device session")
                onClicked: { remoteText.clear(); devicePanel.bridge.stop() }
            }
        }
    }
}
