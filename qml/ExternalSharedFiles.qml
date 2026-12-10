pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs

Dialog {
    id: sheet
    required property var app
    required property var relay
    required property string peerId
    property int revision: 0
    property string notice: ""
    property var choosingRelay: null
    property string choosingPeer: ""
    readonly property var catalog: localTransfers.shares.filter(file => file.size > 0 && file.size <= 50000000)
    readonly property var share: {
        const updated = revision
        const roster = relay ? relay.peers : []
        const connection = relay ? relay.state : ""
        return relay && peerId.length ? relay.externalShareState(peerId) : ({})
    }
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(parent.width - 28, 460)
    padding: 18
    modal: true
    title: qsTr("Shared Files · Internet")
    standardButtons: Dialog.Close
    palette.window: app.raised
    palette.windowText: app.ink
    palette.text: app.ink
    palette.highlight: app.accent
    background: Rectangle {
        color: sheet.app.raised
        border.color: sheet.app.divider
        radius: 16
    }
    Connections {
        target: sheet.relay
        function onExternalSharesChanged() { sheet.revision++ }
    }
    onPeerIdChanged: {
        if (visible) close()
        notice = ""
    }
    onRelayChanged: {
        if (visible) close()
        notice = ""
    }
    onAboutToShow: notice = ""
    component Detail: Label {
        Layout.fillWidth: true
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
        color: sheet.app.hint
    }
    component ShareButton: NLButton {
        base: sheet.app.sidebar
        ink: sheet.app.ink
        stroke: sheet.app.divider
        focusColor: sheet.app.accent
        Layout.fillWidth: true
    }
    contentItem: ScrollView {
        LayoutMirroring.enabled: !!sheet.app.rtl
        LayoutMirroring.childrenInherit: true
        implicitHeight: Math.min(content.implicitHeight, Math.max(130, sheet.parent.height - 155))
        contentWidth: availableWidth
        clip: true
        ColumnLayout {
            id: content
            width: parent.width
            spacing: 10
            Detail {
                text: sheet.share.peerName ? qsTr("Private share with ") + sheet.share.peerName : qsTr("No room member selected.")
                color: sheet.app.ink
                font.bold: true
            }
            Detail {
                text: qsTr("Choose one file to offer to this person. They see only its name until you approve their download request. The file arrives in this private chat, not in the room. Your local Shared Files list stays private.")
            }
            Detail {
                visible: !sheet.relay || !sheet.relay.externalSharingSupported || !sheet.share.ready
                text: !sheet.relay || !sheet.relay.externalSharingSupported
                      ? qsTr("Private Internet shares need an updated HTTPS relay. They are not available in device-hosted rooms.")
                      : sheet.share.peerSupports ? qsTr("Both members must be online to share.")
                      : qsTr("This person needs an updated Nearline app and must be online.")
            }
            Detail {
                visible: !!sheet.share.incomingName
                text: (sheet.share.incomingName || "") + " · " + ({
                     offered: "offered to you", requested: "waiting for approval", declined: "request declined",
                     sent: "sent to this chat", unavailable: "no longer available", withdraw: "offer withdrawn"
                }[sheet.share.incomingState] || "")
                color: sheet.app.ink
            }
            ShareButton {
                visible: sheet.share.incomingState === "offered"
                enabled: !!sheet.share.ready
                text: qsTr("Request download")
                onClicked: sheet.notice = sheet.relay.requestExternalShare(sheet.peerId) ? "" : qsTr("Could not send request. Try again.")
            }
            Detail {
                visible: !!sheet.share.offeredName
                text: qsTr("Your offer: ") + (sheet.share.offeredName || "") + " · " + ({
                    offered: "waiting for a request", requested: "download requested", sending: "sending to this chat"
                }[sheet.share.offerState] || "")
                color: sheet.app.ink
            }
            RowLayout {
                visible: sheet.share.offerState === "requested"
                Layout.fillWidth: true
                ShareButton {
                    text: qsTr("Approve & send")
                    enabled: !!sheet.share.ready
                    onClicked: sheet.notice = sheet.relay.resolveExternalShare(sheet.peerId, true) ? "" : qsTr("Could not send the file. Try again.")
                }
                ShareButton {
                    text: qsTr("Decline")
                    enabled: !!sheet.share.ready
                    onClicked: sheet.notice = sheet.relay.resolveExternalShare(sheet.peerId, false) ? "" : qsTr("Could not decline right now. You can withdraw instead.")
                }
            }
            ShareButton {
                visible: sheet.share.offerState === "offered" || sheet.share.offerState === "requested"
                text: qsTr("Withdraw offer")
                onClicked: if (sheet.relay.withdrawExternalShare(sheet.peerId)) sheet.notice = qsTr("Offer withdrawn.")
            }
            AttachmentUploadStatus {
                Layout.fillWidth: true
                upload: sheet.relay ? sheet.relay.attachmentUpload : null
                destination: sheet.peerId
                ink: sheet.app.hint
                accent: sheet.app.accent
                track: sheet.app.divider
            }
            RowLayout {
                visible: !!sheet.share.canOffer && sheet.catalog.length > 0
                Layout.fillWidth: true
                NLComboBox {
                    theme: sheet.app
                    id: catalogPicker
                    Layout.fillWidth: true
                    enabled: !!sheet.share.ready
                    model: sheet.catalog
                    textRole: "name"
                    valueRole: "id"
                    Accessible.name: qsTr("File from your local Shared Files")
                }
                NLButton {
                    text: qsTr("Offer selected")
                    base: sheet.app.sidebar
                    ink: sheet.app.ink
                    stroke: sheet.app.divider
                    enabled: !!sheet.share.ready && catalogPicker.currentIndex >= 0
                    onClicked: sheet.notice = sheet.relay.offerExternalCatalogShare(
                        sheet.peerId, localTransfers, catalogPicker.currentValue)
                        ? "" : qsTr("Could not offer this shared file. Choose a readable file up to 50 MB.")
                }
            }
            ShareButton {
                visible: !sheet.share.offeredName
                enabled: !!sheet.share.ready && !!sheet.share.canOffer
                text: qsTr("Choose another file to offer")
                onClicked: {
                    sheet.choosingRelay = sheet.relay
                    sheet.choosingPeer = sheet.peerId
                    picker.open()
                }
            }
            Detail {
                visible: !sheet.share.canOffer && !sheet.share.offeredName && !!sheet.share.ready
                text: qsTr("This room already has an offer to another member. Finish or withdraw it first.")
            }
            Detail {
                text: (sheet.relay && sheet.relay.externalShareAutoApprove
                       ? qsTr("Automatic approval is on for new offers (Settings → Chat).")
                       : qsTr("New offers need your approval by default."))
                      + qsTr(" Offers expire after 10 minutes.")
            }
            Detail {
                visible: sheet.notice.length > 0
                text: sheet.notice
            }
        }
    }
    FileDialog {
        id: picker
        title: qsTr("Choose one file to offer")
        onAccepted: {
            if (sheet.visible && sheet.peerId === sheet.choosingPeer && sheet.relay === sheet.choosingRelay) {
                const payload = attachments.prepareFile(selectedFile)
                sheet.notice = payload.kind && sheet.relay.offerExternalShare(sheet.choosingPeer, payload)
                               ? "" : qsTr("Could not offer the file. Choose a readable file up to 50 MB and check the connection.")
            }
            sheet.choosingRelay = null
            sheet.choosingPeer = ""
        }
        onRejected: {
            sheet.choosingRelay = null
            sheet.choosingPeer = ""
        }
    }
}
