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
    property alias rows: session.storageRows
    function addSampleRows() {
        session.storageRows = [{name:"memo.txt", size:5, directory:false},
                               {name:"Photo.png", size:100, directory:false},
                               {name:"Work", size:0, directory:true},
                               {name:"other.png", size:50, directory:false}]
    }
    function visibleNames() { return browser.filteredRows.map(row => row.name).join(",") }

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
        property bool storageListingPartial: false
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
        id: browser
        anchors.fill: parent
        app: theme
        bridge: session
        visible: win.sessionActive
    }
}
