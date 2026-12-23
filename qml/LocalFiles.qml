pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs

Popup {
    id: sheet
    required property var appWindow
    required property var transferStore
    property string page: "transfers"
    property string transferFilter: "all"
    onOpened: transferFilter = "all"
    property string peerId: ""
    property string peerName: ""
    property bool openFeedbackRequested: false
    onPageChanged: {
        openFeedbackRequested = false
        bulkFeedback = ""
        selection = []
        bulkIds = []
    }
    readonly property string openFeedback: openFeedbackRequested ? attachments.statusText : ""
    property var confirmDownload: null
    property string saveDownloadId: ""
    property string saveDownloadName: ""
    property var confirmDelete: null
    property var confirmUnshare: null
    property string renameShareId: ""
    property string renameSuffix: ""
    property string bulkFeedback: ""
    readonly property bool selecting: selection.length > 0
    property var selection: []
    property var bulkIds: []
    property bool bulkKeepCopies: false
    readonly property bool canSelect: page === "own" || page === "downloads"
    readonly property var selectableRows: canSelect ? (page === "own" ? transferStore.shares : transferStore.downloads) : []
    onSelectableRowsChanged: {
        const ids = selectableRows.map(row => row.id)
        selection = selection.filter(id => ids.includes(id))
    }
    onClosed: selection = []
    function toggleSelection(id, checked) {
        selection = checked ? (selection.includes(id) ? selection : [...selection, id]) : selection.filter(value => value !== id)
    }
    function askBulk(keepCopies) {
        bulkFeedback = ""
        bulkIds = selectableRows.filter(row => selection.includes(row.id)).map(row => row.id)
        bulkKeepCopies = keepCopies
        if (bulkIds.length) bulkConfirm.open()
    }
    readonly property string currentMessage: page === "remote"
        ? (transferStore.remotePeer === peerId ? transferStore.remoteMessage : "") : transferStore.message
    readonly property bool compact: width < 500
    objectName: "localFilesSheet"
    font.family: appWindow.font.family
    palette.window: appWindow.sidebar
    palette.windowText: appWindow.ink
    palette.base: appWindow.canvas
    palette.text: appWindow.ink
    palette.button: appWindow.raised
    palette.buttonText: appWindow.ink
    palette.dark: appWindow.accent
    palette.mid: appWindow.divider
    palette.midlight: appWindow.divider
    palette.brightText: appWindow.accentInk
    palette.highlight: appWindow.accent
    palette.highlightedText: appWindow.accentInk
    function openNearby(id, name) {
        peerId = id
        peerName = name
        page = "remote"
        open()
        transferStore.browse(id)
    }
    function openOwn() { page = "own"; open() }
    function openDownloads() { page = "downloads"; open() }
    function openTransfers() { page = "transfers"; transferFilter = "all"; open() }
    function readable(bytes) {
        if (bytes < 0) return qsTr("Unavailable")
        if (bytes < 1000) return bytes + " B"
        if (bytes < 1000000) return (bytes / 1000).toFixed(1) + " KB"
        if (bytes < 1000000000) return (bytes / 1000000).toFixed(1) + " MB"
        return (bytes / 1000000000).toFixed(2) + " GB"
    }
    anchors.centerIn: Overlay.overlay
    width: Math.min(Math.max(288, appWindow.width - 22), 590)
    height: Math.min(Math.max(280, appWindow.height - 70), 650)
    modal: true
    focus: true
    padding: 14
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    background: Rectangle {
        color: sheet.appWindow.sidebar
        border.color: sheet.appWindow.divider
        radius: 16
    }
    Connections {
        target: sheet.transferStore
        function onIncomingOffer() { sheet.openTransfers() }
    }
    component Caption: Text {
        Layout.fillWidth: true
        textFormat: Text.PlainText
        color: sheet.appWindow.ink
        wrapMode: Text.Wrap
        font.pixelSize: 13
        font.family: sheet.appWindow.font.family
    }
    component FileAction: Button {
        id: action
        leftPadding: 12
        rightPadding: 12
        topPadding: 6
        bottomPadding: 6
        font.pixelSize: 13
        font.weight: Font.DemiBold
        background: Rectangle {
            implicitWidth: 48
            implicitHeight: 34
            radius: 8
            color: action.checked || action.down ? sheet.appWindow.tone : sheet.appWindow.raised
            border.color: action.checked || action.hovered || action.visualFocus
                          ? sheet.appWindow.accent : sheet.appWindow.divider
        }
        contentItem: Text {
            text: action.text
            textFormat: Text.PlainText
            font: action.font
            color: action.checked ? sheet.appWindow.accent : sheet.appWindow.ink
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }
    }
    component FileConfirmation: Dialog {
        anchors.centerIn: Overlay.overlay
        width: Math.min(sheet.width - 22, 360)
        contentWidth: width - leftPadding - rightPadding
        modal: true
        palette: sheet.palette
        font.family: sheet.appWindow.font.family
        standardButtons: Dialog.Ok | Dialog.Cancel
        background: Rectangle {
            radius: 10
            color: sheet.appWindow.sidebar
            border.color: sheet.appWindow.divider
        }
    }
    ColumnLayout {
        LayoutMirroring.enabled: !!sheet.appWindow.rtl
        LayoutMirroring.childrenInherit: true
        anchors.fill: parent
        spacing: 10
        RowLayout {
            Layout.fillWidth: true
            spacing: 10
            Rectangle {
                objectName: "sharedAreaLogo"
                visible: sheet.page === "own" || sheet.page === "remote"
                Layout.preferredWidth: sheet.compact ? 38 : 44
                Layout.preferredHeight: Layout.preferredWidth
                radius: 11
                color: sheet.appWindow.tone
                border.color: sheet.appWindow.divider
                Accessible.ignored: true
                SharedAreaIcon { anchors.centerIn: parent; width: 27; height: width; ink: sheet.appWindow.accent }
            }
            Caption {
                font.pixelSize: sheet.compact ? 20 : 24
                font.bold: true
                text: sheet.page === "remote" ? sheet.peerName + qsTr(" · Shared files")
                    : sheet.page === "own" ? qsTr("My shared files")
                    : sheet.page === "downloads" ? qsTr("Downloads") : qsTr("Transfers")
            }
            FileAction { text: qsTr("Done"); onClicked: sheet.close() }
        }
        Flow {
            Layout.fillWidth: true
            Layout.preferredHeight: childrenRect.height
            spacing: 5
            FileAction { text: qsTr("Transfers"); checked: sheet.page === "transfers"; onClicked: sheet.page = "transfers" }
            FileAction { text: qsTr("Downloads"); checked: sheet.page === "downloads"; onClicked: sheet.page = "downloads" }
            FileAction { text: qsTr("My shares"); checked: sheet.page === "own"; onClicked: sheet.page = "own" }
        }
        Flow {
            visible: sheet.page === "transfers"
            Layout.fillWidth: true
            Layout.preferredHeight: childrenRect.height
            spacing: 5
            Repeater {
                model: [{id:"all", label:qsTr("All")}, {id:"active", label:qsTr("Active")},
                        {id:"completed", label:qsTr("Completed")}, {id:"incomplete", label:qsTr("Not completed")}]
                FileAction {
                    required property var modelData
                    text: modelData.label
                    checked: sheet.transferFilter === modelData.id
                    onClicked: sheet.transferFilter = modelData.id
                }
            }
        }
        Caption {
            color: sheet.appWindow.hint
            text: sheet.page === "remote" ? qsTr("Download from this device on trusted Wi-Fi. Files over 100 MB ask you to confirm.")
                : sheet.page === "own" ? qsTr("Choose files to share on this trusted network. Nearline lists the originals without copying them. Remove from sharing keeps the original file.")
                : sheet.page === "downloads" ? qsTr("Manage saved copies and download history separately.")
                : qsTr("Nearby transfers and approval requests. Pending sends can be canceled here.")
        }
        FileAction {
            objectName: "addSharedFiles"
            text: sheet.page === "own" ? qsTr("Add") : qsTr("Reload shared list")
            visible: (sheet.page === "own" && !sheet.selecting) || sheet.page === "remote"
            onClicked: if (sheet.page === "own") picker.open(); else sheet.transferStore.browse(sheet.peerId)
        }
        Caption {
            visible: sheet.page === "downloads"
            color: sheet.appWindow.hint
            text: (Qt.platform.os === "android" && sheet.transferStore.customDownloadLocation
                   ? qsTr("Also copy new Nearby downloads to: ") : qsTr("New Nearby downloads: "))
                  + sheet.transferStore.downloadLocation
        }
        Flow {
            Layout.fillWidth: true
            Layout.preferredHeight: childrenRect.height
            spacing: 5
            visible: sheet.page === "downloads" && Qt.platform.os !== "ios"
            FileAction {
                objectName: "chooseDownloadsFolder"
                text: qsTr("Choose download folder")
                onClicked: {
                    if (Qt.platform.os === "android") sheet.transferStore.chooseAndroidDownloadsFolder()
                    else {
                        destinationPicker.currentFolder = sheet.transferStore.downloadsFolder()
                        destinationPicker.open()
                    }
                }
            }
            FileAction {
                text: qsTr("Use default")
                visible: sheet.transferStore.customDownloadLocation
                onClicked: sheet.transferStore.resetDownloadsFolder()
            }
            FileAction {
                text: qsTr("Open download folder")
                visible: Qt.platform.os !== "android"
                onClicked: {
                    const folder = sheet.transferStore.downloadsFolder()
                    if (folder.toString().length) Qt.openUrlExternally(folder)
                }
            }
        }
        Caption {
            visible: sheet.page === "downloads" && Qt.platform.os === "android" && sheet.transferStore.customDownloadLocation
            color: sheet.appWindow.hint
            text: qsTr("Nearline keeps a private copy. Deleting it here does not delete the copy in the chosen folder.")
        }
        Caption {
            visible: !!sheet.currentMessage || !!sheet.openFeedback || !!sheet.bulkFeedback
            text: sheet.openFeedback || sheet.bulkFeedback || sheet.currentMessage
            Accessible.role: Accessible.StaticText
        }
        Flow {
            Layout.fillWidth: true
            Layout.preferredHeight: childrenRect.height
            spacing: 5
            visible: sheet.canSelect && sheet.selecting
            FileAction {
                objectName: "bulkFileDelete"
                text: sheet.page === "own" ? qsTr("Remove") : qsTr("Delete")
                onClicked: sheet.askBulk(false)
            }
            FileAction {
                objectName: "bulkFileAll"
                text: qsTr("All")
                onClicked: {
                    const ids = sheet.selectableRows.map(row => row.id)
                    sheet.selection = ids.every(id => sheet.selection.includes(id)) ? [] : ids
                }
            }
            FileAction {
                objectName: "bulkFileCancel"
                text: qsTr("Cancel")
                onClicked: sheet.selection = []
            }
            FileAction {
                visible: sheet.page === "downloads"
                text: qsTr("Clear selected entries")
                onClicked: sheet.askBulk(true)
            }
        }
        Caption {
            visible: fileRows.count === 0
            text: qsTr("Nothing to show yet.")
        }
        ListView {
            id: fileRows
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 6
            activeFocusOnTab: true
            Accessible.name: qsTr("Files")
            Keys.onPressed: event => {
                let delta = 0
                switch (event.key) {
                case Qt.Key_Up: delta = -45; break
                case Qt.Key_Down: delta = 45; break
                case Qt.Key_PageUp: delta = -fileRows.height; break
                case Qt.Key_PageDown: delta = fileRows.height; break
                case Qt.Key_Home: fileRows.positionViewAtBeginning(); event.accepted = true; return
                case Qt.Key_End: fileRows.positionViewAtEnd(); event.accepted = true; return
                default: return
                }
                fileRows.contentY = Math.max(fileRows.originY, Math.min(
                    fileRows.originY + fileRows.contentHeight - fileRows.height, fileRows.contentY + delta))
                event.accepted = true
            }
            ScrollBar.vertical: ScrollBar {
                id: fileScroll
                objectName: "sharedFilesScrollbar"
                LayoutMirroring.enabled: false
                anchors.right: parent.right
                width: 14
                padding: 2
                minimumSize: 0.08
                policy: fileRows.contentHeight > fileRows.height + 1 ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
                contentItem: Rectangle {
                    implicitWidth: 10
                    radius: width / 2
                    color: fileScroll.pressed ? sheet.appWindow.accent : sheet.appWindow.hint
                }
                background: Rectangle {
                    radius: width / 2
                    color: sheet.appWindow.raised
                    border.color: sheet.appWindow.divider
                }
            }
            model: sheet.page === "remote" ? (sheet.peerId === sheet.transferStore.remotePeer ? sheet.transferStore.remoteShares : [])
                 : sheet.page === "own" ? sheet.transferStore.shares
                 : sheet.page === "downloads" ? sheet.transferStore.downloads
                 : sheet.transferStore.tasks.filter(row => sheet.transferFilter === "all"
                     || (sheet.transferFilter === "active" ? row.active
                         : !row.active && (sheet.transferFilter === "completed" ? row.outcome === "completed" : row.outcome !== "completed")))
            delegate: Rectangle {
                id: fileRow
                required property var modelData
                readonly property var activeDownload: sheet.page === "remote"
                    ? sheet.transferStore.tasks.find(task => task.active && task.download
                        && task.peer === sheet.peerId && task.share === modelData.id)
                    : null
                width: fileRows.width - (fileScroll.policy === ScrollBar.AlwaysOn ? 16 : 0)
                x: 0
                HoverHandler { id: fileHover }
                height: rowBody.implicitHeight + 20
                color: sheet.appWindow.canvas
                border.color: sheet.appWindow.divider
                radius: 10
                ColumnLayout {
                    id: rowBody
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: 10
                    RowLayout {
                        Layout.fillWidth: true
                        LayoutMirroring.enabled: false
                        CheckBox {
                            id: fileCheck
                            objectName: "sharedFileSelection"
                            visible: sheet.canSelect
                            opacity: sheet.appWindow.handheld || fileHover.hovered || hovered || checked || activeFocus ? 1 : 0
                            activeFocusOnTab: true
                            Layout.preferredWidth: sheet.appWindow.handheld ? 44 : 30
                            Layout.preferredHeight: sheet.appWindow.handheld ? 44 : 30
                            padding: 0
                            hoverEnabled: true
                            checked: sheet.selection.includes(fileRow.modelData.id)
                            indicator: Rectangle {
                                x: (fileCheck.width - width) / 2
                                y: (fileCheck.height - height) / 2
                                implicitWidth: 16
                                implicitHeight: 16
                                radius: 3
                                color: fileCheck.checked ? sheet.appWindow.accent
                                    : fileCheck.hovered ? sheet.appWindow.tone : sheet.appWindow.canvas
                                border.color: fileCheck.visualFocus ? sheet.appWindow.accent : sheet.appWindow.hint
                                border.width: fileCheck.visualFocus ? 2 : 1
                                Text {
                                    anchors.centerIn: parent
                                    visible: fileCheck.checked
                                    text: "✓"
                                    color: sheet.appWindow.accentInk
                                    font.pixelSize: 12
                                    font.bold: true
                                }
                            }
                            Accessible.name: qsTr("Select %1").arg(fileRow.modelData.name)
                            onToggled: sheet.toggleSelection(fileRow.modelData.id, checked)
                        }
                        Caption { text: fileRow.modelData.name; font.bold: true }
                    }
                    Caption {
                        color: sheet.appWindow.hint
                        text: sheet.readable(fileRow.modelData.size)
                              + ((fileRow.activeDownload || fileRow.modelData).status
                                 ? " · " + (fileRow.activeDownload || fileRow.modelData).status : "")
                    }
                    TransferProgress {
                        Layout.fillWidth: true
                        visible: !!fileRow.activeDownload
                            || (sheet.page === "transfers" && !!fileRow.modelData.active && !fileRow.modelData.approve)
                        appWindow: sheet.appWindow
                        task: fileRow.activeDownload || fileRow.modelData
                        onPauseRequested: paused => sheet.transferStore.setPaused(task.id, paused)
                        onCancelRequested: sheet.transferStore.cancel(task.id)
                    }
                    Flow {
                        Layout.fillWidth: true
                        Layout.preferredHeight: childrenRect.height
                        spacing: 5
                        FileAction {
                            visible: sheet.page === "remote" && !fileRow.activeDownload
                            text: qsTr("Download")
                            onClicked: {
                                const file = fileRow.modelData
                                if (file.size > 100000000) {
                                    sheet.confirmDownload = {"peer": sheet.peerId, "id": file.id, "name": file.name}
                                    approveDownload.open()
                                } else sheet.transferStore.download(sheet.peerId, file.id, false)
                            }
                        }
                        FileAction {
                            visible: sheet.page === "own" && !sheet.selecting
                            text: qsTr("Rename")
                            onClicked: {
                                const current = fileRow.modelData.name
                                const extensionStart = current.lastIndexOf(".")
                                sheet.bulkFeedback = ""
                                sheet.renameShareId = fileRow.modelData.id
                                sheet.renameSuffix = extensionStart > 0 ? current.slice(extensionStart) : ""
                                renameShareField.text = extensionStart > 0 ? current.slice(0, extensionStart) : current
                                renameShareDialog.open()
                                renameShareField.forceActiveFocus()
                                renameShareField.selectAll()
                            }
                        }
                        FileAction {
                            visible: sheet.page === "own" && !sheet.selecting
                            objectName: "removeSharedFile"
                            text: qsTr("Remove")
                            onClicked: {
                                sheet.confirmUnshare = {"id": fileRow.modelData.id, "name": fileRow.modelData.name}
                                removeShareDialog.open()
                            }
                        }
                        FileAction {
                            visible: sheet.page === "downloads"
                            text: qsTr("Open")
                            onClicked: {
                                const url = sheet.transferStore.copyUrl(fileRow.modelData.id)
                                if (url.toString()) {
                                    sheet.openFeedbackRequested = true
                                    attachments.openSavedFile(fileRow.modelData.name, url)
                                }
                            }
                        }
                        FileAction {
                            visible: sheet.appWindow.nativeFileChooser
                                && (sheet.page === "downloads" || (sheet.page === "own" && !sheet.selecting))
                            enabled: sheet.page === "downloads" || fileRow.modelData.size >= 0
                            text: qsTr("Open with…")
                            onClicked: {
                                const file = fileRow.modelData
                                const url = sheet.page === "own" ? sheet.transferStore.ownShareUrl(file.id)
                                    : sheet.transferStore.copyUrl(file.id)
                                sheet.openFeedbackRequested = true
                                if (url.toString()) attachments.openSavedFileWith(file.name, url)
                                else sheet.bulkFeedback = qsTr("This file is unavailable.")
                            }
                        }
                        FileAction {
                            visible: sheet.page === "downloads"
                            text: qsTr("Save as…")
                            onClicked: {
                                if (sheet.saveDownloadId.length) return
                                if (Qt.platform.os === "android"
                                    && !attachments.chooseSaveDestination(fileRow.modelData.name, "download")) return
                                sheet.saveDownloadId = fileRow.modelData.id
                                sheet.saveDownloadName = fileRow.modelData.name
                                if (Qt.platform.os !== "android") {
                                    downloadSaveDialog.selectedFile = attachments.suggestedSaveUrl(
                                        sheet.saveDownloadName, downloadSaveDialog.currentFolder)
                                    downloadSaveDialog.open()
                                }
                            }
                        }
                        FileAction {
                            visible: sheet.page === "downloads"
                            text: qsTr("Delete file")
                            onClicked: {
                                sheet.confirmDelete = {"id": fileRow.modelData.id, "name": fileRow.modelData.name}
                                deleteFile.open()
                            }
                        }
                        FileAction {
                            visible: sheet.page === "downloads"
                            text: qsTr("Clear entry")
                            onClicked: sheet.transferStore.removeDownload(fileRow.modelData.id, false)
                        }
                        FileAction {
                            visible: sheet.page === "transfers" && !!fileRow.modelData.retryable
                            text: qsTr("Retry")
                            onClicked: sheet.transferStore.retryIncoming(fileRow.modelData.peer, fileRow.modelData.id)
                        }
                        FileAction {
                            visible: sheet.page === "transfers" && !!fileRow.modelData.approve
                            text: qsTr("Accept")
                            onClicked: sheet.transferStore.accept(fileRow.modelData.id)
                        }
                        FileAction {
                            visible: sheet.page === "transfers" && !!fileRow.modelData.approve
                            text: qsTr("Decline")
                            onClicked: sheet.transferStore.decline(fileRow.modelData.id)
                        }
                    }
                }
            }
        }
    }
    FileConfirmation {
        id: bulkConfirm
        objectName: "bulkFileConfirm"
        contentHeight: 84
        title: sheet.page === "own" ? qsTr("Unshare files?") : qsTr("Remove downloads?")
        contentItem: Label {
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            text: sheet.page === "own"
                ? qsTr("Remove %1 item(s) from sharing? Original files will be kept.").arg(sheet.bulkIds.length)
                : sheet.bulkKeepCopies
                  ? qsTr("Remove %1 download entries? Files will be kept.").arg(sheet.bulkIds.length)
                  : qsTr("Delete %1 downloaded file(s)? This cannot be undone.").arg(sheet.bulkIds.length)
        }
        onAccepted: {
            const ids = sheet.bulkIds
            for (const id of ids) {
                if (sheet.page === "own") sheet.transferStore.removeShare(id)
                else if (sheet.page === "downloads") sheet.transferStore.removeDownload(id, !sheet.bulkKeepCopies)
            }
            const remaining = sheet.selectableRows.map(row => row.id)
            const failures = ids.filter(id => remaining.includes(id)).length
            sheet.bulkFeedback = failures ? qsTr("Removed %1 item(s); %2 could not be removed.")
                .arg(ids.length - failures).arg(failures) : ""
            sheet.selection = []
            sheet.bulkIds = []
        }
        onRejected: sheet.bulkIds = []
    }
    FileConfirmation {
        id: renameShareDialog
        title: qsTr("Rename shared label")
        contentItem: ColumnLayout {
            Caption { text: qsTr("Changes the name others see, not the original file.") }
            RowLayout {
                Layout.fillWidth: true
                TextField {
                    id: renameShareField
                    Layout.fillWidth: true
                    maximumLength: Math.max(1, 128 - sheet.renameSuffix.length)
                    Accessible.name: qsTr("Shared file name")
                }
                Label {
                    visible: sheet.renameSuffix.length > 0
                    elide: Text.ElideRight
                    Layout.maximumWidth: 120
                    text: sheet.renameSuffix
                }
            }
        }
        onAccepted: sheet.transferStore.renameShare(sheet.renameShareId, renameShareField.text)
        onClosed: sheet.renameShareId = ""
    }
    Connections {
        target: attachments
        function onSaveDestinationChosen(url, owner, error) {
            if (owner !== "download") return
            if (sheet.saveDownloadId && url.toString())
                sheet.transferStore.saveDownloadAs(sheet.saveDownloadId, url)
            sheet.saveDownloadId = ""
            sheet.saveDownloadName = ""
        }
    }
    FileDialog {
        id: downloadSaveDialog
        objectName: "downloadSaveAsDialog"
        fileMode: FileDialog.SaveFile
        title: sheet.saveDownloadName ? qsTr("Save a copy of ") + sheet.saveDownloadName : qsTr("Save download as")
        onAccepted: {
            sheet.openFeedbackRequested = false
            if (sheet.saveDownloadId) sheet.transferStore.saveDownloadAs(sheet.saveDownloadId, selectedFile)
            sheet.saveDownloadId = ""
            sheet.saveDownloadName = ""
        }
        onRejected: {
            sheet.saveDownloadId = ""
            sheet.saveDownloadName = ""
        }
    }
    FolderDialog {
        id: destinationPicker
        title: qsTr("Choose a folder for new Nearby downloads")
        onAccepted: sheet.transferStore.setDownloadsFolder(selectedFolder)
    }
    FileDialog {
        id: picker
        objectName: "sharedFilesPicker"
        title: qsTr("Choose files to share")
        fileMode: FileDialog.OpenFiles
        onAccepted: sheet.transferStore.addShares(selectedFiles)
    }
    FileConfirmation {
        id: approveDownload
        title: qsTr("Confirm large download")
        contentItem: Label {
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            text: qsTr("Download ") + (sheet.confirmDownload ? sheet.confirmDownload.name : "this file") + qsTr("? It is over 100 MB.")
        }
        onAccepted: if (sheet.confirmDownload) {
            const item = sheet.confirmDownload
            sheet.transferStore.download(item.peer, item.id, true)
        }
        onClosed: sheet.confirmDownload = null
    }
    FileConfirmation {
        id: removeShareDialog
        objectName: "removeShareConfirmation"
        title: qsTr("Remove from sharing?")
        contentItem: Label {
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            text: qsTr("Remove ") + (sheet.confirmUnshare ? sheet.confirmUnshare.name : "this item")
                  + qsTr(" from your Shared Files? The original file stays on this device.")
        }
        onAccepted: if (sheet.confirmUnshare) sheet.transferStore.removeShare(sheet.confirmUnshare.id)
        onClosed: sheet.confirmUnshare = null
    }
    FileConfirmation {
        id: deleteFile
        title: qsTr("Delete downloaded copy?")
        contentItem: Label {
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            text: qsTr("Delete ") + (sheet.confirmDelete ? sheet.confirmDelete.name : "this local file") + " from this device?"
        }
        onAccepted: if (sheet.confirmDelete) sheet.transferStore.removeDownload(sheet.confirmDelete.id, true)
    }
}
