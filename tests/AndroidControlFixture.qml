import QtQuick
import "../qml"

Window {
    id: win
    visible: true
    width: 650
    height: 600
    property string savedMicRoute: ""
    property bool micRouteAvailable: true
    property int tapCount: 0
    property int swipeCount: 0
    property int navigation: -1
    property bool enabledInput: true
    property alias clipboardEnabled: recorder.clipboardEnabled
    property alias stage: recorder.state
    property alias playbackStage: recorder.playbackState
    property alias microphoneStage: recorder.microphoneState
    property alias deviceRows: recorder.devices
    property alias offeredStorage: recorder.requestedStorage
    property int actions: 0
    property int shutdownRequests: 0
    property int savedAccess: -1
    property string savedPlaybackRoute: ""
    property string target: ""
    property alias microphoneMessage: recorder.microphoneMessage
    property var toastEntries: []
    QtObject {
        id: theme
        property real width: win.width
        property real height: win.height
        property color canvas: "#15161a"
        property color raised: "#20242c"
        property color sidebar: "#17181c"
        property color tone: "#212630"
        property color divider: "#535962"
        property color ink: "#ffffff"
        property color hint: "#dddddd"
        property color accent: "#89c9fa"
        property color accentInk: "#000000"
    }
    QtObject {
        id: recorder
        signal changed()
        onStateChanged: changed()
        onDevicesChanged: changed()
        property string state: "viewing"
        property string message: ""
        property bool androidTarget: true
        property bool androidInputEnabled: true
        property bool controlling: win.enabledInput
        property bool requestedControl: false
        property bool requestedExtendedDisplay: false
        property bool requestedClipboard: false
        property bool requestedStorage: false
        property bool requestedAudio: false
        property string playbackState: "idle"
        property string playbackMessage: "Listening to playback audio"
        property string microphoneState: "idle"
        property string microphoneMessage: "Phone microphone active"
        onPlaybackStateChanged: changed()
        onMicrophoneStateChanged: changed()
        onMicrophoneMessageChanged: changed()
        property string playbackPeer: ""
        property string microphonePeer: ""
        function requestAudio(id) { playbackPeer = id; playbackState = "audioListening"; return true }
        function requestSystemMic(id) { microphonePeer = id; microphoneState = "systemMicSending"; return true }
        function stopPlayback() { playbackState = "idle"; playbackPeer = "" }
        function stopMicrophone() { microphoneState = "idle"; microphonePeer = "" }
        property bool requestedWakeSetup: false
        property bool requestedLock: false
        property bool requestedPointer: false
        property bool clipboardEnabled: false
        property bool clipboardActive: false
        property string clipboardStatus: ""
        property bool storageBusy: false
        property bool storageComparisonAvailable: false
        property bool storageCanGoBack: false
        property string storageLocation: ""
        property var storageRows: []
        property bool storageRenameAvailable: false
        property string storageDragName: ""
        property var storageTransfer: ({})
        property int androidLockAllowed: 0
        property var devices: [
            {device_id: "fixture-pc", device_name: "Studio PC", device_type: "pc", localSessionAvailable: true, lockState: 2},
            {device_id: "fixture-phone", device_name: "Studio phone", device_type: "phone", localSessionAvailable: false}
        ]
        property url imageUrl: "../qml/wallpapers/dark.png"
        function tap(x, y) {
            if (x >= 0 && x < 1 && y >= 0 && y < 1)
                win.tapCount++
            return true
        }
        function androidSwipe(x1, y1, x2, y2) {
            if (x1 >= 0 && x2 < 1 && y1 < 1 && y2 >= 0 && y1 - y2 > 0.05)
                win.swipeCount++
            return true
        }
        function androidNavigate(action) { win.navigation = action; return true }
        function stop() { state = "idle" }
        function startViewing(id, control) {
            win.actions++
            win.target = id
            state = "connecting"
            return true
        }
        function requestShutdown(id) { win.shutdownRequests++; win.target = id; return true }
        function approve(control) {
            if (control && requestedStorage) {
                win.actions++
                state = "storageOpening"
            }
        }
        // A separate playback wire uses an explicit Windows endpoint per peer.
        property var windowsPlaybackDevices: [
            { label: "Fixture VAC", token: "fixture-vac-render" }
        ]
        property var systemMicOutputs: win.micRouteAvailable
            ? [{ label: "Fixture VB-CABLE", token: "fixture-vb-render" }] : []
        property string savedPlayback: "fixture-vac-render"
        function accessPlaybackOutput(id) { return id === "fixture-phone" ? savedPlayback : "" }
        function setAccessPlaybackOutput(id, token) {
            if (id !== "fixture-phone" || token !== savedPlayback) return false
            win.savedPlaybackRoute = token
            return true
        }
        function accessSystemMicOutput(id) { return id === "fixture-phone" ? win.savedMicRoute : "" }
        function setAccessSystemMicOutput(id, token) {
            if (id !== "fixture-phone" || token !== "fixture-vb-render" || !win.micRouteAvailable) return false
            win.savedMicRoute = token
            return true
        }
        function refreshSystemMicOutputs() {}
        property int savedPermission: -1
        function accessPermissions(id) { return savedPermission }
        function setAccessPermissions(id, mask) { savedPermission = mask; win.savedAccess = mask; return true }
        function accessDisplay(id) { return "" }
        function availableExtendedDisplays() { return [] }
        function setAccessDisplay(id, token) { return true }
        function watchLockStatus(watch) {}
    }
    QtObject {
        id: localDeck
        property bool available: true
        property var outputs: []
        property bool opened: false
        property bool ready: false
        property bool busy: false
        property bool live: false
        property bool paused: false
        property int page: 0
        property int pageCount: 0
        property string status: ""
        property string title: ""
        property url preview: ""
    }
    property string savedConversation: ""
    property bool savedFilesRequested: false
    QtObject {
        id: pairRecorder
        property string state: "idle"
        property var candidates: []
        property var unpairedDevices: []
        signal linkEstablished(string id)
        function unpair(peerId) {
            unpairedDevices = win.deviceRows.filter(row => row.device_id === peerId)
            win.deviceRows = win.deviceRows.filter(row => row.device_id !== peerId)
        }
        function forget(peerId) {
            unpairedDevices = unpairedDevices.filter(row => row.device_id !== peerId)
        }
    }
    NearbyPairing {
        id: paired
        app: theme
        bridge: pairRecorder
        devices: recorder.devices
        chatPeers: ({ "fixture-phone": true })
        onChatRequested: (peerId, filesOnly) => {
            win.savedConversation = peerId
            win.savedFilesRequested = filesOnly
        }
        onControlsRequested: peerId => conn.open(peerId)
    }
    function openMyDevices() { paired.open() }
    function openFromSettings() { conn.open() }
    DeviceConnections {
        id: conn
        anchors.fill: parent
        app: theme
        bridge: recorder
        presenter: localDeck
    }
    ImportantToast {
        anchors.bottom: parent.bottom
        anchors.horizontalCenter: parent.horizontalCenter
        width: 400
        entries: win.toastEntries
        windowReady: true
        inlineError: conn.opened ? conn.latestError : ""
        ink: theme.ink
        surface: theme.raised
        accent: theme.accent
    }
    Component.onCompleted: {
        conn.open()
        // The fixture starts with an explicitly open viewer, rather than
        // asking a host-side state change to navigate the user to a tool.
        conn.toolId = "view"
    }
}
