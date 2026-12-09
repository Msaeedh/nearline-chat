pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import "../qml"

ApplicationWindow {
    id: win
    visible: true
    width: 420
    height: 520
    property alias compareState: session.storageComparisonState
    property alias volumeList: session.storageVolumeList
    property bool sessionActive: true
    property int clearCount: 0

    QtObject {
        id: theme
        property color raised: "#20242c"
        property color divider: "#535962"
        property color ink: "#ffffff"
        property color hint: "#dddddd"
        property color accent: "#89c9fa"
        property color sidebar: "#181b22"
    }
    QtObject {
        id: session
        property string storageLocation: "/project"
        property bool storageBusy: false
        property bool storageCanGoBack: true
        property bool storageVolumeList: false
        property bool storageComparisonAvailable: true
        property string storageComparisonState: ""
        property var storageRows: [{name:"local.txt", size:5, directory:false}]
        property var storageComparisonRows: [{name:"local.txt", status:"differentSize", localBytes:4, remoteBytes:5}]
        function clearStorageComparison() {
            win.clearCount++
            storageComparisonState = ""
            storageComparisonRows = []
        }
    }

    LinkedStorageBrowser {
        anchors.fill: parent
        app: theme
        bridge: session
        visible: win.sessionActive
    }
}
