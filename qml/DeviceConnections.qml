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
    property var presenter: null
    property var presenterLink: null
    readonly property bool localPresentation: pc && !!presenter && presenter.available === true
    readonly property bool remotePresentation: android && targetPc && !!presenterLink
    readonly property bool presenting: toolId === "presenter"
    property var driverSetup: null
    property var noticeBridge: null
    property bool healthExpanded: false
    readonly property string healthRoute: !device ? qsTr("No linked device selected.")
        : device.device_disabled ? qsTr("Linked device disabled. Enable it in My Devices.")
        : reachable ? qsTr("Verified Nearby connection")
        : (device.localSessionHint || qsTr("Not reachable on this network"))
    readonly property string healthAccess: !device ? ""
        : Number(device.savedAccessPermissions ?? -1) < 0
            ? qsTr("Local tool permissions not saved. Open Device Settings and save them.")
            : Number(device.savedAccessPermissions) === 0
                ? qsTr("Local tool permissions are disabled. Change them in Device Settings if needed.")
                : qsTr("Local tool permissions saved. Remote permissions are checked when starting a tool.")
    readonly property string healthBackground: !noticeBridge ? ""
        : android ? (noticeBridge.androidDeliveryStatus || qsTr("Background delivery is off. Check Nearline Settings."))
        : qsTr("Background receiving: %1").arg(noticeBridge.backgroundDelivery ? qsTr("On") : qsTr("Off"))
    readonly property string healthMic: !healthExpanded || !windows || !device || device.device_type !== "phone" ? ""
        : !(Number(device.savedAccessPermissions ?? 0) > 0 && (Number(device.savedAccessPermissions) & 2048))
            ? qsTr("Phone microphone access is not enabled on this PC.")
            : (bridge.systemMicOutputs || []).some(row => row.token === bridge.accessSystemMicOutput(selectedId))
                ? qsTr("Saved VB-CABLE microphone route is available.")
                : qsTr("Saved VB-CABLE microphone route is unavailable. Recheck the driver and select CABLE Input in Device Settings.")
    function healthReport() {
        // Never include names, identifiers, IPs, file paths or captured content.
        const match = /\[NL-\d+\]$/.exec(String(recentErrors.length ? recentErrors[0].message : ""))
        return ["Nearline " + Qt.application.version, "Platform: " + platformName,
            "Route: " + (reachable ? "verified" : "unavailable"),
            "Local access saved: " + (!!device && Number(device.savedAccessPermissions ?? -1) >= 0),
            "Background enabled: " + (!!noticeBridge && !!noticeBridge.backgroundDelivery),
            "Last error: " + (match ? match[0] : "none")].join("\n")
    }

    signal pairRequested()
    signal schedulesRequested()
    property string latestError: ""
    property string lastBridgeMessage: ""
    property var recentErrors: []
    readonly property bool bridgeHasError: isDiagnostic(bridge.message)
    property var lastMediaErrors: ({})
    function isDiagnostic(message) {
        return /\[NL-\d+\]$/.test(String(message || "").trim())
    }
    function captureError(message) {
        if (!opened || !isDiagnostic(message) || message === latestError) return
        latestError = message
        recentErrors = [{ message: message, time: Date.now() }].concat(recentErrors).slice(0, 8)
        errorExpiry.restart()
    }
    function captureBridgeErrors() {
        const message = String(bridge.message || "")
        if (message !== lastBridgeMessage) {
            lastBridgeMessage = message
            captureError(message)
        }
        const media = { playback: String(bridge.playbackMessage || ""), microphone: String(bridge.microphoneMessage || ""),
                        storage: storageBridge !== bridge ? String(storageBridge.message || "") : "" }
        for (const key of ["playback", "microphone", "storage"])
            if (media[key] !== lastMediaErrors[key]) captureError(media[key])
        lastMediaErrors = media
    }
    readonly property bool playbackActive: !!bridge.playbackState && bridge.playbackState !== "idle"
    readonly property bool microphoneActive: !!bridge.microphoneState && bridge.microphoneState !== "idle"
    readonly property bool speakerForSelectedPc: playbackActive && bridge.playbackPeer === selectedId
    readonly property bool micForSelectedPc: microphoneActive && bridge.microphonePeer === selectedId
    readonly property bool phoneAudioOpen: toolId === "phonePcAudio"
    function requestPhoneAudio(speaker, mic) {
        if (!android || !targetPc || !reachable) return
        if (speaker && !playbackActive) bridge.requestAudio(selectedId)
        if (mic && !microphoneActive) bridge.requestSystemMic(selectedId)
    }
    Timer { id: errorExpiry; interval: 10000; onTriggered: devicePanel.latestError = "" }
    function dismissError() {
        errorExpiry.stop()
        latestError = ""
    }
    property bool opened: false
    property string selectedId: ""
    property var pairingBridge: null
    signal unpairRequested(string peerId, string name)
    property bool settingsMode: false
    function selectDevice(id) {
        if (selectedId === id) return
        leavePresentation()
        selectedId = id
        toolId = ""
        if (settingsMode || editingAccess) setupAccess()
    }
    property string toolId: ""
    property string platformName: Qt.platform.os
    readonly property bool pc: !["android", "ios"].includes(platformName)
    readonly property bool android: platformName === "android"
    readonly property bool windows: platformName === "windows"
    readonly property bool idle: bridge.state === "idle"
    readonly property var storageBridge: bridge.deviceStorageLane || bridge
    readonly property bool storageActive: storageBridge.state !== "idle"
        && (storageBridge !== bridge || ["storageBrowsing", "storageSharing"].includes(storageBridge.state))
    readonly property bool showingStorage: storageActive && ["storage", "explorerLab"].includes(toolId)
    readonly property bool showingPrimary: !idle && bridge.servingRemoteTool !== true
        && !!toolId && !["storage", "explorerLab", "presenter", "phonePcAudio"].includes(toolId)
    property string backgroundPrimaryTool: ""
    readonly property bool wide: width >= 820
    readonly property var device: (bridge.devices || []).find(item => String(item.device_id) === selectedId) || null
    readonly property bool targetPc: !!device && device.device_type === "pc"
    readonly property bool reachable: !!device && !!device.localSessionAvailable
    readonly property bool viewerTouchpad: android && bridge.state === "viewing"
                                             && bridge.controlling && !bridge.androidTarget
    readonly property bool viewerOrientationAvailable: android && opened && bridge.state === "viewing" && !bridge.androidTarget
    property bool viewerLandscape: false
    onViewerOrientationAvailableChanged: if (!viewerOrientationAvailable) viewerLandscape = false
    onViewerLandscapeChanged: bridge.setViewerLandscape(viewerLandscape)
    Component.onDestruction: if (viewerLandscape) bridge.setViewerLandscape(false)
    property bool editingAccess: false
    property string settingsTargetId: ""
    property int initialAccessDraft: 0
    property string initialMicRoute: ""
    property bool routeDraftTouched: false
    function finishSettings() {
        settingsMode = false
        editingAccess = false
        if (settingsAction.visible) settingsAction.forceActiveFocus()
    }
    function settingsDirty() {
        return accessDraft !== initialAccessDraft || systemMicRouteDraft !== initialMicRoute || routeDraftTouched
    }
    property int accessDraft: 639
    property string systemMicRouteDraft: ""
    property string accessError: ""
    readonly property var accessOptions: [
        { bit: 1, title: qsTr("View this screen") },
        { bit: 2, title: qsTr("Control this device"), requires: 1 },
        { bit: 4, title: qsTr("Sync clipboard (text and images)"), shown: true },
        { bit: 8, title: qsTr("Listen to playback audio") },
        { bit: 16, title: qsTr("Lock this device") },
        { bit: 32, title: qsTr("Read and change local files") },
        { bit: 4096, title: qsTr("Keep this device’s file access when the phone screen is off"), shown: android, requires: 32 },
        { bit: 64, title: qsTr("Use this PC with a phone touchpad and keyboard"), shown: pc },
        { bit: 512, title: qsTr("View an existing extended display"), shown: pc },
        // Unlike the legacy default grants, remote shutdown is always opt-in.
        { bit: 1024, title: qsTr("Allow this phone to shut down this PC"), shown: windows && !!device && device.device_type === "phone" },
        { bit: 2048, title: qsTr("Accept microphone audio from this phone"), shown: windows && !!device && device.device_type === "phone" },
        { bit: 8192, title: qsTr("Allow this phone to control presentations"), shown: windows && !!device && device.device_type === "phone" }
    ]
    function setupAccess() {
        if (!device) return
        const saved = bridge.accessPermissions(selectedId)
        accessDraft = saved < 0 ? (pc ? 639 : 59) : saved
        systemMicRouteDraft = String(bridge.accessSystemMicOutput(selectedId) || "")
        accessError = ""
        settingsTargetId = selectedId
        initialAccessDraft = accessDraft
        initialMicRoute = systemMicRouteDraft
        routeDraftTouched = false
        editingAccess = true
        accessScroll.contentItem.contentY = 0
        settingsBack.forceActiveFocus()
    }
    readonly property var tools: [
        {id:"view", tag:"VIEW", title:qsTr("Screen viewer"), detail:qsTr("Watch the other device without sending input."), tone:"#6da5cf"},
        {id:"control", tag:"CTRL", title:qsTr("Remote control"), detail:qsTr("Type and interact remotely if the other device has enabled it."), tone:"#8b90d9", shown: targetPc || !!device && device.device_type === "phone"},
        {id:"pointer", tag:"PAD", title:qsTr("Phone touchpad"), detail:qsTr("Use this phone as a mouse for your PC."), tone:"#b695d8", shown: android && targetPc},
        {id:"display", tag:"EXT", title:qsTr("Extended display"), detail:qsTr("View one approved extra display from your PC."), tone:"#83a8dc", shown: android && targetPc},
        {id:"storage", tag:"FILE", title:qsTr("Device storage"), detail:qsTr("Browse and manage storage the other device allows."), tone:"#68b6a5"},
        {id:"explorerLab", tag:"LAB", title:qsTr("Phone drive in File Explorer"), detail:qsTr("Mount a linked phone as a temporary Windows drive."), tone:"#68b6a5", shown: windows && !!device && device.device_type === "phone" && bridge.explorerLabAvailable === true},
        {id:"audio", tag:"AUDIO", title:qsTr("Playback audio"), detail:qsTr("Listen to audio from the other device."), tone:"#d19875", shown: !(android && targetPc)},
        {id:"phonePcAudio", tag:"AUDIO", title:qsTr("Phone as PC Speaker & Mic"), detail:qsTr("Hear PC sound and use your phone microphone at the same time."), tone:"#d19875", shown: (android && targetPc) || (windows && !!device && device.device_type === "phone"), local: windows},
        {id:"shutdown", tag:"POWER", title:qsTr("Shut down PC"), detail:qsTr("Ask Windows to shut down without forcing apps closed."), tone:"#c88789", shown: android && targetPc},
        {id:"presenter", tag:"PRES", title:qsTr("Presentation"),
            detail:localPresentation ? qsTr("Present a PDF, photo, video, or audio file on another display.") : qsTr("Control a presentation running on your PC."),
            tone:"#a389d8", shown: localPresentation || remotePresentation, local: localPresentation},
        {id:"lock", tag:"LOCK", title:qsTr("Device lock"), detail:qsTr("Send a lock request to the selected device."), tone:"#c88789", shown: targetPc || !!device && device.canRequestPhoneLock === true}
    ]
    readonly property var visibleTools: tools.filter(item => item.shown !== false && (!!device || item.local))
    readonly property var tool: tools.find(item => item.id === toolId) || null
    visible: opened
    focus: opened
    function open(peerId, mode) {
        if (mode !== undefined) settingsMode = !!mode
        else if (!opened) settingsMode = false
        if (!opened) {
            toolId = ""
            opened = true
            bridge.watchLockStatus(true)
        }
        if (peerId && (bridge.devices || []).some(row => String(row.device_id) === peerId))
            selectedId = peerId
        ensureSelection()
        if (device && (settingsMode || (peerId && reachable && bridge.accessPermissions(selectedId) < 0))) {
            setupAccess()
        } else if (mode === false) {
            editingAccess = false
        }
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
        shutdownConfirmation.close()
        discardSettings.close()
        errorHistory.close()
        dismissError()
        bridge.watchLockStatus(false)
        leavePresentation()
        toolsScroll.contentItem.contentY = 0
        remoteText.clear()
        if (showingPrimary) backgroundPrimaryTool = toolId
        toolId = ""
        editingAccess = false
        opened = false
    }
    function leavePresentation() {
        if (!presenting) return
        if (!localPresentation && presenterLink) presenterLink.disconnectPc()
        toolId = ""
    }
    function back() {
        if (editingAccess) {
            if (settingsDirty()) discardSettings.open()
            else finishSettings()
        } else if (presenting) {
            leavePresentation()
            toolsScroll.contentItem.contentY = 0
        } else if (phoneAudioOpen) {
            toolId = ""
            toolsScroll.contentItem.contentY = 0
        } else if (showingStorage || showingPrimary) {
            if (linkedStorage.visible && linkedStorage.backWithinStorage()) return
            if (showingPrimary) backgroundPrimaryTool = toolId
            toolId = ""
            toolsScroll.contentItem.contentY = 0
        } else close()
    }
    function startTool(id) {
        if (editingAccess) return
        if (!idle && !["presenter", "storage", "explorerLab", "audio", "systemMic", "phonePcAudio"].includes(id)) return
        if (["storage", "explorerLab"].includes(id) && storageActive) return
        if (id === "presenter") {
            if (!localPresentation && (!remotePresentation || !reachable || !presenterLink.connectPc(selectedId))) return
            toolId = id
            toolsScroll.contentItem.contentY = 0
            return
        }
        if (id === "phonePcAudio" && device && (windows || reachable)) {
            toolId = id
            toolsScroll.contentItem.contentY = 0
            return
        }
        if (!device || !reachable) return
        if (id === "shutdown") {
            if (android && targetPc)
                shutdownConfirmation.confirmDevice(selectedId, String(device.device_label || device.device_name || qsTr("this PC")))
            return
        }
        // The media buttons do not navigate or put Device Tools in a busy state.
        if (id === "audio") { if (!playbackActive) bridge.requestAudio(selectedId); return }
        toolId = id
        let sent = false
        switch (id) {
        case "view": sent = bridge.startViewing(selectedId, false); break
        case "control": sent = bridge.startViewing(selectedId, true); break
        case "pointer": sent = bridge.startTouchpad(selectedId); break
        case "display": sent = bridge.requestExtendedDisplay(selectedId); break
        case "storage": sent = bridge.requestStorage(selectedId); break
        case "explorerLab": sent = bridge.mountExplorerLab(selectedId); break
        case "lock": sent = bridge.requestLock(selectedId); break
        }
        if (!sent) toolId = ""
    }
    Connections {
        target: devicePanel.bridge
        function onChanged() {
            devicePanel.captureBridgeErrors()
            if (devicePanel.opened && devicePanel.bridge.state === "idle") {
                devicePanel.ensureSelection()
                devicePanel.backgroundPrimaryTool = ""
                if (!devicePanel.presenting && !devicePanel.phoneAudioOpen && !devicePanel.showingStorage
                        && !["storage", "explorerLab"].includes(devicePanel.toolId)) devicePanel.toolId = ""
            }
        }
    }

    onStorageActiveChanged: {
        if (!storageActive && ["storage", "explorerLab"].includes(toolId)) {
            captureError(String(storageBridge.message || ""))
            toolId = ""
        }
    }

    onSelectedIdChanged: {
        shutdownConfirmation.close()
        if (editingAccess && selectedId !== settingsTargetId) {
            discardSettings.close()
            finishSettings()
        }
    }
    onReachableChanged: if (!reachable) shutdownConfirmation.close()

    Dialog {
        id: shutdownConfirmation
        objectName: "shutdownConfirmation"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: parent ? Math.min(parent.width - 24, 440) : 440
        modal: true
        closePolicy: Popup.CloseOnEscape
        title: qsTr("Shut down this PC?")
        palette.window: devicePanel.app.raised
        palette.windowText: devicePanel.app.ink
        property string targetId: ""
        property string targetName: ""
        function confirmDevice(id, name) {
            targetId = id
            targetName = name
            open()
        }
        onOpened: {
            cancelShutdown.forceActiveFocus()
            expiry.restart()
        }
        onClosed: {
            expiry.stop()
            targetId = ""
            targetName = ""
        }
        Timer { id: expiry; interval: 15000; onTriggered: shutdownConfirmation.close() }
        // A bounded, scrollable confirmation body keeps wrapping out of
        // the dialog's implicit sizing without clipping translated copy.
        contentWidth: Math.max(1, width - leftPadding - rightPadding)
        contentHeight: 98
        contentItem: Flickable {
            id: shutdownCopyViewport
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            contentWidth: width
            contentHeight: shutdownCopy.implicitHeight
            ScrollBar.vertical: ScrollBar { LayoutMirroring.enabled: false; anchors.right: parent.right }
            Copy {
                id: shutdownCopy
                width: Math.max(1, shutdownCopyViewport.width - 12)
                text: qsTr("Ask %1 to shut down now? Windows may stop if an app has unsaved work.").arg(shutdownConfirmation.targetName)
            }
        }
        footer: RowLayout {
            implicitHeight: 44  // Same touch target as both NLButton actions.
            Action {
                id: cancelShutdown
                objectName: "cancelShutdown"
                Layout.fillWidth: true
                text: qsTr("Cancel")
                onClicked: shutdownConfirmation.close()
            }
            Action {
                objectName: "submitShutdown"
                Layout.fillWidth: true
                text: qsTr("Shut down")
                enabled: shutdownConfirmation.opened && devicePanel.opened && devicePanel.idle && devicePanel.reachable
                         && devicePanel.targetPc && shutdownConfirmation.targetId === devicePanel.selectedId
                onClicked: {
                    const id = shutdownConfirmation.targetId
                    shutdownConfirmation.close()
                    devicePanel.bridge.requestShutdown(id)
                }
            }
        }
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

    component CompactCheck: Basic.CheckBox {
        id: clipboardToggle
        Layout.fillWidth: true
        Layout.minimumHeight: 44
        spacing: 9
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
            text: clipboardToggle.text
            font: clipboardToggle.font
            color: clipboardToggle.enabled ? devicePanel.app.ink : devicePanel.app.hint
            wrapMode: Text.WordWrap
            verticalAlignment: Text.AlignVCenter
            leftPadding: clipboardToggle.mirrored ? 0 : clipboardToggle.indicator.width + clipboardToggle.spacing
            rightPadding: clipboardToggle.mirrored ? clipboardToggle.indicator.width + clipboardToggle.spacing : 0
        }
    }
    component ClipboardToggle: CompactCheck {
        objectName: "linkedClipboardToggle"
        text: qsTr("Enable shared clipboard for linked devices")
        checked: devicePanel.bridge.clipboardEnabled
        onToggled: devicePanel.bridge.clipboardEnabled = checked
    }
    component AccessToggle: CompactCheck {
        required property var option
        objectName: "deviceAccess_" + option.bit
        text: option.title
        enabled: !option.requires || !!(devicePanel.accessDraft & option.requires)
        checked: !!(devicePanel.accessDraft & option.bit)
        onToggled: {
            if (checked) devicePanel.accessDraft |= option.bit
            else {
                devicePanel.accessDraft &= ~option.bit
                if (option.bit === 1) devicePanel.accessDraft &= ~2
                if (option.bit === 32) devicePanel.accessDraft &= ~4096
            }
        }
    }

    Popup {
        id: errorHistory
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(480, parent.width - 22)
        height: Math.min(340, parent.height - 22)
        modal: true
        focus: true
        background: Rectangle { radius: 10; color: devicePanel.app.sidebar; border.color: devicePanel.app.divider }
        contentItem: ColumnLayout {
            RowLayout {
                Layout.fillWidth: true
                Copy { Layout.fillWidth: true; text: qsTr("Recent errors"); font.bold: true }
                Action { text: qsTr("Back"); onClicked: errorHistory.close() }
            }
            ListView {
                id: errorRows
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                spacing: 8
                model: devicePanel.recentErrors
                ScrollBar.vertical: ScrollBar { LayoutMirroring.enabled: false; anchors.right: parent.right }
                delegate: Copy {
                    required property var modelData
                    width: errorRows.width - 10
                    text: Qt.formatDateTime(new Date(modelData.time), "HH:mm") + "  " + modelData.message
                    textFormat: Text.PlainText
                }
            }
        }
    }

    Rectangle { anchors.fill: parent; color: devicePanel.app.canvas }

    ColumnLayout {
        id: toolsPage
        visible: !devicePanel.editingAccess
        anchors.fill: parent
        anchors.margins: devicePanel.wide ? 16 : 9
        spacing: 8

        RowLayout {
            Layout.fillWidth: true
            spacing: 9
            Action {
                objectName: "deviceConnectionsBack"
                text: qsTr("Back")
                Accessible.name: devicePanel.idle && devicePanel.toolId ? qsTr("Back to Device Tools") : qsTr("Leave Device Tools")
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
                    text: devicePanel.idle ? (devicePanel.tool ? devicePanel.tool.title : qsTr("Device Tools"))
                          : qsTr("Device session")
                    Accessible.role: Accessible.Heading
                    font.pixelSize: devicePanel.wide ? 21 : 18
                    font.weight: Font.DemiBold
                }
            }
        }

        Rectangle {
            objectName: "deviceDisconnectedBanner"
            visible: !!devicePanel.device && !devicePanel.reachable
            Layout.fillWidth: true
            Layout.maximumWidth: 900
            Layout.alignment: Qt.AlignHCenter
            implicitHeight: disconnectedCopy.implicitHeight + 20
            radius: 10
            color: Qt.tint(devicePanel.app.sidebar, "#36c55855")
            border.color: Qt.tint(devicePanel.app.divider, "#80c55855")
            Copy {
                id: disconnectedCopy
                anchors.fill: parent
                anchors.margins: 10
                verticalAlignment: Text.AlignVCenter
                text: qsTr("%1 is disconnected. Tools that need a connection are unavailable.").arg(
                    devicePanel.device ? (devicePanel.device.device_label || devicePanel.device.device_name || qsTr("The linked device")) : "")
                font.weight: Font.DemiBold
            }
        }

        Rectangle {
            objectName: "deviceErrorBanner"
            visible: devicePanel.latestError.length > 0
            Layout.fillWidth: true
            Layout.maximumWidth: 690
            Layout.alignment: Qt.AlignHCenter
            implicitHeight: errorLine.implicitHeight + 10
            radius: 7
            color: Qt.tint(devicePanel.app.sidebar, "#36c55855")
            border.color: Qt.tint(devicePanel.app.divider, "#80c55855")
            RowLayout {
                id: errorLine
                anchors.fill: parent
                anchors.margins: 5
                Copy {
                    Layout.fillWidth: true
                    text: devicePanel.latestError
                    textFormat: Text.PlainText
                    Accessible.role: Accessible.AlertMessage
                }
                Action {
                    objectName: "dismissDeviceError"
                    text: "×"
                    Accessible.name: qsTr("Dismiss error")
                    onClicked: devicePanel.dismissError()
                }
            }
        }

        Repeater {
            model: [
                { kind: "playback", active: devicePanel.playbackActive, message: devicePanel.bridge.playbackMessage || "" },
                { kind: "microphone", active: devicePanel.microphoneActive, message: devicePanel.bridge.microphoneMessage || "" }
            ]
            delegate: RowLayout {
                required property var modelData
                objectName: "deviceMedia_" + modelData.kind
                Layout.fillWidth: true
                Layout.maximumWidth: 690
                Layout.alignment: Qt.AlignHCenter
                visible: modelData.active
                Muted {
                    Layout.fillWidth: true
                    visible: !devicePanel.isDiagnostic(modelData.message)
                    text: modelData.message
                    textFormat: Text.PlainText
                }
                Action {
                    objectName: "stopMedia_" + modelData.kind
                    text: qsTr("Stop")
                    Accessible.name: modelData.kind === "playback" ? qsTr("Stop Playback Audio") : qsTr("Stop Phone Microphone")
                    onClicked: modelData.kind === "playback" ? devicePanel.bridge.stopPlayback() : devicePanel.bridge.stopMicrophone()
                }
            }
        }

        ScrollView {
            id: toolsScroll
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: !devicePanel.showingStorage && !devicePanel.showingPrimary
            contentWidth: availableWidth
            clip: true
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

            ColumnLayout {
                width: Math.min(900, parent ? parent.width : 900)
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: 8
                Rectangle {
                    Layout.fillWidth: true
                    visible: !devicePanel.presenting
                    implicitHeight: deviceHeader.implicitHeight + 16
                    color: devicePanel.app.sidebar
                    border.color: devicePanel.app.divider
                    radius: 13
                    ColumnLayout {
                        id: deviceHeader
                        anchors.fill: parent
                        anchors.margins: 8
                        spacing: 5
                        Copy { Layout.fillWidth: true; text: qsTr("Linked device"); font.bold: true }
                        TabBar {
                            id: deviceTabs
                            objectName: "deviceConnectionsTabs"
                            Layout.fillWidth: true
                            visible: count > 0
                            currentIndex: (devicePanel.bridge.devices || []).findIndex(device => String(device.device_id) === devicePanel.selectedId)
                            background: Rectangle { radius: 6; color: devicePanel.app.sidebar }
                            Accessible.name: qsTr("Linked devices")
                            Repeater {
                                model: devicePanel.bridge.devices || []
                                delegate: TabButton {
                                    id: deviceTab
                                    required property var modelData
                                    readonly property string deviceId: String(modelData.device_id)
                                    objectName: "linkedDeviceTab_" + deviceId
                                    readonly property bool chosen: devicePanel.selectedId === deviceId
                                    width: Math.min(205, Math.max(108, implicitWidth))
                                    text: String(modelData.device_label || modelData.device_name)
                                    Accessible.name: text + ", " + (modelData.device_disabled ? qsTr("Disabled")
                                        : modelData.localSessionAvailable ? qsTr("Nearby") : qsTr("Not nearby"))
                                    onClicked: devicePanel.selectDevice(deviceId)
                                    contentItem: RowLayout {
                                        spacing: 5
                                        Rectangle {
                                            implicitWidth: 7
                                            implicitHeight: 7
                                            radius: 4
                                            color: deviceTab.modelData.device_disabled ? "#d28f95"
                                                : deviceTab.modelData.localSessionAvailable
                                                    ? devicePanel.app.accent : devicePanel.app.hint
                                        }
                                        Label {
                                            Layout.fillWidth: true
                                            text: deviceTab.text
                                            color: devicePanel.app.ink
                                            font.bold: deviceTab.chosen
                                            elide: Text.ElideRight
                                            verticalAlignment: Text.AlignVCenter
                                        }
                                    }
                                    background: Rectangle {
                                        radius: 6
                                        color: deviceTab.chosen || deviceTab.hovered
                                            ? devicePanel.app.raised : devicePanel.app.sidebar
                                        border.color: deviceTab.chosen || deviceTab.activeFocus
                                            ? devicePanel.app.accent : devicePanel.app.divider
                                    }
                                }
                            }
                        }
                        Muted {
                            Layout.fillWidth: true
                            text: !devicePanel.device ? qsTr("Pair another device in My Devices. It will appear here.")
                                : devicePanel.device.device_disabled ? qsTr("Temporarily disabled")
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
                        Action {
                            id: settingsAction
                            objectName: "editTrustedDeviceAccess"
                            visible: !!devicePanel.device && !devicePanel.toolId
                            text: qsTr("Device Settings")
                            onClicked: devicePanel.setupAccess()
                        }
                    }
                }
                Muted {
                    Layout.fillWidth: true
                    text: devicePanel.bridge.message || ""
                    visible: !devicePanel.presenting && !devicePanel.bridgeHasError && text.length > 0
                }
                Muted {
                    Layout.fillWidth: true
                    visible: !devicePanel.toolId && !!devicePanel.device
                    text: qsTr("Choose a tool. Access follows the permissions saved on the other device.")
                }
                Rectangle {
                    Layout.fillWidth: true
                    visible: !devicePanel.toolId && !!devicePanel.device
                    implicitHeight: healthContent.implicitHeight + 12
                    radius: 7
                    color: devicePanel.app.sidebar
                    border.color: devicePanel.app.divider
                    ColumnLayout {
                        id: healthContent
                        anchors.fill: parent
                        anchors.margins: 6
                        spacing: 4
                        RowLayout {
                            Layout.fillWidth: true
                            Action {
                                objectName: "connectionHealthToggle"
                                text: devicePanel.healthExpanded ? qsTr("Connection health −") : qsTr("Connection health +")
                                onClicked: devicePanel.healthExpanded = !devicePanel.healthExpanded
                            }
                            Item { Layout.fillWidth: true }
                            Action {
                                visible: devicePanel.healthExpanded && !!devicePanel.noticeBridge
                                text: qsTr("Copy diagnostics")
                                onClicked: devicePanel.noticeBridge.copyText(devicePanel.healthReport())
                            }
                        }
                        Muted { Layout.fillWidth: true; visible: devicePanel.healthExpanded; text: devicePanel.healthRoute }
                        Muted { Layout.fillWidth: true; visible: devicePanel.healthExpanded; text: devicePanel.healthAccess }
                        Muted { Layout.fillWidth: true; visible: devicePanel.healthExpanded && devicePanel.healthBackground.length > 0; text: devicePanel.healthBackground }
                        Muted { Layout.fillWidth: true; visible: devicePanel.healthMic.length > 0; text: devicePanel.healthMic }
                        Muted {
                            Layout.fillWidth: true
                            visible: devicePanel.healthExpanded && devicePanel.windows
                            text: qsTr("For audio and driver readiness, open Device Settings and select the playback or microphone route.")
                        }
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    visible: !devicePanel.toolId && (devicePanel.storageActive || !devicePanel.idle)
                    Muted {
                        Layout.fillWidth: true
                        text: devicePanel.storageActive
                            ? (devicePanel.storageBridge.servingRemoteTool === true ? qsTr("A linked device is accessing this storage.") : qsTr("A storage session is open."))
                            : (devicePanel.bridge.servingRemoteTool === true ? qsTr("A linked device is using this device.") : qsTr("A remote tool is still running."))
                    }
                    Action {
                        objectName: "resumeBackgroundDeviceTool"
                        visible: devicePanel.storageActive && devicePanel.storageBridge.servingRemoteTool !== true
                            || !devicePanel.idle && !!devicePanel.backgroundPrimaryTool
                        text: qsTr("Resume")
                        onClicked: {
                            if (devicePanel.storageActive && devicePanel.storageBridge.servingRemoteTool !== true)
                                devicePanel.toolId = "storage"
                            else devicePanel.toolId = devicePanel.backgroundPrimaryTool
                        }
                    }
                    Action {
                        visible: devicePanel.storageActive
                        text: qsTr("Stop storage")
                        onClicked: devicePanel.storageBridge.stop()
                    }
                    Action {
                        visible: !devicePanel.idle
                        text: qsTr("Stop remote tool")
                        onClicked: devicePanel.bridge.stop()
                    }
                }
                Action {
                    objectName: "openLinkedClipboard"
                    Layout.alignment: Qt.AlignLeft
                    visible: !devicePanel.toolId && devicePanel.bridge.clipboardEnabled
                    text: qsTr("Send clipboard")
                    onClicked: devicePanel.app.openLinkedClipboard()
                }
                GridLayout {
                    objectName: "deviceToolsGrid"
                    Layout.fillWidth: true
                    visible: !devicePanel.toolId && devicePanel.visibleTools.length > 0
                    columns: devicePanel.wide ? 3 : devicePanel.width >= 555 ? 2 : 1
                    uniformCellWidths: true
                    uniformCellHeights: true
                    columnSpacing: 7
                    rowSpacing: 6
                    Repeater {
                        model: devicePanel.visibleTools
                        Button {
                            id: toolCard
                            required property var modelData
                            objectName: "deviceTool_" + modelData.id
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            Layout.preferredWidth: 1
                            Layout.fillHeight: true
                            padding: 7
                            implicitHeight: Math.max(devicePanel.android ? 48 : 40, implicitContentHeight + 2 * padding)
                            hoverEnabled: true
                            Accessible.name: modelData.title
                            Accessible.description: modelData.detail + (enabled ? "" : " " +
                                (devicePanel.reachable ? qsTr("This tool already has an active session.") : qsTr("Requires a connected device.")))
                            enabled: (!!modelData.local || devicePanel.reachable)
                                     && (devicePanel.idle || ["presenter", "storage", "explorerLab", "audio", "systemMic", "phonePcAudio"].includes(modelData.id))
                                     && (!["storage", "explorerLab"].includes(modelData.id) || !devicePanel.storageActive)
                                     && (modelData.id !== "audio" || !devicePanel.playbackActive)
                            opacity: enabled ? 1 : 0.62
                            onClicked: devicePanel.startTool(modelData.id)
                            background: Rectangle {
                                color: toolCard.hovered || toolCard.down ? devicePanel.app.tone : devicePanel.app.sidebar
                                border.color: toolCard.visualFocus ? devicePanel.app.accent : devicePanel.app.divider
                                border.width: toolCard.visualFocus ? 2 : 1
                                radius: 12
                            }
                            contentItem: ColumnLayout {
                                spacing: 3
                                Badge { label: toolCard.modelData.tag; tint: toolCard.modelData.tone }
                                Copy {
                                    Layout.fillWidth: true
                                    text: toolCard.modelData.title
                                    font.weight: Font.DemiBold
                                }
                                Muted { Layout.fillWidth: true; text: toolCard.modelData.detail; font.pixelSize: 12 }
                                Item { Layout.fillHeight: true }
                            }
                        }
                    }
                }
                Flow {
                    visible: !devicePanel.toolId
                    Layout.fillWidth: true
                    Layout.preferredHeight: implicitHeight
                    spacing: 6
                    Action {
                        objectName: "deviceToolsSchedulesButton"
                        text: qsTr("Scheduled device actions")
                        width: Math.min(implicitWidth, parent.width)
                        onClicked: devicePanel.schedulesRequested()
                    }
                    Action {
                        text: qsTr("Recent errors")
                        enabled: devicePanel.recentErrors.length > 0
                        onClicked: errorHistory.open()
                    }
                }
                ColumnLayout {
                    objectName: "phoneAsPcSpeakerMic"
                    Layout.fillWidth: true
                    visible: devicePanel.phoneAudioOpen
                    spacing: 8
                    Copy {
                        Layout.fillWidth: true
                        text: qsTr("Phone as PC Speaker & Mic")
                        font.bold: true
                    }
                    Muted {
                        Layout.fillWidth: true
                        text: devicePanel.windows
                            ? qsTr("Save both permissions and choose separate playback and microphone routes on this PC. Start the microphone on the paired phone.")
                            : qsTr("The PC needs separate Windows audio routes. Use headphones if your phone’s speaker feeds back into the microphone.")
                    }
                    Action {
                        visible: devicePanel.windows
                        text: qsTr("Configure Windows audio routes")
                        onClicked: devicePanel.setupAccess()
                    }
                    Action {
                        objectName: "enablePhoneSpeakerAndMic"
                        visible: devicePanel.android
                        enabled: devicePanel.reachable && !devicePanel.playbackActive && !devicePanel.microphoneActive
                        text: qsTr("Enable speaker and microphone")
                        onClicked: devicePanel.requestPhoneAudio(true, true)
                    }
                    Action {
                        objectName: "stopPhoneSpeakerAndMic"
                        visible: devicePanel.android && devicePanel.speakerForSelectedPc && devicePanel.micForSelectedPc
                        text: qsTr("Stop both")
                        onClicked: {
                            devicePanel.bridge.stopPlayback()
                            devicePanel.bridge.stopMicrophone()
                        }
                    }
                    Switch {
                        objectName: "phonePcSpeakerSwitch"
                        visible: devicePanel.android
                        text: qsTr("Speaker · Hear PC sound on this phone")
                        palette.windowText: devicePanel.app.ink
                        checked: devicePanel.speakerForSelectedPc
                        enabled: devicePanel.speakerForSelectedPc || (devicePanel.reachable && !devicePanel.playbackActive)
                        onToggled: {
                            if (devicePanel.speakerForSelectedPc) devicePanel.bridge.stopPlayback()
                            else devicePanel.requestPhoneAudio(true, false)
                            checked = Qt.binding(() => devicePanel.speakerForSelectedPc)
                        }
                    }
                    Muted {
                        Layout.fillWidth: true
                        objectName: "phonePlaybackStatus"
                        visible: devicePanel.android && !devicePanel.isDiagnostic(devicePanel.bridge.playbackMessage)
                        text: devicePanel.bridge.playbackMessage || qsTr("Speaker off")
                        textFormat: Text.PlainText
                    }
                    Switch {
                        objectName: "phonePcMicSwitch"
                        visible: devicePanel.android
                        text: qsTr("Microphone · Speak through this phone on the PC")
                        palette.windowText: devicePanel.app.ink
                        checked: devicePanel.micForSelectedPc
                        enabled: devicePanel.micForSelectedPc || (devicePanel.reachable && !devicePanel.microphoneActive)
                        onToggled: {
                            if (devicePanel.micForSelectedPc) devicePanel.bridge.stopMicrophone()
                            else devicePanel.requestPhoneAudio(false, true)
                            checked = Qt.binding(() => devicePanel.micForSelectedPc)
                        }
                    }
                    Muted {
                        Layout.fillWidth: true
                        objectName: "phoneMicrophoneStatus"
                        visible: devicePanel.android && !devicePanel.isDiagnostic(devicePanel.bridge.microphoneMessage)
                        text: devicePanel.bridge.microphoneMessage || qsTr("Microphone off")
                        textFormat: Text.PlainText
                    }
                    Action {
                        visible: devicePanel.android
                        text: qsTr("Back to device tools")
                        onClicked: devicePanel.back()
                    }
                }
                Loader {
                    Layout.fillWidth: true
                    objectName: "presentationHostPage"
                    active: devicePanel.presenting && devicePanel.localPresentation
                    visible: active
                    sourceComponent: PresenterHost {
                        app: devicePanel.app
                        host: devicePanel.presenter
                    }
                }
                Loader {
                    objectName: "presentationPhonePage"
                    Layout.fillWidth: true
                    active: devicePanel.presenting && devicePanel.remotePresentation
                    visible: active
                    sourceComponent: PresenterPhone { app: devicePanel.app; link: devicePanel.presenterLink }
                }

            }
        }

        ColumnLayout {
            objectName: "deviceStorageStage"
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: devicePanel.showingStorage
            spacing: 10
            Muted {
                Layout.fillWidth: true
                text: devicePanel.storageBridge.message || ""
                visible: text.length > 0 && !devicePanel.isDiagnostic(text)
                textFormat: Text.PlainText
            }
            Muted {
                Layout.fillWidth: true
                visible: devicePanel.toolId === "explorerLab"
                text: qsTr("WinFsp - Windows File System Proxy, Copyright (C) Bill Zissimopoulos.")
            }
            LinkedStorageBrowser {
                id: linkedStorage
                Layout.fillWidth: true
                Layout.fillHeight: true
                visible: devicePanel.showingStorage && devicePanel.storageBridge.state === "storageBrowsing" && devicePanel.toolId !== "explorerLab"
                app: devicePanel.app
                peerLabel: {
                    const peer = (devicePanel.bridge.devices || []).find(item => String(item.device_id) === devicePanel.storageBridge.sessionDeviceId) || devicePanel.device
                    return peer ? String(peer.device_label || peer.device_name || "") : ""
                }
                bridge: devicePanel.storageBridge
            }
            Action {
                text: qsTr("Stop storage")
                onClicked: devicePanel.storageBridge.stop()
            }
        }
        ColumnLayout {
            objectName: "deviceSessionStage"
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: devicePanel.showingPrimary
            spacing: 10
            Muted {
                Layout.fillWidth: true
                text: devicePanel.bridge.message || ""
                textFormat: Text.PlainText
                visible: !devicePanel.bridgeHasError && text.length > 0
            }
            Label {
                visible: devicePanel.bridge.controlling && devicePanel.bridge.androidTarget
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: qsTr("Tap or drag across the screen. Android can block input on protected screens or in unsupported text fields.")
                color: devicePanel.app.hint
            }

            Loader {
                Layout.fillWidth: true
                Layout.fillHeight: true
                visible: active
                active: devicePanel.bridge.state === "touchpad"
                sourceComponent: PhoneTouchpad { app: devicePanel.app; bridge: devicePanel.bridge }
            }

            RowLayout {
                Layout.fillWidth: true
                visible: devicePanel.bridge.state !== "touchpad"
                Action {
                    visible: devicePanel.viewerOrientationAvailable
                    text: devicePanel.viewerLandscape ? qsTr("Auto-rotate") : qsTr("Landscape")
                    Accessible.description: qsTr("Change orientation for this screen viewer only")
                    onClicked: devicePanel.viewerLandscape = !devicePanel.viewerLandscape
                }
                Action {
                    objectName: "stopDeviceSession"
                    text: qsTr("Stop device session")
                    onClicked: { remoteText.clear(); devicePanel.bridge.stop() }
                }
            }

            GridLayout {
                id: viewerGrid
                objectName: "linkedViewerGrid"
                Layout.fillWidth: true
                Layout.fillHeight: true
                visible: devicePanel.bridge.state === "viewing"
                readonly property bool beside: devicePanel.viewerTouchpad && width >= 600
                columns: beside ? 2 : 1
                rowSpacing: 4
                columnSpacing: 8

                Image {
                    id: remoteImage
                    objectName: "linkedRemoteImage"
                    Layout.row: 0
                    Layout.column: 0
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
                    TouchpadGesture {
                        anchors.fill: parent
                        visible: devicePanel.viewerTouchpad
                        enabled: devicePanel.viewerTouchpad
                        bridge: devicePanel.bridge
                        pointerGain: viewerPad.item ? viewerPad.item.pointerGain : 1.0
                        scrollGain: viewerPad.item ? viewerPad.item.scrollGain : 1.0
                        dragGesture: viewerPad.item ? viewerPad.item.dragGesture : true
                    }
                    TapHandler {
                        enabled: !devicePanel.viewerTouchpad && devicePanel.bridge.controlling && remoteImage.paintedWidth > 0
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
                Loader {
                    id: viewerPad
                    Layout.row: viewerGrid.beside ? 0 : 1
                    Layout.column: viewerGrid.beside ? 1 : 0
                    Layout.fillWidth: !viewerGrid.beside
                    Layout.preferredWidth: viewerGrid.beside ? 236 : -1
                    Layout.alignment: Qt.AlignTop
                    visible: active
                    active: devicePanel.viewerTouchpad
                    sourceComponent: PhoneTouchpad {
                        app: devicePanel.app; bridge: devicePanel.bridge; controlsOnly: true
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
                visible: devicePanel.bridge.controlling && !devicePanel.viewerTouchpad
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
            Item {
                Layout.fillHeight: true
                visible: !["viewing", "touchpad", "storageBrowsing"].includes(devicePanel.bridge.state)
            }
        }
    }

    Popup {
        id: discardSettings
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(380, parent.width - 24)
        modal: true
        focus: true
        background: Rectangle { radius: 10; color: devicePanel.app.sidebar; border.color: devicePanel.app.divider }
        contentItem: ColumnLayout {
            Copy { Layout.fillWidth: true; text: qsTr("Discard unsaved permission changes?") }
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                Action { text: qsTr("Keep editing"); onClicked: discardSettings.close() }
                Action {
                    text: qsTr("Discard")
                    onClicked: { discardSettings.close(); devicePanel.finishSettings() }
                }
            }
        }
    }

    // The Settings layer never destroys or closes the Tools page underneath.
    Rectangle {
        id: settingsLayer
        objectName: "deviceSettingsPage"
        anchors.fill: parent
        color: devicePanel.app.canvas
        visible: devicePanel.editingAccess
        z: 5
        ColumnLayout {
            anchors.fill: parent
            anchors.margins: devicePanel.wide ? 16 : 9
            spacing: 6
            RowLayout {
                Layout.fillWidth: true
                Action {
                    id: settingsBack
                    objectName: "deviceSettingsBack"
                    text: qsTr("Back")
                    Accessible.name: qsTr("Back to Device Tools (discard unsaved permission changes)")
                    onClicked: devicePanel.back()
                }
                Copy {
                    Layout.fillWidth: true
                    text: qsTr("Device Settings")
                    font.pixelSize: 20
                    font.bold: true
                    Accessible.role: Accessible.Heading
                }
            }
            ScrollView {
                id: accessScroll
                Layout.fillWidth: true
                Layout.fillHeight: true
                contentWidth: availableWidth
                clip: true
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                ScrollBar.vertical: ScrollBar { LayoutMirroring.enabled: false; anchors.right: parent.right }
                ColumnLayout {
                    width: Math.max(1, accessScroll.availableWidth)
                    spacing: 5
                        Copy {
                            Layout.fillWidth: true
                            visible: !!devicePanel.device
                            text: devicePanel.device ? qsTr("Original name: %1 · Device ID: %2")
                                .arg(devicePanel.device.device_name).arg(devicePanel.device.device_suffix || "") : ""
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            visible: devicePanel.pc && !!devicePanel.pairingBridge && !!devicePanel.device
                            TextField {
                                id: nicknameField
                                Layout.fillWidth: true
                                maximumLength: 60
                                placeholderText: qsTr("Device nickname")
                                text: devicePanel.device ? devicePanel.device.device_nickname || "" : ""
                                color: devicePanel.app.ink
                                placeholderTextColor: devicePanel.app.hint
                                background: Rectangle {
                                    radius: 6
                                    color: devicePanel.app.raised
                                    border.color: nicknameField.activeFocus ? devicePanel.app.accent : devicePanel.app.divider
                                }
                            }
                            Action {
                                text: qsTr("Save name")
                                onClicked: if (!devicePanel.pairingBridge.setDeviceNickname(devicePanel.selectedId, nicknameField.text))
                                    devicePanel.accessError = qsTr("Could not save this device name.")
                            }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            visible: !!devicePanel.pairingBridge && !!devicePanel.device
                            Action {
                                visible: devicePanel.pc
                                text: devicePanel.device && devicePanel.device.device_disabled ? qsTr("Reactivate") : qsTr("Disable")
                                onClicked: if (!devicePanel.pairingBridge.setDeviceDisabled(
                                        devicePanel.selectedId, !devicePanel.device.device_disabled))
                                    devicePanel.accessError = qsTr("Could not change this device’s status.")
                            }
                            Action {
                                text: qsTr("Unpair")
                                onClicked: devicePanel.unpairRequested(devicePanel.selectedId, devicePanel.device.device_label)
                            }
                        }
                        Copy { Layout.fillWidth: true; text: qsTr("What this linked device may do"); font.bold: true }
                        Muted {
                            Layout.fillWidth: true
                            text: qsTr("Save once to enable these tools without another Nearline prompt. You can change or revoke access here. Your operating system may still ask for permission.")
                        }

                    GridLayout {
                        Layout.fillWidth: true
                        columns: devicePanel.wide ? 2 : 1
                        columnSpacing: 14
                        rowSpacing: 4
                        uniformCellWidths: true
                        ColumnLayout {
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            Layout.alignment: Qt.AlignTop
                            spacing: 2
                        Copy { Layout.fillWidth: true; text: qsTr("Screen, control and files"); font.bold: true }
                        Repeater {
                            model: devicePanel.accessOptions.filter(option => option.shown !== false && ![8, 512, 2048, 8192].includes(option.bit))
                            AccessToggle {
                                required property var modelData
                                option: modelData
                            }
                        }
                        ClipboardToggle {}
                        Action {
                            visible: devicePanel.android
                            text: qsTr("Android input settings")
                            onClicked: devicePanel.bridge.openAndroidInputSettings()
                        }
                        Action {
                            visible: devicePanel.android
                            text: devicePanel.bridge.androidLockAllowed ? qsTr("Disable Android lock permission") : qsTr("Enable Android lock permission")
                            onClicked: devicePanel.bridge.setAndroidLockPermission(!devicePanel.bridge.androidLockAllowed)
                        }
                        Muted {
                            Layout.fillWidth: true
                            visible: devicePanel.android && !!(devicePanel.accessDraft & 4096)
                            text: qsTr("An already-open session can still read and change shared files while the screen is off, even if Android locks. Start while unlocked. Requires Background delivery and its notification. To end access, stop the session or turn the screen on to the lock screen.")
                        }
                        Item { Layout.fillHeight: true }

                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            Layout.alignment: Qt.AlignTop
                            spacing: 2
                        Copy { Layout.fillWidth: true; text: qsTr("Audio and presentation"); font.bold: true }
                        AccessToggle {
                            option: devicePanel.accessOptions.find(row => row.bit === 8)
                            visible: option.shown !== false
                        }
                        NLComboBox {
                            theme: devicePanel.app
                            id: savedPlaybackPicker
                            Layout.fillWidth: true
                            visible: devicePanel.windows && !!(devicePanel.accessDraft & 8)
                            model: devicePanel.windows && devicePanel.editingAccess
                                ? [{ label: qsTr("Follow the Windows playback default"), token: "" }].concat(devicePanel.bridge.windowsPlaybackDevices || [])
                                : []
                            textRole: "label"
                            valueRole: "token"
                            currentIndex: model.findIndex(row => row.token === devicePanel.bridge.accessPlaybackOutput(devicePanel.selectedId))
                            displayText: currentIndex < 0 ? qsTr("Choose an available Windows playback output") : currentText
                            onActivated: devicePanel.routeDraftTouched = true
                            Accessible.name: qsTr("Windows playback output to send to this device")
                        }
                        Muted {
                            Layout.fillWidth: true
                            visible: savedPlaybackPicker.visible
                            text: qsTr("For calls, choose the same output in the Windows calling app. To also use the phone mic, playback must use a separate device from its VB-CABLE route.")
                        }
                        AccessToggle {
                            option: devicePanel.accessOptions.find(row => row.bit === 2048)
                            visible: option.shown !== false
                        }
                        NLComboBox {
                            theme: devicePanel.app
                            id: savedMicPicker
                            objectName: "systemMicRoutePicker"
                            Layout.fillWidth: true
                            visible: devicePanel.windows && !!(devicePanel.accessDraft & 2048) && count > 0
                            model: devicePanel.windows && devicePanel.editingAccess ? (devicePanel.bridge.systemMicOutputs || []) : []
                            textRole: "label"
                            valueRole: "token"
                            currentIndex: {
                                const selected = model.findIndex(row => row.token === devicePanel.systemMicRouteDraft)
                                return selected < 0 && !devicePanel.systemMicRouteDraft && model.length === 1 ? 0 : selected
                            }
                            onActivated: index => { devicePanel.systemMicRouteDraft = model[index].token }
                            displayText: currentIndex < 0 ? qsTr("Choose where Nearline sends the phone mic") : currentText
                            Accessible.name: qsTr("VB-CABLE playback destination for the phone microphone")
                        }
                        Muted {
                            Layout.fillWidth: true
                            visible: devicePanel.windows && !!(devicePanel.accessDraft & 2048)
                            text: savedMicPicker.count === 0
                                ? qsTr("Nearline could not verify an active VB-CABLE playback device. In Windows Sound, check that CABLE Input is enabled under Output, then recheck. CABLE Output under Input is not enough.")
                                : qsTr("Nearline sends the phone mic to CABLE Input (playback). In your calling app, choose CABLE Output as the microphone. Nearline does not change Windows defaults.")
                        }
                        Loader {
                            Layout.fillWidth: true
                            active: devicePanel.windows && devicePanel.driverSetup !== null && devicePanel.editingAccess
                                && ((!!(devicePanel.accessDraft & 2048) && savedMicPicker.count === 0)
                                    || (!!(devicePanel.accessDraft & 8) && savedPlaybackPicker.count <= 1))
                            visible: active && item !== null
                            sourceComponent: DriverSetupPanel {
                                app: devicePanel.app
                                backend: devicePanel.driverSetup
                            }
                        }
                        Connections {
                            target: devicePanel.driverSetup
                            function onChanged() {
                                if (devicePanel.editingAccess && !devicePanel.driverSetup.busy)
                                    devicePanel.bridge.refreshSystemMicOutputs()
                            }
                        }
                        Flow {
                            Layout.fillWidth: true
                            Layout.preferredHeight: implicitHeight
                            visible: devicePanel.windows && !!(devicePanel.accessDraft & 2048)
                            spacing: 5
                        Action {
                            objectName: "recheckSystemMicRoutes"
                            width: Math.min(implicitWidth, parent.width)
                            text: qsTr("Recheck VB-CABLE playback devices")
                            onClicked: devicePanel.bridge.refreshSystemMicOutputs()
                        }
                        Action {
                            width: Math.min(implicitWidth, parent.width)
                            text: qsTr("Open Windows sound settings")
                            onClicked: devicePanel.bridge.openSystemSoundSettings()
                        }
                        }
                        AccessToggle {
                            option: devicePanel.accessOptions.find(row => row.bit === 512)
                            visible: option.shown !== false
                        }
                        NLComboBox {
                            theme: devicePanel.app
                            id: savedDisplayPicker
                            Layout.fillWidth: true
                            visible: devicePanel.pc && !!(devicePanel.accessDraft & 512) && count > 0
                            model: devicePanel.pc && devicePanel.editingAccess ? devicePanel.bridge.availableExtendedDisplays() : []
                            textRole: "label"
                            valueRole: "token"
                            currentIndex: model.findIndex(row => row.token === devicePanel.bridge.accessDisplay(devicePanel.selectedId))
                            displayText: currentIndex < 0 ? qsTr("Choose an extended display") : currentText
                            onActivated: devicePanel.routeDraftTouched = true
                            Accessible.name: qsTr("Extended display to share")
                            palette.text: devicePanel.app.ink
                            palette.buttonText: devicePanel.app.ink
                            palette.base: devicePanel.app.sidebar
                            palette.button: devicePanel.app.raised
                            palette.highlight: devicePanel.app.accent
                            palette.highlightedText: devicePanel.app.accentInk
                        }
                        AccessToggle {
                            option: devicePanel.accessOptions.find(row => row.bit === 8192)
                            visible: option.shown !== false
                        }
                        Item { Layout.fillHeight: true }

                        }
                    }
                }
            }
            Muted { Layout.fillWidth: true; visible: text.length > 0; text: devicePanel.accessError }
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                Action { text: qsTr("Cancel"); onClicked: devicePanel.finishSettings() }
                        Primary {
                            objectName: "saveTrustedDeviceAccess"
                            text: qsTr("Save permissions")
                            onClicked: {
                                const token = savedDisplayPicker.visible && savedDisplayPicker.currentIndex >= 0
                                    ? savedDisplayPicker.currentValue : ""
                                const wantsMic = devicePanel.windows && !!(devicePanel.accessDraft & 2048)
                                if (wantsMic && (savedMicPicker.currentIndex < 0
                                        || !devicePanel.bridge.setAccessSystemMicOutput(devicePanel.selectedId, savedMicPicker.currentValue))) {
                                    devicePanel.accessError = savedMicPicker.count === 0
                                        ? qsTr("Microphone access was not saved: Nearline cannot verify CABLE Input on this PC. Check the playback device or turn off microphone access to save the other permissions.")
                                        : qsTr("Microphone access was not saved. Choose an available VB-CABLE playback device and try again.")
                                    return
                                }
                                if (savedPlaybackPicker.visible && (savedPlaybackPicker.currentIndex < 0
                                        || !devicePanel.bridge.setAccessPlaybackOutput(devicePanel.selectedId, savedPlaybackPicker.currentValue))) {
                                    devicePanel.accessError = qsTr("Choose an available Windows playback output.")
                                    return
                                }
                                if (!devicePanel.bridge.setAccessDisplay(devicePanel.selectedId, token)
                                        || !devicePanel.bridge.setAccessPermissions(devicePanel.selectedId, devicePanel.accessDraft)) {
                                    devicePanel.accessError = qsTr("Could not save access settings. Check the pairing and try again.")
                                    return
                                }
                                devicePanel.finishSettings()
                            }
                        }
            }
        }
    }
}
