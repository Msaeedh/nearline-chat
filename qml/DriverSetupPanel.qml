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
    visible: !!backend && backend.available
    spacing: 5
    Label {
        text: qsTr("Windows driver setup")
        color: card.app.ink
        font.bold: true
    }
    Label {
        Layout.fillWidth: true
        text: qsTr("Phone microphone: use the official VB-CABLE Pack46. The separate virtual display driver is not available for in-app installation in this preview.")
        wrapMode: Text.Wrap
        color: card.app.hint
    }
    RowLayout {
        NLButton {
            base: card.app.raised; ink: card.app.ink; stroke: card.app.divider; focusColor: card.app.accent
            text: qsTr("Get official VB-CABLE")
            enabled: !card.backend.busy
            onClicked: Qt.openUrlExternally("https://vb-audio.com/Cable/")
        }
        NLButton {
            base: card.app.raised; ink: card.app.ink; stroke: card.app.divider; focusColor: card.app.accent
            text: qsTr("Install from ZIP…")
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
            text: qsTr("Nearline checks the official ZIP and installer signature. If verified, Windows will ask for administrator approval. Continue in the VB-Audio installer and restart only if it asks.")
            wrapMode: Text.Wrap
        }
        onAccepted: card.backend.installVbCable(card.candidate)
        onClosed: card.candidate = ""
    }
}
