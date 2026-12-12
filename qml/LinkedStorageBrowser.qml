pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs as NativeDialogs
import QtQuick.Layouts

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
    readonly property string comparisonState: bridge.storageComparisonState || ""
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

    property string peerLabel: ""
    function confirmRemoval(name, directory) {
        if (busy || volumeList || !existing(name, directory)) return
        dialogLocation = location
        pendingRemoval = name
        removeDialog.directory = directory
        removeDialog.open()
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
        TextField {
            id: storageSearch
            objectName: "linkedStorageSearch"
            Layout.fillWidth: true
            placeholderText: qsTr("Search this folder")
            Accessible.name: placeholderText
            palette.text: browser.app.ink
            palette.base: browser.app.raised
            palette.placeholderText: browser.app.hint
        }
        RowLayout {
            Layout.fillWidth: true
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
        }
        Label {
            Layout.fillWidth: true
            visible: Boolean(browser.bridge.storageListingPartial)
            color: browser.app.hint
            text: qsTr("Only part of this folder is listed. Search and filters apply to the items shown.")
            wrapMode: Text.WordWrap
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
        ScrollBar.vertical: ScrollBar {}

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

    ListView {
        id: list
        objectName: "linkedStorageList"
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.minimumHeight: 76
        spacing: 4
        clip: true
        visible: browser.comparisonState === ""
        model: visible && browser.visible ? browser.filteredRows : []
        ScrollBar.vertical: ScrollBar {}

        Label {
            anchors.centerIn: parent
            visible: browser.busy || list.count === 0
            text: browser.busy ? qsTr("Working…") : storageSearch.text.length || typePicker.currentIndex > 0
                ? qsTr("No matching items in this folder.") : qsTr("No items to show.")
            color: browser.app.hint
        }

        delegate: Item {
            id: item
            required property int index
            required property var modelData
            readonly property string name: String(modelData.name || "")
            readonly property bool directory: Boolean(modelData.directory)
            readonly property bool firstInSection: !browser.volumeList
                && (index === 0 || Boolean(browser.filteredRows[index - 1]?.directory) !== directory)
            width: list.width - 9
            height: controls.implicitHeight + 8 + (firstInSection ? 24 : 0)

            Label {
                visible: item.firstInSection
                width: parent.width
                color: browser.app.hint
                text: item.directory ? qsTr("Folders") : qsTr("Files")
                font.bold: true
                leftPadding: 8
                verticalAlignment: Text.AlignVCenter
                height: 24
            }

            Rectangle {
                anchors.fill: parent
                anchors.topMargin: item.firstInSection ? 24 : 0
                radius: 8
                color: browser.app.sidebar
                border.color: browser.app.divider

                RowLayout {
                    id: controls
                    anchors.fill: parent
                    anchors.margins: 4
                    spacing: 4
                    Label {
                        Layout.preferredWidth: 27
                        horizontalAlignment: Text.AlignHCenter
                        color: browser.app.accent
                        text: browser.volumeList ? "▣" : item.directory ? "📁" : "▤"
                        Accessible.ignored: true
                    }
                    StorageButton {
                        id: primary
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        enabled: !browser.busy && item.name.length > 0
                        text: item.name
                        Accessible.name: browser.volumeList ? qsTr("Open volume %1").arg(item.name)
                            : item.directory ? qsTr("Open folder %1").arg(item.name)
                            : qsTr("Download %1").arg(item.name)
                        onClicked: {
                            if (item.directory) browser.bridge.storageEnter(item.name)
                            else browser.bridge.storageDownload(item.name)
                        }
                        TapHandler {
                            acceptedButtons: Qt.RightButton
                            enabled: !browser.volumeList && primary.enabled
                            onTapped: actions.popup()
                        }
                        Keys.onPressed: event => {
                            if (!browser.volumeList && (event.key === Qt.Key_Menu ||
                                (event.key === Qt.Key_F10 && (event.modifiers & Qt.ShiftModifier)))) {
                                event.accepted = true
                                actions.popup()
                            }
                        }
                    }
                    Label {
                        visible: !item.directory
                        text: browser.formatSize(Number(item.modelData.size))
                        color: browser.app.hint
                    }
                    StorageButton {
                        id: more
                        text: "⋯"
                        visible: !browser.volumeList
                        enabled: primary.enabled
                        Accessible.name: qsTr("Actions for %1").arg(item.name)
                        onClicked: actions.popup(more, 0, more.height)
                    }
                    Menu {
                        id: actions
                        palette.window: browser.app.sidebar
                        palette.windowText: browser.app.ink
                        palette.base: browser.app.raised
                        palette.text: browser.app.ink
                        palette.highlight: browser.app.accent
                        onAboutToShow: if (!primary.enabled) Qt.callLater(() => actions.close())
                        MenuItem {
                            text: item.directory ? qsTr("Open folder") : qsTr("Download")
                            enabled: primary.enabled
                            onTriggered: primary.clicked()
                        }
                        MenuItem {
                            text: qsTr("Delete…")
                            enabled: primary.enabled && !browser.volumeList
                            onTriggered: browser.confirmRemoval(item.name, item.directory)
                        }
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
