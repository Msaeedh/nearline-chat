pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs

ColumnLayout {
    id: card
    property var backend: null
    property var app: null
    property url candidate
    property bool fetchOnline: true
    visible: !!backend && backend.available
    spacing: 5
    Label {
        text: qsTr("Windows driver setup")
        color: card.app.ink
        font.bold: true
    }
    Label {
        Layout.fillWidth: true
        text: qsTr("You can add a virtual audio route with VB-CABLE. If already installed, restart Windows if requested and check the route again.")
        wrapMode: Text.Wrap
        color: card.app.hint
    }
    Flow {
        Layout.fillWidth: true
        Layout.preferredHeight: implicitHeight
        spacing: 5
        NLButton {
            base: card.app.raised; ink: card.app.ink; stroke: card.app.divider; focusColor: card.app.accent
            width: Math.min(implicitWidth, parent.width)
            text: qsTr("Download and install VB-CABLE")
            enabled: !card.backend.busy
            onClicked: { card.fetchOnline = true; confirmation.open() }
        }
        NLButton {
            base: card.app.raised; ink: card.app.ink; stroke: card.app.divider; focusColor: card.app.accent
            width: Math.min(implicitWidth, parent.width)
            text: qsTr("Use local ZIP…")
            enabled: !card.backend.busy
            onClicked: picker.open()
        }
    }
    Label {
        Layout.fillWidth: true
        visible: text.length > 0
        text: card.backend ? card.backend.status : ""
        wrapMode: Text.Wrap
        color: card.app.hint
    }
    FileDialog {
        id: picker
        title: qsTr("Select the official VB-CABLE Pack46 ZIP")
        fileMode: FileDialog.OpenFile
        nameFilters: [qsTr("Driver archive (*.zip)")]
        onAccepted: {
            card.fetchOnline = false
            card.candidate = selectedFile
            confirmation.open()
        }
    }
    Dialog {
        id: confirmation
        title: qsTr("Start VB-Audio driver setup?")
        modal: true
        standardButtons: Dialog.Ok | Dialog.Cancel
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(430, parent.width - 24)
        contentItem: Label {
            text: card.fetchOnline
                ? qsTr("Nearline will download VB-CABLE Pack46 from VB-Audio and check the ZIP and installer signature. Windows will ask for administrator approval. Follow the vendor setup and restart if requested.")
                : qsTr("Nearline checks the ZIP and installer signature. Windows will ask for administrator approval. Follow the vendor setup and restart if requested.")
            wrapMode: Text.Wrap
        }
        onAccepted: {
            if (card.fetchOnline) card.backend.downloadAndInstallVbCable()
            else card.backend.installVbCable(card.candidate)
        }
        onClosed: card.candidate = ""
    }
}
