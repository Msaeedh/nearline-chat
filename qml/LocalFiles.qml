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
    property string peerId: ""
    property string peerName: ""
    property var confirmDownload: null
    property var confirmDelete: null
    property var confirmUnshare: null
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
    function openTransfers() { page = "transfers"; open() }
    function readable(bytes) {
        if (bytes < 0) return "Unavailable"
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
                text: sheet.page === "remote" ? sheet.peerName + " · Shared files"
                    : sheet.page === "own" ? "My shared files"
                    : sheet.page === "downloads" ? "Downloads" : "Transfers"
            }
            FileAction { text: "Done"; onClicked: sheet.close() }
        }
        Flow {
            Layout.fillWidth: true
            Layout.preferredHeight: childrenRect.height
            spacing: 5
            FileAction { text: "Transfers"; checked: sheet.page === "transfers"; onClicked: sheet.page = "transfers" }
            FileAction { text: "Downloads"; checked: sheet.page === "downloads"; onClicked: sheet.page = "downloads" }
            FileAction { text: "My shares"; checked: sheet.page === "own"; onClicked: sheet.page = "own" }
        }
        Caption {
            color: sheet.appWindow.hint
            text: sheet.page === "remote" ? "Download from this device on trusted Wi-Fi. Files over 100 MB ask you to confirm."
                : sheet.page === "own" ? "Choose files to share on this trusted network. Nearline lists the originals without copying them. Remove from sharing keeps the original file."
                : sheet.page === "downloads" ? "Manage saved copies and download history separately."
                : "Nearby transfers and approval requests. Pending sends can be canceled here."
        }
        FileAction {
            objectName: "addSharedFiles"
            text: sheet.page === "own" ? "Add files" : "Reload shared list"
            visible: sheet.page === "own" || sheet.page === "remote"
            onClicked: if (sheet.page === "own") picker.open(); else sheet.transferStore.browse(sheet.peerId)
        }
        FileAction {
            text: "Open downloads folder"
            visible: sheet.page === "downloads" && Qt.platform.os !== "android" && Qt.platform.os !== "ios"
            onClicked: Qt.openUrlExternally(sheet.transferStore.downloadsFolder())
        }
        Caption {
            visible: !!sheet.currentMessage
            text: sheet.currentMessage
            Accessible.role: Accessible.StaticText
        }
        Caption {
            visible: fileRows.count === 0
            text: "Nothing to show yet."
        }
        ListView {
            id: fileRows
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 6
            ScrollBar.vertical: ScrollBar {}
            model: sheet.page === "remote" ? (sheet.peerId === sheet.transferStore.remotePeer ? sheet.transferStore.remoteShares : [])
                 : sheet.page === "own" ? sheet.transferStore.shares
                 : sheet.page === "downloads" ? sheet.transferStore.downloads : sheet.transferStore.tasks
            delegate: Rectangle {
                id: fileRow
                required property var modelData
                width: ListView.view.width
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
                    Caption { text: fileRow.modelData.name; font.bold: true }
                    Caption {
                        color: sheet.appWindow.hint
                        text: sheet.readable(fileRow.modelData.size)
                              + (fileRow.modelData.status ? " · " + fileRow.modelData.status : "")
                    }
                    ProgressBar {
                        Layout.fillWidth: true
                        visible: sheet.page === "transfers" && !!fileRow.modelData.active && fileRow.modelData.moved > 0
                        from: 0
                        to: Math.max(1, fileRow.modelData.size || 0)
                        value: fileRow.modelData.moved || 0
                    }
                    Flow {
                        Layout.fillWidth: true
                        Layout.preferredHeight: childrenRect.height
                        spacing: 5
                        FileAction {
                            visible: sheet.page === "remote"
                            text: "Download"
                            onClicked: {
                                const file = fileRow.modelData
                                if (file.size > 100000000) {
                                    sheet.confirmDownload = {"peer": sheet.peerId, "id": file.id, "name": file.name}
                                    approveDownload.open()
                                } else sheet.transferStore.download(sheet.peerId, file.id, false)
                            }
                        }
                        FileAction {
                            visible: sheet.page === "own"
                            objectName: "removeSharedFile"
                            text: "Remove from sharing"
                            onClicked: {
                                sheet.confirmUnshare = {"id": fileRow.modelData.id, "name": fileRow.modelData.name}
                                removeShareDialog.open()
                            }
                        }
                        FileAction {
                            visible: sheet.page === "downloads"
                            text: "Open"
                            onClicked: {
                                const url = sheet.transferStore.copyUrl(fileRow.modelData.id)
                                if (url.toString()) Qt.openUrlExternally(url)
                            }
                        }
                        FileAction {
                            visible: sheet.page === "downloads"
                            text: "Delete file"
                            onClicked: {
                                sheet.confirmDelete = {"id": fileRow.modelData.id, "name": fileRow.modelData.name}
                                deleteFile.open()
                            }
                        }
                        FileAction {
                            visible: sheet.page === "downloads"
                            text: "Clear entry"
                            onClicked: sheet.transferStore.removeDownload(fileRow.modelData.id, false)
                        }
                        FileAction {
                            visible: sheet.page === "transfers" && !!fileRow.modelData.approve
                            text: "Accept"
                            onClicked: sheet.transferStore.accept(fileRow.modelData.id)
                        }
                        FileAction {
                            visible: sheet.page === "transfers" && !!fileRow.modelData.approve
                            text: "Decline"
                            onClicked: sheet.transferStore.decline(fileRow.modelData.id)
                        }
                        FileAction {
                            visible: sheet.page === "transfers" && !!fileRow.modelData.active && !fileRow.modelData.approve
                            text: "Cancel"
                            onClicked: sheet.transferStore.cancel(fileRow.modelData.id)
                        }
                    }
                }
            }
        }
    }
    FileDialog {
        id: picker
        objectName: "sharedFilesPicker"
        title: "Choose files to share"
        fileMode: FileDialog.OpenFiles
        onAccepted: sheet.transferStore.addShares(selectedFiles)
    }
    FileConfirmation {
        id: approveDownload
        title: "Confirm large download"
        contentItem: Label {
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            text: "Download " + (sheet.confirmDownload ? sheet.confirmDownload.name : "this file") + "? It is over 100 MB."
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
        title: "Remove from sharing?"
        contentItem: Label {
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            text: "Remove " + (sheet.confirmUnshare ? sheet.confirmUnshare.name : "this item")
                  + " from your Shared Files? The original file stays on this device."
        }
        onAccepted: if (sheet.confirmUnshare) sheet.transferStore.removeShare(sheet.confirmUnshare.id)
        onClosed: sheet.confirmUnshare = null
    }
    FileConfirmation {
        id: deleteFile
        title: "Delete downloaded copy?"
        contentItem: Label {
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            text: "Delete " + (sheet.confirmDelete ? sheet.confirmDelete.name : "this local file") + " from this device?"
        }
        onAccepted: if (sheet.confirmDelete) sheet.transferStore.removeDownload(sheet.confirmDelete.id, true)
    }
}
