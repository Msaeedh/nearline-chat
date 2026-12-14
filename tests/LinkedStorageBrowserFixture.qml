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
    property int storageBackCount: 0
    property alias canBrowseBack: session.storageCanGoBack
    property alias volumeList: session.storageVolumeList
    property bool sessionActive: true
    property int clearCount: 0
    property int dropCount: 0
    property int retries: 0
    property int stops: 0
    function transferAt(step) {
        session.storageBusy = step === 1 || step === 2 || step === 3
        session.storageTransfer = step === 0 ? ({}) :
            ({name:"large.bin", total: step === 1 ? -1 : 5368709120,
                bytes: step === 1 ? 0 : step === 2 ? 2684354560 : 5368709120,
                upload: step !== 1, finalizing: step === 3, retry: step === 4,
                batchCount: step === 2 ? 3 : 0, batchPosition: 2})
    }
    function exerciseDrops() {
        if (browser.copyDroppedFiles(["https://example.test/a.txt"])) return false
        if (browser.copyDroppedFiles(Array(33).fill("file:///a.txt"))) return false
        session.storageVolumeList = true
        if (browser.copyDroppedFiles(["file:///a.txt"])) return false
        session.storageVolumeList = false
        session.storageBusy = true
        if (browser.copyDroppedFiles(["file:///a.txt"])) return false
        session.storageBusy = false
        if (!browser.copyDroppedFiles(["file:///a.txt"])) return false
        return win.dropCount === 1
    }
    property string renamed: ""
    function showRename() { browser.beginRename("Photo.png", false) }
    function prepareTestDrag() {
        if (browser.prepareDrag("Work")) return false
        return browser.prepareDrag("Photo.png")
    }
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
        property bool storageRenameAvailable: true
        property string storageDragName: ""
        function prepareStorageDrag(name) { storageDragName = name; return true }
        function discardStorageDrag() { storageDragName = "" }
        function startStorageDrag() {}
        function storageRename(source, target) {
            win.renamed = source + " → " + target
            return true
        }
        property var storageTransfer: ({})
        function retryStorageTransfer() { win.retries++ }
        function stop() { win.stops++ }
        property bool storageListingPartial: false
        property bool storageCanGoBack: true
        function storageBack() { ++win.storageBackCount }
        property bool storageVolumeList: false
        property bool storageComparisonAvailable: true
        property string storageComparisonState: ""
        property var storageRows: [{name:"local.txt", size:5, directory:false}]
        property var storageComparisonRows: [{name:"local.txt", status:"differentSize", localBytes:4, remoteBytes:5}]
        function storageUploadBatch(sources) {
            if (!sources.length || sources.some(source => !/^file:\/\/\/[ab]\.txt$/.test(String(source))))
                return false
            win.dropCount += sources.length
            return true
        }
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
