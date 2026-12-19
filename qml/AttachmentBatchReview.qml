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
    signal filesChanged(var draft)
    property bool editOnly: false
    property var selected: []
    function sizeText(size) {
        const bytes = Number(size)
        if (!Number.isFinite(bytes) || bytes < 0) return qsTr("Unavailable")
        if (bytes < 1000) return bytes + " B"
        if (bytes < 1000000) return (bytes / 1000).toFixed(1) + " KB"
        if (bytes < 1000000000) return (bytes / 1000000).toFixed(1) + " MB"
        return (bytes / 1000000000).toFixed(2) + " GB"
    }
    function toggle(i, checked) {
        selected = checked ? (selected.includes(i) ? selected : selected.concat([i]))
                           : selected.filter(item => item !== i)
    }
    function removeSelected() {
        if (!record || !selected.length) return
        const files = record.files.filter((_, i) => !selected.includes(i))
        selected = []
        record = { files: files, owner: record.owner }
        filesChanged(record)
        if (!files.length) close()
    }
    parent: Basic.Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(440, app.width - 24)
    padding: 12
    modal: true
    focus: true
    closePolicy: Basic.Popup.CloseOnEscape
    background: Rectangle { radius: 12; color: review.app.sidebar; border.color: review.app.divider }
    function present(files, owner, browsing) {
        editOnly = browsing === true
        selected = []
        record = { files: Array.from(files), owner: owner }
        open()
    }
    function approve() {
        const accepted = record
        close()
        if (accepted) confirmed(accepted)
    }
    onClosed: { record = null; selected = [] }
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
            text: review.record ? (review.editOnly ? qsTr("%1 files staged") : qsTr("Send %1 files?")).arg(review.record.files.length) : ""
        }
        ListView {
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(contentHeight, Math.max(75, review.app.height - 185), 280)
            model: review.record ? review.record.files : []
            clip: true
            spacing: 3
            Basic.ScrollBar.vertical: Basic.ScrollBar { LayoutMirroring.enabled: false; anchors.right: parent.right }
            delegate: RowLayout {
                id: stagedRow
                required property var modelData
                required property int index
                width: ListView.view.width - 12
                LayoutMirroring.enabled: false
                Basic.CheckBox {
                    objectName: "selectStagedFile_" + stagedRow.index
                    checked: review.selected.includes(stagedRow.index)
                    Accessible.name: qsTr("Select %1").arg(stagedRow.modelData.name || "")
                    onToggled: review.toggle(stagedRow.index, checked)
                    palette.highlight: review.app.accent
                    palette.base: review.app.canvas
                    palette.text: review.app.ink
                }
                AttachmentReviewRow {
                    objectName: "reviewFile_" + stagedRow.index
                    Layout.fillWidth: true
                    app: review.app
                    name: stagedRow.modelData.name || ""
                    sizeLabel: review.sizeText(stagedRow.modelData.size)
                }
            }
        }
        Flow {
            Layout.fillWidth: true
            visible: review.selected.length > 0
            spacing: 5
            ReviewButton {
                text: qsTr("Remove")
                objectName: "removeStagedFiles"
                onClicked: review.removeSelected()
            }
            ReviewButton {
                text: qsTr("All")
                onClicked: {
                    if (!review.record) return
                    const count = review.record.files.length
                    review.selected = review.selected.length === count ? [] : review.record.files.map((_, i) => i)
                }
            }
            ReviewButton { text: qsTr("Clear selection"); onClicked: review.selected = [] }
        }
        RowLayout {
            Layout.alignment: Qt.AlignRight
            ReviewButton { objectName: "cancelBatchSend"; text: review.editOnly ? qsTr("Done") : qsTr("Cancel"); onClicked: review.close() }
            ReviewButton {
                objectName: "confirmBatchSend"
                visible: !review.editOnly
                enabled: !!review.record && review.record.files.length > 0
                text: qsTr("Send files")
                base: review.app.accent
                ink: review.app.accentInk
                onClicked: review.approve()
            }
        }
    }
}
