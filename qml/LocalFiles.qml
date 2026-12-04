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
    readonly property bool compact: width < 500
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
    padding: 14
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    background: Rectangle {
        color: sheet.appWindow.canvas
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
    }
    ColumnLayout {
        anchors.fill: parent
        spacing: 10
        RowLayout {
            Layout.fillWidth: true
            Caption {
                font.pixelSize: sheet.compact ? 20 : 24
                font.bold: true
                text: sheet.page === "remote" ? sheet.peerName + " · Shared files"
                    : sheet.page === "own" ? "My shared files"
                    : sheet.page === "downloads" ? "Downloads" : "Transfers"
            }
            Button { text: "Done"; onClicked: sheet.close() }
        }
        Flow {
            Layout.fillWidth: true
            Layout.preferredHeight: childrenRect.height
            spacing: 5
            Button { text: "Transfers"; checked: sheet.page === "transfers"; onClicked: sheet.page = "transfers" }
            Button { text: "Downloads"; checked: sheet.page === "downloads"; onClicked: sheet.page = "downloads" }
            Button { text: "My shares"; checked: sheet.page === "own"; onClicked: sheet.page = "own" }
        }
        Caption {
            text: sheet.page === "remote" ? "Download from this device on trusted Wi-Fi. Files over 100 MB ask you to confirm."
                : sheet.page === "own" ? "Select files individually. Nearline lists the originals without copying them. Anyone running Nearline on this trusted network can browse and download your selection."
                : sheet.page === "downloads" ? "Manage saved copies and download history separately."
                : "Nearby transfers and approval requests. Pending sends can be canceled here."
        }
        Button {
            text: sheet.page === "own" ? "Add a file" : "Reload shared list"
            visible: sheet.page === "own" || sheet.page === "remote"
            onClicked: if (sheet.page === "own") picker.open(); else sheet.transferStore.browse(sheet.peerId)
        }
        Button {
            text: "Open downloads folder"
            visible: sheet.page === "downloads" && Qt.platform.os !== "android" && Qt.platform.os !== "ios"
            onClicked: Qt.openUrlExternally(sheet.transferStore.downloadsFolder())
        }
        Caption {
            visible: !!sheet.transferStore.message
            text: sheet.transferStore.message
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
            model: sheet.page === "remote" ? sheet.transferStore.remoteShares
                 : sheet.page === "own" ? sheet.transferStore.shares
                 : sheet.page === "downloads" ? sheet.transferStore.downloads : sheet.transferStore.tasks
            delegate: Rectangle {
                required property var modelData
                width: ListView.view.width
                height: rowBody.implicitHeight + 20
                color: "transparent"
                border.color: sheet.appWindow.divider
                radius: 10
                ColumnLayout {
                    id: rowBody
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: 10
                    Caption { text: modelData.name; font.bold: true }
                    Caption {
                        text: sheet.readable(modelData.size) + (modelData.status ? " · " + modelData.status : "")
                    }
                    ProgressBar {
                        Layout.fillWidth: true
                        visible: sheet.page === "transfers" && !!modelData.active && modelData.moved > 0
                        from: 0
                        to: Math.max(1, modelData.size || 0)
                        value: modelData.moved || 0
                    }
                    Flow {
                        Layout.fillWidth: true
                        Layout.preferredHeight: childrenRect.height
                        spacing: 5
                        Button {
                            visible: sheet.page === "remote"
                            text: "Download"
                            onClicked: {
                                if (modelData.size > 100000000) {
                                    sheet.confirmDownload = {"peer": sheet.peerId, "id": modelData.id, "name": modelData.name}
                                    approveDownload.open()
                                } else sheet.transferStore.download(sheet.peerId, modelData.id, false)
                            }
                        }
                        Button {
                            visible: sheet.page === "own"
                            text: "Stop sharing"
                            onClicked: sheet.transferStore.removeShare(modelData.id)
                        }
                        Button {
                            visible: sheet.page === "downloads"
                            text: "Open"
                            onClicked: {
                                const url = sheet.transferStore.copyUrl(modelData.id)
                                if (url.toString()) Qt.openUrlExternally(url)
                            }
                        }
                        Button {
                            visible: sheet.page === "downloads"
                            text: "Delete file"
                            onClicked: { sheet.confirmDelete = {"id":modelData.id, "name":modelData.name}; deleteFile.open() }
                        }
                        Button {
                            visible: sheet.page === "downloads"
                            text: "Clear entry"
                            onClicked: sheet.transferStore.removeDownload(modelData.id, false)
                        }
                        Button {
                            visible: sheet.page === "transfers" && !!modelData.approve
                            text: "Accept"
                            onClicked: sheet.transferStore.accept(modelData.id)
                        }
                        Button {
                            visible: sheet.page === "transfers" && !!modelData.approve
                            text: "Decline"
                            onClicked: sheet.transferStore.decline(modelData.id)
                        }
                        Button {
                            visible: sheet.page === "transfers" && !!modelData.active && !modelData.approve
                            text: "Cancel"
                            onClicked: sheet.transferStore.cancel(modelData.id)
                        }
                    }
                }
            }
        }
    }
    FileDialog {
        id: picker
        title: "Choose an original to share"
        fileMode: FileDialog.OpenFile
        onAccepted: sheet.transferStore.addShare(selectedFile)
    }
    Dialog {
        id: approveDownload
        anchors.centerIn: parent
        title: "Confirm large download"
        modal: true
        standardButtons: Dialog.Ok | Dialog.Cancel
        Label {
            width: Math.min(sheet.width - 60, 300)
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            text: "Download " + (sheet.confirmDownload ? sheet.confirmDownload.name : "this file") + "? It is over 100 MB."
        }
        onAccepted: if (sheet.confirmDownload) {
            const item = sheet.confirmDownload
            if (sheet.transferStore.download(item.peer, item.id, true)) sheet.page = "transfers"
        }
    }
    Dialog {
        id: deleteFile
        anchors.centerIn: parent
        title: "Delete downloaded copy?"
        modal: true
        standardButtons: Dialog.Ok | Dialog.Cancel
        Label {
            width: Math.min(sheet.width - 60, 300)
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            text: "Delete " + (sheet.confirmDelete ? sheet.confirmDelete.name : "this local file") + " from this device?"
        }
        onAccepted: if (sheet.confirmDelete) sheet.transferStore.removeDownload(sheet.confirmDelete.id, true)
    }
}
