pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs

ColumnLayout {
    id: view
    required property var app
    required property var link
    readonly property var snapshot: link.snapshot
    readonly property bool pageValid: !!snapshot && snapshot.pages > 0
    readonly property bool uploading: !!link.uploading
    readonly property bool busy: uploading || (pageValid && snapshot.busy)
    readonly property string activeDeck: snapshot.deck || ""
    property bool galleryOpen: false
    property int galleryStart: 0
    onActiveDeckChanged: {
        if (galleryOpen) {
            galleryOpen = false
            link.clearThumbnails()
        }
    }
    function galleryPage(first) {
        const last = Math.max(0, Math.floor((snapshot.pages - 1) / 9) * 9)
        galleryStart = Math.max(0, Math.min(last, first))
        link.requestThumbnails(galleryStart)
    }
    function leaveGallery() {
        galleryOpen = false
        link.clearThumbnails()
    }
    spacing: 10

    FileDialog {
        id: pdfPicker
        title: qsTr("Choose a presentation file on this phone")
        fileMode: FileDialog.OpenFile
        nameFilters: [qsTr("Presentation files (*.pdf *.jpg *.jpeg *.png *.webp *.mp4 *.webm *.wav *.mp3 *.m4a *.ogg *.flac)")]
        onAccepted: if (view.link.connected) view.link.uploadPdf(selectedFile)
    }

    component PresenterAction: NLButton {
        base: view.app.raised
        ink: view.app.ink
        stroke: view.app.divider
        focusColor: view.app.accent
        Layout.fillWidth: true
        Layout.minimumWidth: 0
    }

    Label {
        Layout.fillWidth: true
        text: qsTr("Presentation remote · Private preview")
        font.bold: true
        color: view.app.ink
    }
    Label {
        Layout.fillWidth: true
        text: view.link.connected
            ? (view.pageValid ? (view.snapshot.live ? qsTr("Live on the selected PC display") : qsTr("Audience display covered"))
                            : qsTr("Choose a presentation file on this phone or choose one on the linked PC."))
            : view.link.message || qsTr("Enable this phone on the presentation panel on your PC.")
        wrapMode: Text.Wrap
        color: view.app.hint
    }
    PresenterAction {
        objectName: "presenterUploadPdf"
        visible: view.link.connected && !!view.snapshot.canStage && !view.uploading
        enabled: !view.busy
        text: qsTr("Choose file on this phone")
        onClicked: pdfPicker.open()
    }
    ColumnLayout {
        Layout.fillWidth: true
        visible: view.uploading
        ProgressBar {
            Layout.fillWidth: true
            from: 0
            to: Math.max(1, view.link.uploadSize || 0)
            value: view.link.uploaded || 0
            indeterminate: !view.link.uploadSize || !view.link.uploadCancelable
            Accessible.name: qsTr("Uploading presentation file")
        }
        PresenterAction {
            objectName: "presenterCancelPdf"
            visible: !!view.link.uploadCancelable
            text: qsTr("Cancel file upload")
            onClicked: view.link.cancelUpload()
        }
    }
    Label {
        Layout.fillWidth: true
        visible: view.link.connected && !!view.link.message
        text: view.link.message || ""
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
        color: view.app.hint
    }
    Label {
        Layout.fillWidth: true
        visible: view.pageValid
        text: view.pageValid ? qsTr("%1 · %2 of %3").arg(view.snapshot.title).arg(view.snapshot.page + 1).arg(view.snapshot.pages) : ""
        textFormat: Text.PlainText
        elide: Text.ElideRight
        color: view.app.ink
    }
    Image {
        visible: view.pageValid && !view.galleryOpen
        Layout.fillWidth: true
        Layout.preferredHeight: visible ? 210 : 0
        source: view.pageValid ? view.snapshot.preview || "" : ""
        fillMode: Image.PreserveAspectFit
        sourceSize.width: 640
        sourceSize.height: 480
        cache: false
    }
    Label {
        visible: text.length > 0
        Layout.fillWidth: true
        text: view.snapshot.message || ""
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
        color: view.app.hint
    }
    PresenterAction {
        objectName: "presenterGalleryToggle"
        visible: view.pageValid && view.activeDeck.length > 0
        text: view.galleryOpen ? qsTr("Back to presentation") : qsTr("Browse pages")
        enabled: !view.busy
        onClicked: {
            if (view.galleryOpen) view.leaveGallery()
            else {
                view.galleryOpen = true
                view.galleryPage(Math.floor(view.snapshot.page / 9) * 9)
            }
        }
    }
    GridLayout {
        Layout.fillWidth: true
        visible: view.galleryOpen
        columns: 3
        columnSpacing: 6
        rowSpacing: 6
        Repeater {
            model: view.galleryOpen ? Math.max(0, Math.min(9, view.snapshot.pages - view.galleryStart)) : 0
            PresenterAction {
                id: tile
                required property int index
                readonly property int pageNumber: view.galleryStart + index
                Layout.preferredWidth: 1
                Layout.preferredHeight: 88
                objectName: "presenterThumbnail_" + pageNumber
                Accessible.name: qsTr("Page %1").arg(pageNumber + 1)
                filled: pageNumber === view.snapshot.page
                base: filled ? view.app.accent : view.app.raised
                ink: filled ? view.app.accentInk : view.app.ink
                enabled: !view.busy
                contentItem: ColumnLayout {
                    spacing: 1
                    Image {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        source: view.link.thumbnails[String(tile.pageNumber)] || ""
                        sourceSize.width: 192
                        sourceSize.height: 144
                        fillMode: Image.PreserveAspectFit
                        cache: false
                    }
                    Label {
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignHCenter
                        text: tile.pageNumber + 1
                        color: tile.ink
                    }
                }
                onClicked: {
                    if (view.link.control(view.snapshot.live ? "jump" : "preview", pageNumber))
                        view.leaveGallery()
                }
            }
        }
    }
    RowLayout {
        Layout.fillWidth: true
        visible: view.galleryOpen
        PresenterAction {
            objectName: "presenterGalleryBefore"
            text: qsTr("Earlier pages")
            enabled: view.galleryStart > 0
            onClicked: view.galleryPage(view.galleryStart - 9)
        }
        PresenterAction {
            objectName: "presenterGalleryAfter"
            text: qsTr("Later pages")
            enabled: view.galleryStart + 9 < view.snapshot.pages
            onClicked: view.galleryPage(view.galleryStart + 9)
        }
    }
    RowLayout {
        Layout.fillWidth: true
        visible: view.pageValid && !view.galleryOpen
        PresenterAction {
            objectName: "presenterPhonePrevious"
            text: qsTr("Previous")
            enabled: !view.busy && view.snapshot.page > 0
            onClicked: view.link.control(view.snapshot.live ? "jump" : "preview", view.snapshot.page - 1)
        }
        PresenterAction {
            objectName: "presenterPhoneNext"
            text: qsTr("Next")
            enabled: !view.busy && view.snapshot.page + 1 < view.snapshot.pages
            onClicked: view.link.control(view.snapshot.live ? "jump" : "preview", view.snapshot.page + 1)
        }
    }
    RowLayout {
        Layout.fillWidth: true
        visible: view.pageValid && !view.galleryOpen
        SpinBox {
            id: pagePicker
            objectName: "presenterPhonePage"
            Layout.fillWidth: true
            from: 1
            to: Math.max(1, view.snapshot.pages || 1)
            editable: true
            Accessible.name: qsTr("Page number")
        }
        PresenterAction {
            objectName: "presenterPhoneJump"
            text: qsTr("Go")
            enabled: !view.busy
            onClicked: view.link.control(view.snapshot.live ? "jump" : "preview", pagePicker.value - 1)
        }
    }
    NLComboBox {
        id: coverStyle
        Layout.fillWidth: true
        visible: view.pageValid && !view.galleryOpen
        theme: view.app
        Accessible.name: qsTr("Audience cover")
        model: [qsTr("Black cover"), qsTr("White cover"), qsTr("Neutral cover")]
    }
    RowLayout {
        Layout.fillWidth: true
        visible: view.pageValid && !view.galleryOpen
        PresenterAction {
            objectName: "presenterPhonePlayback"
            text: view.snapshot.live ? qsTr("Pause") : view.snapshot.paused ? qsTr("Resume") : qsTr("Present")
            enabled: !view.uploading && (!view.busy || !!view.snapshot.live)
            onClicked: view.link.control(view.snapshot.live ? "pause" : view.snapshot.paused ? "resume" : "start", coverStyle.currentIndex)
        }
        PresenterAction {
            objectName: "presenterPhoneEnd"
            enabled: !view.uploading
            text: qsTr("End and keep covered")
            onClicked: view.link.control("end", coverStyle.currentIndex)
        }
    }
}
