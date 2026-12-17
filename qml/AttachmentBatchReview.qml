pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic as Basic
import QtQuick.Layouts

Basic.Popup {
    id: review
    objectName: "attachmentBatchReview"
    required property var app
    property var record: null
    signal confirmed(var draft)
    parent: Basic.Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(440, app.width - 24)
    padding: 12
    modal: true
    focus: true
    closePolicy: Basic.Popup.CloseOnEscape
    background: Rectangle { radius: 12; color: review.app.sidebar; border.color: review.app.divider }
    function present(files, owner) {
        record = { files: Array.from(files), owner: owner }
        open()
    }
    function approve() {
        const accepted = record
        close()
        if (accepted) confirmed(accepted)
    }
    onClosed: record = null
    component ReviewButton: NLButton {
        base: review.app.raised
        ink: review.app.ink
        stroke: review.app.divider
        focusColor: review.app.accent
    }
    contentItem: ColumnLayout {
        spacing: 8
        Basic.Label {
            Layout.fillWidth: true
            color: review.app.ink
            font.bold: true
            text: review.record ? qsTr("Send %1 files?").arg(review.record.files.length) : ""
        }
        ListView {
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(contentHeight, Math.max(75, review.app.height - 185), 280)
            model: review.record ? review.record.files : []
            clip: true
            spacing: 3
            Basic.ScrollBar.vertical: Basic.ScrollBar {}
            delegate: AttachmentReviewRow {
                required property var modelData
                required property int index
                objectName: "reviewFile_" + index
                app: review.app
                width: ListView.view.width - 12
                name: modelData.name || ""
            }
        }
        RowLayout {
            Layout.alignment: Qt.AlignRight
            ReviewButton { objectName: "cancelBatchSend"; text: qsTr("Cancel"); onClicked: review.close() }
            ReviewButton {
                objectName: "confirmBatchSend"
                text: qsTr("Send files")
                base: review.app.accent
                ink: review.app.accentInk
                onClicked: review.approve()
            }
        }
    }
}
