pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs as NativeDialogs
import QtQuick.Layouts
import QtCore

ColumnLayout {
    id: browser
    objectName: "linkedStorageBrowser"

    required property var app
    required property var bridge

    // The parent shows this component only during an approved storage session.
    // The bridge clears its live rows on disconnect and authorizes every action.
    readonly property string location: bridge.storageLocation || ""
    readonly property bool busy: bridge.storageBusy
    readonly property bool volumeList: Boolean(bridge.storageVolumeList)
    readonly property var transfer: bridge.storageTransfer || ({})
    readonly property string comparisonState: bridge.storageComparisonState || ""
    // A busy folder navigation should not accidentally close the whole session.
    function backWithinStorage() {
        if (!visible) return false
        if (busy) return true
        if (comparisonState !== "") {
            bridge.clearStorageComparison()
            return true
        }
        if (!bridge.storageCanGoBack) return false
        bridge.storageBack()
        return true
    }

    property string dialogLocation: ""
    property string pendingRemoval: ""
    spacing: 7

    function fileType(row) {
        const name = String(row.name || "")
        const dot = name.lastIndexOf(".")
        return row.directory || dot < 1 ? "" : name.slice(dot + 1).toLowerCase()
    }

    readonly property var fileTypes: {
        const types = []
        for (const row of bridge.storageRows || []) {
            const type = fileType(row)
            if (type && !types.includes(type)) types.push(type)
        }
        return types.sort((a, b) => a.localeCompare(b))
    }
    readonly property var filteredRows: {
        const query = storageSearch.text.trim().toLocaleLowerCase()
        const type = typePicker.currentIndex > 0 ? fileTypes[typePicker.currentIndex - 1] : ""
        const order = sortPicker.currentIndex
        return (bridge.storageRows || []).filter(row => volumeList ||
            ((!type || row.directory || fileType(row) === type)
            && String(row.name || "").toLocaleLowerCase().includes(query))).slice().sort((a, b) => {
            if (Boolean(a.directory) !== Boolean(b.directory)) return a.directory ? -1 : 1
            const byName = String(a.name || "").localeCompare(String(b.name || ""))
            if (!a.directory && (order === 2 || order === 3)) {
                const left = Number(a.size), right = Number(b.size)
                if ((left >= 0) !== (right >= 0)) return left >= 0 ? -1 : 1
                if (left >= 0 && left !== right) return order === 2 ? right - left : left - right
            }
            if (!a.directory && order === 4) {
                const byType = fileType(a).localeCompare(fileType(b))
                if (byType) return byType
            }
            return order === 1 ? -byName : byName
        })
    }

    Settings {
        id: viewSettings
        category: "linkedStorageBrowser"
        property int mode: 1
    }
    readonly property int viewMode: volumeList ? 0 : Math.max(0, Math.min(3, viewSettings.mode))
    readonly property bool iconView: viewMode >= 2
    readonly property real cardWidth: volumeList ? 220 : viewMode === 3 ? 150 : 116
    readonly property int columns: iconView || volumeList ? Math.max(1, Math.floor((list.width - 3) / (cardWidth + 6))) : 1
    readonly property var visualRows: {
        const rows = []
        let section = ""
        let pending = null
        for (const entry of filteredRows) {
            const group = volumeList ? "volume" : entry.directory ? "folder" : "file"
            const newSection = group !== section
            if (newSection || !pending || pending.items.length >= columns) {
                pending = { items: [], header: !volumeList && newSection ? group : "" }
                rows.push(pending)
            }
            pending.items.push(entry)
            section = group
        }
        return rows
    }
    function entryType(row) {
        if (volumeList) return qsTr("Drive")
        if (row.directory) return qsTr("Folder")
        const ext = fileType(row)
        return ext ? ext.toUpperCase() : qsTr("File")
    }

    property string peerLabel: ""
    function confirmRemoval(name, directory) {
        if (busy || volumeList || !existing(name, directory)) return
        dialogLocation = location
        pendingRemoval = name
        removeDialog.directory = directory
        removeDialog.open()
    }

    function copyDroppedFiles(urls) {
        if (!visible || busy || volumeList || comparisonState !== "" || !location.length
                || !urls || urls.length < 1 || urls.length > 32
                || !Array.from(urls).every(url => String(url).toLowerCase().startsWith("file:///")))
            return false
        return bridge.storageUploadBatch(Array.from(urls)) === true
    }

    function canRenameTo(value) {
        return value.length > 0 && value.length <= 180 && value === value.trim() && value !== "." && value !== ".."
            && !value.endsWith(".") && !/[/\\:<>|?*"\x00-\x1f]/.test(value)
    }

    function beginRename(name, directory) {
        if (busy || volumeList || !bridge.storageRenameAvailable || !existing(name, directory)) return
        dialogLocation = location
        renameDialog.sourceName = name
        renameDialog.directory = directory
        newName.text = name
        renameDialog.open()
    }

    readonly property string preparedName: String(bridge.storageDragName || "")
    function prepareDrag(name) {
        if (visible && !busy && !volumeList && existing(name, false))
            return bridge.prepareStorageDrag(name) === true
        return false
    }

    function stillHere() {
        return visible && !busy && !volumeList && dialogLocation === location
    }

    function existing(name, directory) {
        const rows = bridge.storageRows || []
        return rows.some(row => row.name === name && Boolean(row.directory) === directory)
    }

    function dismissTransientControls() {
        uploadDialog.close()
        compareDialog.close()
        createDialog.close()
        removeDialog.close()
        renameDialog.close()
        newName.clear()
        folderName.clear()
        pendingRemoval = ""
        dialogLocation = ""
    }

    function formatSize(size) {
        if (!isFinite(size) || size < 0) return ""
        if (size < 1024) return qsTr("%1 B").arg(size)
        if (size < 1048576) return qsTr("%1 KB").arg((size / 1024).toFixed(1))
        if (size < 1073741824) return qsTr("%1 MB").arg((size / 1048576).toFixed(1))
        return qsTr("%1 GB").arg((size / 1073741824).toFixed(1))
    }

    onVisibleChanged: if (!visible) {
        dismissTransientControls()
        if (bridge && typeof bridge.clearStorageComparison === "function") bridge.clearStorageComparison()
    }
    onLocationChanged: {
        if (dialogLocation !== location) dismissTransientControls()
        storageSearch.clear()
        typePicker.currentIndex = 0
    }

    component StorageButton: NLButton {
        base: browser.app.raised
        ink: browser.app.ink
        stroke: browser.app.divider
        focusColor: browser.app.accent
    }

    Label {
        Layout.fillWidth: true
        text: qsTr("Linked device storage")
        color: browser.app.ink
        font.bold: true
        font.pixelSize: 16
    }

    Label {
        Layout.fillWidth: true
        text: browser.volumeList ? qsTr("Choose a storage volume") : browser.location
        color: browser.app.hint
        textFormat: Text.PlainText
        wrapMode: Text.WrapAnywhere
        maximumLineCount: 2
        elide: Text.ElideRight
    }

    Flow {
        Layout.fillWidth: true
        spacing: 4

        StorageButton {
            text: "‹"
            Accessible.name: qsTr("Parent folder")
            enabled: !browser.busy && browser.bridge.storageCanGoBack
            onClicked: browser.bridge.storageBack()
        }
        StorageButton {
            text: "↻"
            Accessible.name: qsTr("Refresh folder")
            enabled: !browser.busy
            onClicked: browser.bridge.storageRefresh()
        }
        StorageButton {
            objectName: "linkedStorageUpload"
            text: qsTr("Upload")
            enabled: !browser.busy && !browser.volumeList
            onClicked: {
                browser.dialogLocation = browser.location
                uploadDialog.open()
            }
        }
        StorageButton {
            objectName: "compareLinkedFolderButton"
            text: qsTr("Compare folders")
            enabled: !browser.volumeList && browser.bridge.storageComparisonAvailable && browser.comparisonState !== "working"
            onClicked: {
                if (Qt.platform.os === "android") browser.bridge.pickAndroidStorageComparisonFolder()
                else {
                    browser.dialogLocation = browser.location
                    compareDialog.open()
                }
            }
        }
        StorageButton {
            objectName: "linkedStorageNewFolder"
            text: qsTr("New folder")
            enabled: !browser.busy && !browser.volumeList
            onClicked: {
                browser.dialogLocation = browser.location
                folderName.clear()
                createDialog.open()
            }
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        visible: browser.comparisonState === "" && !browser.volumeList
        RowLayout {
            Layout.fillWidth: true
            spacing: 4
            TextField {
                id: storageSearch
                objectName: "linkedStorageSearch"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                Layout.preferredWidth: 180
                placeholderText: qsTr("Search this folder")
                Accessible.name: placeholderText
                palette.text: browser.app.ink
                palette.base: browser.app.raised
                palette.placeholderText: browser.app.hint
            }
            NLComboBox {
                id: typePicker
                objectName: "linkedStorageTypeFilter"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                theme: browser.app
                Accessible.name: qsTr("File type filter")
                model: [qsTr("All file types")].concat(browser.fileTypes.map(type => "." + type))
                onModelChanged: currentIndex = 0
            }
            NLComboBox {
                id: sortPicker
                objectName: "linkedStorageSort"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                theme: browser.app
                Accessible.name: qsTr("Sort files and folders")
                model: [qsTr("Name: A to Z"), qsTr("Name: Z to A"), qsTr("Largest first"),
                        qsTr("Smallest first"), qsTr("File type")]
            }
            NLComboBox {
                id: viewPicker
                Layout.minimumWidth: 0
                objectName: "linkedStorageViewMode"
                Layout.fillWidth: true
                theme: browser.app
                Accessible.name: qsTr("Folder view")
                model: [qsTr("List"), qsTr("Details"), qsTr("Small icons"), qsTr("Large icons")]
                currentIndex: browser.viewMode
                onActivated: index => {
                    viewSettings.mode = index
                    viewSettings.setValue("mode", index)
                    viewSettings.sync()
                }
            }
        }
        Label {
            Layout.fillWidth: true
            visible: Boolean(browser.bridge.storageListingPartial)
            color: browser.app.hint
            text: qsTr("Only part of this folder is listed. Search and filters apply to the items shown.")
            wrapMode: Text.WordWrap
        }
    }

    Rectangle {
        objectName: "linkedStorageTransfer"
        visible: Boolean(browser.transfer.name)
        Layout.fillWidth: true
        implicitHeight: visible ? transferContents.implicitHeight + 16 : 0
        radius: 8
        color: browser.app.sidebar
        border.color: browser.app.divider

        ColumnLayout {
            id: transferContents
            anchors.fill: parent
            anchors.margins: 8
            RowLayout {
                Layout.fillWidth: true
                Label {
                    objectName: "linkedStorageTransferLabel"
                    Layout.fillWidth: true
                    color: browser.app.ink
                    textFormat: Text.PlainText
                    elide: Text.ElideRight
                    text: browser.transfer.retry ? qsTr("Copy not started: %1").arg(browser.transfer.name || "")
                        : browser.transfer.drag ? qsTr("Preparing drag copy: %1").arg(browser.transfer.name || "")
                        : browser.transfer.upload ? qsTr("Copying to linked device: %1").arg(browser.transfer.name || "")
                        : qsTr("Copying to this device: %1").arg(browser.transfer.name || "")
                }
                StorageButton {
                    objectName: "linkedStorageRetry"
                    visible: Boolean(browser.transfer.retry)
                    text: qsTr("Retry")
                    enabled: !browser.busy
                    onClicked: browser.bridge.retryStorageTransfer()
                }
                StorageButton {
                    objectName: "linkedStorageCancelTransfer"
                    visible: !browser.transfer.retry
                    enabled: browser.busy
                    text: qsTr("Cancel")
                    Accessible.description: qsTr("Stops the transfer and disconnects linked storage.")
                    onClicked: browser.bridge.stop()
                }
            }
            Label {
                objectName: "linkedStorageBatchPosition"
                Layout.fillWidth: true
                visible: Number(browser.transfer.batchCount) > 1
                color: browser.app.hint
                text: qsTr("File %1 of %2").arg(Number(browser.transfer.batchPosition || 1))
                    .arg(Number(browser.transfer.batchCount || 0))
            }
            ProgressBar {
                objectName: "linkedStorageProgress"
                Layout.fillWidth: true
                visible: !browser.transfer.retry
                from: 0
                to: 1
                indeterminate: Number(browser.transfer.total) < 0 || Boolean(browser.transfer.finalizing)
                value: Number(browser.transfer.total) > 0
                    ? Math.min(1, Number(browser.transfer.bytes) / Number(browser.transfer.total)) : 0
                palette.highlight: browser.app.accent
            }
            Label {
                Layout.fillWidth: true
                visible: !browser.transfer.retry
                color: browser.app.hint
                textFormat: Text.PlainText
                elide: Text.ElideRight
                text: browser.transfer.finalizing ? qsTr("Waiting for the linked device to finish saving…")
                    : Number(browser.transfer.total) >= 0 ? qsTr("%1 of %2 copied")
                        .arg(browser.formatSize(Number(browser.transfer.bytes)))
                        .arg(browser.formatSize(Number(browser.transfer.total)))
                    : qsTr("Waiting for the linked device…")
            }
        }
    }

    RowLayout {
        objectName: "linkedStoragePreparedDrag"
        Layout.fillWidth: true
        visible: browser.preparedName.length > 0
        Label {
            id: dragGrip
            objectName: "linkedStorageDragHandle"
            Layout.fillWidth: true
            Accessible.name: qsTr("Drag %1 into File Explorer").arg(browser.preparedName)
            text: Accessible.name
            padding: 10
            color: browser.app.accent
            textFormat: Text.PlainText
            elide: Text.ElideRight
            background: Rectangle {
                radius: 8
                color: browser.app.raised
                border.color: browser.app.accent
            }
            HoverHandler { cursorShape: Qt.OpenHandCursor }
            DragHandler {
                target: null
                acceptedDevices: PointerDevice.Mouse
                onActiveChanged: if (active && !browser.busy) Qt.callLater(() => browser.bridge.startStorageDrag())
            }
        }
        StorageButton {
            objectName: "linkedStorageDiscardDrag"
            text: qsTr("Discard copy")
            enabled: !browser.busy
            onClicked: browser.bridge.discardStorageDrag()
        }
    }

    function comparisonLabel(status) {
        switch (status) {
        case "onlyLocal": return qsTr("Only on this device")
        case "onlyRemote": return qsTr("Only on the linked device")
        case "notListedLocal": return qsTr("Not shown by the local listing")
        case "notListedRemote": return qsTr("Not shown by the linked device")
        case "differentType": return qsTr("Different item types")
        case "differentSize": return qsTr("Different file sizes")
        case "sameSize": return qsTr("Same size · contents not checked")
        case "bothFolders": return qsTr("Folder on both sides · not scanned")
        default: return qsTr("Size unavailable")
        }
    }

    RowLayout {
        Layout.fillWidth: true
        visible: browser.comparisonState !== ""
        Label {
            Layout.fillWidth: true
            color: browser.app.ink
            wrapMode: Text.WordWrap
            text: browser.comparisonState === "working" ? qsTr("Waiting for folder selection or reading file details…")
                  : browser.comparisonState === "unavailable" ? qsTr("No readable folder selected.")
                  : browser.comparisonState === "partial" ? qsTr("One listing is incomplete. Names, types and sizes only; files and subfolders were not opened.")
                  : qsTr("Names, types and sizes only. Files and subfolders were not opened.")
        }
        StorageButton {
            text: qsTr("Back to files")
            onClicked: browser.bridge.clearStorageComparison()
        }
    }

    ListView {
        id: results
        objectName: "linkedFolderComparisonList"
        Layout.fillWidth: true
        Layout.fillHeight: visible
        Layout.minimumHeight: visible ? 76 : 0
        visible: browser.visible && (browser.comparisonState === "ready" || browser.comparisonState === "partial")
        model: visible ? browser.bridge.storageComparisonRows : []
        spacing: 4
        clip: true
        ScrollBar.vertical: ScrollBar { LayoutMirroring.enabled: false; anchors.right: parent.right }

        Label {
            anchors.centerIn: parent
            visible: results.count === 0
            text: qsTr("No comparable items.")
            color: browser.app.hint
        }

        delegate: Rectangle {
            id: entry
            required property var modelData
            width: results.width - 9
            height: details.implicitHeight + 12
            radius: 8
            color: browser.app.sidebar
            border.color: browser.app.divider

            ColumnLayout {
                id: details
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.margins: 6
                spacing: 3
                Label {
                    Layout.fillWidth: true
                    color: browser.app.ink
                    text: String(entry.modelData.name || "")
                    textFormat: Text.PlainText
                    elide: Text.ElideRight
                }
                Label {
                    Layout.fillWidth: true
                    color: browser.app.hint
                    text: browser.comparisonLabel(String(entry.modelData.status || ""))
                    wrapMode: Text.WordWrap
                }
                Label {
                    Layout.fillWidth: true
                    visible: Number(entry.modelData.localBytes) >= 0 && Number(entry.modelData.remoteBytes) >= 0
                    color: browser.app.hint
                    text: qsTr("This device: %1 · Linked device: %2")
                          .arg(browser.formatSize(Number(entry.modelData.localBytes)))
                          .arg(browser.formatSize(Number(entry.modelData.remoteBytes)))
                    wrapMode: Text.WordWrap
                }
            }
        }
    }

    component StorageMenuItem: MenuItem {
        height: visible ? implicitHeight : 0
    }

    component StorageItem: Rectangle {
        id: item
        required property var entry
        readonly property string name: String(entry.name || "")
        readonly property bool directory: Boolean(entry.directory)
        readonly property bool big: browser.viewMode === 3
        readonly property int glyphSide: browser.iconView ? (big ? 46 : 25) : 22
        implicitHeight: browser.iconView ? (big ? 112 : 84) : 48
        radius: 8
        color: browser.app.sidebar
        border.color: browser.app.divider

        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.LeftButton
            enabled: item.directory && primary.enabled
            onClicked: primary.clicked()
        }

        GridLayout {
            anchors.fill: parent
            anchors.margins: 4
            columns: browser.iconView ? 2 : 5
            columnSpacing: 4
            rowSpacing: 2

            Item {
                Layout.row: 0
                Layout.column: 0
                Layout.preferredHeight: item.glyphSide
                Layout.preferredWidth: item.glyphSide + 4
                Layout.alignment: browser.iconView ? Qt.AlignHCenter : Qt.AlignVCenter
                Accessible.ignored: true
                Image {
                    id: nativeIcon
                    anchors.fill: parent
                    fillMode: Image.PreserveAspectFit
                    sourceSize.width: item.glyphSide
                    sourceSize.height: item.glyphSide
                    source: Qt.platform.os !== "windows" || browser.volumeList ? ""
                        : "image://linkedstorageicons/" + (item.directory ? "folder"
                          : "file/" + encodeURIComponent(browser.fileType(item.entry)))
                }
                Label {
                    anchors.fill: parent
                    visible: nativeIcon.status !== Image.Ready
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    font.pixelSize: item.glyphSide - 4
                    color: browser.app.accent
                    text: browser.volumeList ? "▣" : item.directory ? "📁" : "▤"
                }
            }

            StorageButton {
                id: primary
                objectName: "linkedStorageEntry_" + item.name
                Layout.row: browser.iconView ? 1 : 0
                Layout.column: browser.iconView ? 0 : 1
                Layout.columnSpan: browser.iconView ? 2 : 1
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                Layout.preferredHeight: browser.iconView ? 32 : 40
                enabled: !browser.busy && browser.visible && item.name.length > 0
                text: item.name
                Accessible.name: browser.volumeList ? qsTr("Open volume %1").arg(item.name)
                    : item.directory ? qsTr("Open folder %1").arg(item.name)
                    : qsTr("Download %1").arg(item.name)
                onClicked: {
                    if (item.directory) browser.bridge.storageEnter(item.name)
                    else browser.bridge.storageDownload(item.name)
                }
                DragHandler {
                    target: null
                    acceptedButtons: Qt.LeftButton
                    acceptedDevices: PointerDevice.Mouse
                    enabled: Boolean(browser.bridge.nativeStorageDrag) && primary.enabled
                        && !browser.volumeList && !item.directory
                    onActiveChanged: if (active) {
                        const leaf = item.name
                        Qt.callLater(() => browser.bridge.startNativeStorageDrag(leaf))
                    }
                }
                TapHandler {
                    acceptedButtons: Qt.RightButton
                    enabled: !browser.volumeList && primary.enabled
                    onTapped: actions.popup()
                }
                Keys.onPressed: event => {
                    if (!browser.volumeList && primary.enabled && (event.key === Qt.Key_Menu ||
                        (event.key === Qt.Key_F10 && (event.modifiers & Qt.ShiftModifier)))) {
                        event.accepted = true
                        actions.popup()
                    }
                }
            }

            Label {
                Layout.row: 0
                Layout.column: 2
                Layout.preferredWidth: Math.min(80, item.width * 0.13)
                visible: browser.viewMode === 1
                text: browser.entryType(item.entry)
                textFormat: Text.PlainText
                elide: Text.ElideRight
                color: browser.app.hint
            }
            Label {
                Layout.row: 0
                Layout.column: 3
                Layout.preferredWidth: Math.min(90, item.width * 0.18)
                visible: browser.viewMode === 1
                text: item.directory ? "–" : browser.formatSize(Number(item.entry.size))
                elide: Text.ElideRight
                color: browser.app.hint
            }
            StorageButton {
                id: more
                Layout.row: 0
                Layout.column: browser.iconView ? 1 : 4
                Layout.preferredWidth: browser.iconView ? 40 : 44
                Layout.preferredHeight: browser.iconView ? 32 : 40
                Layout.alignment: Qt.AlignRight
                text: "⋯"
                visible: !browser.volumeList
                enabled: primary.enabled
                Accessible.name: qsTr("Actions for %1").arg(item.name)
                onClicked: actions.popup(more, 0, more.height)
            }
        }

        Menu {
            id: actions
            spacing: 0
            palette.window: browser.app.sidebar
            palette.windowText: browser.app.ink
            palette.base: browser.app.raised
            palette.text: browser.app.ink
            palette.highlight: browser.app.accent
            onAboutToShow: if (!primary.enabled) Qt.callLater(() => actions.close())
            StorageMenuItem {
                text: item.directory ? qsTr("Open folder") : qsTr("Download")
                enabled: primary.enabled
                onTriggered: primary.clicked()
            }
            StorageMenuItem {
                text: qsTr("Prepare Explorer drag…")
                visible: Qt.platform.os === "windows" && !Boolean(browser.bridge.nativeStorageDrag)
                    && !browser.volumeList && !item.directory
                enabled: primary.enabled && visible
                onTriggered: browser.prepareDrag(item.name)
            }
            StorageMenuItem {
                text: qsTr("Rename…")
                visible: Boolean(browser.bridge.storageRenameAvailable)
                enabled: primary.enabled && visible && !browser.volumeList
                onTriggered: browser.beginRename(item.name, item.directory)
            }
            StorageMenuItem {
                text: qsTr("Delete…")
                enabled: primary.enabled && !browser.volumeList
                onTriggered: browser.confirmRemoval(item.name, item.directory)
            }
        }
    }

    ListView {
        id: list
        objectName: "linkedStorageList"
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.minimumHeight: 76
        spacing: 4
        clip: true
        visible: browser.comparisonState === ""
        model: visible && browser.visible ? browser.visualRows : []
        ScrollBar.vertical: ScrollBar { LayoutMirroring.enabled: false; anchors.right: parent.right }

        Label {
            anchors.centerIn: parent
            visible: browser.busy || list.count === 0
            text: browser.busy ? qsTr("Working…") : storageSearch.text.length || typePicker.currentIndex > 0
                ? qsTr("No matching items in this folder.") : qsTr("No items to show.")
            color: browser.app.hint
        }

        FileDropTarget {
            objectName: "linkedStorageDropTarget"
            parent: list
            anchors.fill: parent
            maxFiles: 32
            z: 5
            enabled: !["android", "ios"].includes(Qt.platform.os) && browser.visible && !browser.busy && !browser.volumeList
                && browser.comparisonState === "" && browser.location.length > 0
            accent: browser.app.accent
            surface: browser.app.sidebar
            hint: qsTr("Drop files to copy them to %1").arg(browser.location)
            stageFiles: urls => browser.copyDroppedFiles(urls)
        }

        delegate: Column {
            id: line
            required property var modelData
            width: Math.max(0, list.width - 9)

            Label {
                visible: line.modelData.header.length > 0
                width: parent.width
                color: browser.app.hint
                text: line.modelData.header === "folder" ? qsTr("Folders") : qsTr("Files")
                font.bold: true
                leftPadding: 8
                verticalAlignment: Text.AlignVCenter
                height: 24
            }

            Row {
                id: cards
                width: parent.width
                spacing: 6
                Repeater {
                    model: line.modelData.items
                    delegate: StorageItem {
                        required property var modelData
                        entry: modelData
                        width: browser.volumeList ? Math.min(browser.cardWidth, cards.width) : browser.iconView
                            ? Math.max(1, Math.floor((cards.width - cards.spacing * (browser.columns - 1)) / browser.columns))
                            : cards.width
                        height: implicitHeight
                    }
                }
            }
        }
    }

    NativeDialogs.FolderDialog {
        id: compareDialog
        title: qsTr("Choose a folder on this device to compare without changing files")
        onAccepted: if (browser.stillHere() && String(selectedFolder).length > 0)
            browser.bridge.compareStorageFolder(selectedFolder)
    }

    NativeDialogs.FileDialog {
        id: uploadDialog
        title: qsTr("Choose a file to upload")
        fileMode: NativeDialogs.FileDialog.OpenFile
        onAccepted: if (browser.stillHere() && String(selectedFile).length > 0)
            browser.bridge.storageUpload(selectedFile)
    }

    Dialog {
        id: createDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(parent.width - 24, 420)
        modal: true
        title: qsTr("New folder")
        palette.window: browser.app.sidebar
        palette.windowText: browser.app.ink
        palette.base: browser.app.raised
        palette.text: browser.app.ink
        palette.button: browser.app.raised
        palette.buttonText: browser.app.ink
        palette.highlight: browser.app.accent
        onOpened: folderName.forceActiveFocus()

        contentItem: ColumnLayout {
            TextField {
                id: folderName
                Layout.fillWidth: true
                placeholderText: qsTr("Folder name")
                Accessible.name: placeholderText
                maximumLength: 255
                onAccepted: if (createButton.enabled) createButton.clicked()
            }
            RowLayout {
                StorageButton {
                    text: qsTr("Cancel")
                    onClicked: createDialog.close()
                }
                StorageButton {
                    id: createButton
                    text: qsTr("Create")
                    enabled: browser.stillHere() && folderName.text.trim().length > 0
                    onClicked: {
                        browser.bridge.storageCreateFolder(folderName.text.trim())
                        createDialog.close()
                    }
                }
            }
        }
    }

    Dialog {
        id: renameDialog
        objectName: "linkedStorageRenameDialog"
        property string sourceName: ""
        property bool directory: false
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(parent.width - 24, 440)
        modal: true
        title: qsTr("Rename on linked device")
        palette.window: browser.app.sidebar
        palette.windowText: browser.app.ink
        palette.base: browser.app.raised
        palette.text: browser.app.ink
        palette.button: browser.app.raised
        palette.buttonText: browser.app.ink
        palette.highlight: browser.app.accent
        onOpened: { newName.forceActiveFocus(); newName.selectAll() }

        contentItem: ColumnLayout {
            spacing: 8
            Label {
                Layout.fillWidth: true
                color: browser.app.hint
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
                text: browser.peerLabel.length ? qsTr("Rename “%1” on %2.").arg(renameDialog.sourceName).arg(browser.peerLabel)
                    : qsTr("Rename “%1” on the linked device.").arg(renameDialog.sourceName)
            }
            TextField {
                id: newName
                objectName: "linkedStorageNewName"
                Layout.fillWidth: true
                placeholderText: qsTr("New name")
                Accessible.name: placeholderText
                maximumLength: 180
                onAccepted: if (confirmRename.enabled) confirmRename.clicked()
            }
            Label {
                Layout.fillWidth: true
                color: browser.app.hint
                wrapMode: Text.Wrap
                text: !browser.canRenameTo(newName.text) ? qsTr("Enter a name without slashes or reserved characters.")
                    : qsTr("Existing files and folders are never replaced.")
            }
            RowLayout {
                StorageButton {
                    text: qsTr("Cancel")
                    onClicked: renameDialog.close()
                }
                StorageButton {
                    id: confirmRename
                    objectName: "linkedStorageConfirmRename"
                    text: qsTr("Rename")
                    enabled: browser.stillHere() && browser.bridge.storageRenameAvailable
                        && browser.canRenameTo(newName.text) && newName.text !== renameDialog.sourceName
                        && browser.existing(renameDialog.sourceName, renameDialog.directory)
                    onClicked: if (browser.bridge.storageRename(renameDialog.sourceName, newName.text)) renameDialog.close()
                }
            }
        }
    }

    Dialog {
        id: removeDialog
        property bool directory: false
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(parent.width - 24, 420)
        modal: true
        title: qsTr("Delete from linked device?")
        palette.window: browser.app.sidebar
        palette.windowText: browser.app.ink
        palette.button: browser.app.raised
        palette.buttonText: browser.app.ink
        palette.highlight: browser.app.accent

        contentItem: ColumnLayout {
            Label {
                Layout.fillWidth: true
                text: browser.peerLabel.length ? qsTr("Delete “%1” from %2?").arg(browser.pendingRemoval).arg(browser.peerLabel)
                    : qsTr("Delete “%1” from the other device?").arg(browser.pendingRemoval)
                textFormat: Text.PlainText
                wrapMode: Text.WrapAnywhere
                color: browser.app.ink
            }
            RowLayout {
                StorageButton {
                    text: qsTr("Cancel")
                    onClicked: removeDialog.close()
                }
                StorageButton {
                    text: qsTr("Delete")
                    enabled: browser.stillHere() && browser.existing(browser.pendingRemoval, removeDialog.directory)
                    onClicked: {
                        browser.bridge.storageRemove(browser.pendingRemoval)
                        removeDialog.close()
                    }
                }
            }
        }
    }
}
