import QtQuick
import "../qml"

Window {
    id: win
    visible: true
    width: 650
    height: 600
    property int tapCount: 0
    property int swipeCount: 0
    property int navigation: -1
    property bool enabledInput: true
    QtObject {
        id: theme
        property color raised: "#20242c"
        property color sidebar: "#17181c"
        property color divider: "#535962"
        property color ink: "#ffffff"
        property color hint: "#dddddd"
        property color accent: "#89c9fa"
        property color accentInk: "#000000"
    }
    QtObject {
        id: recorder
        property string state: "viewing"
        property string message: ""
        property bool androidTarget: true
        property bool androidInputEnabled: true
        property bool controlling: win.enabledInput
        property bool requestedControl: false
        property bool requestedStorage: false
        property bool requestedAudio: false
        property bool requestedWakeSetup: false
        property bool requestedLock: false
        property bool requestedPointer: false
        property bool clipboardEnabled: false
        property bool storageBusy: false
        property bool storageCanGoBack: false
        property string storageLocation: ""
        property var storageRows: []
        property var devices: []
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
        function stop() {}
    }
    DeviceConnections {
        id: conn
        app: theme
        bridge: recorder
    }
    Component.onCompleted: conn.open()
}
