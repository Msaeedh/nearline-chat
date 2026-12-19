pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Popup {
    id: sheet
    required property var app
    required property var destinations
    signal clipboardChosen(var urls, string plain)
    property bool clipboardEnabled: false
    signal destinationChosen(var target, var urls, string plain)
    property var files: []
    property string plain: ""
    readonly property bool hasShare: files.length > 0 || plain.length > 0
    property string problem: ""
    property bool retainedByChat: false
    property int destination: -1
    property url photo: ""
    objectName: "incomingShare"
    anchors.centerIn: Overlay.overlay
    width: Math.min(484, app.width - 22)
    height: Math.min(540, Math.max(220, app.height - 44 - app.keyboardLift))
    modal: true
    focus: true
    closePolicy: Popup.CloseOnEscape
    palette.window: app.sidebar
    palette.windowText: app.ink
    palette.text: app.ink
    palette.base: app.canvas
    palette.button: app.raised
    palette.buttonText: app.ink
    palette.highlight: app.accent
    palette.highlightedText: app.accentInk
    font.family: app.font.family
    background: Rectangle { radius: 15; color: sheet.app.sidebar; border.color: sheet.app.divider }
    component Caption: Label {
        color: sheet.app.ink
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
    }
    component Action: NLButton {
        base: sheet.app.raised
        ink: sheet.app.ink
        stroke: sheet.app.divider
        focusColor: sheet.app.accent
    }
    function present(data) {
        files = data.files || []
        plain = data.text || ""
        problem = data.error || ""
        destination = -1
        retainedByChat = false
        photo = files.length === 1 && files[0].image ? attachments.sharedPhotoPreview(files[0].url) : ""
        open()
    }
    function staged() {
        retainedByChat = true
        close()
    }
    onClosed: {
        profileConfirm.close()
        if (!retainedByChat) attachments.discardIncomingShare(files)
        files = []
        plain = ""
        photo = ""
    }
    contentItem: ColumnLayout {
        spacing: 9
        RowLayout {
            Caption {
                Layout.fillWidth: true
                font.pixelSize: 20
                font.bold: true
                text: qsTr("Share to Nearline")
            }
            Action { text: qsTr("Cancel"); onClicked: sheet.close() }
        }
        Caption {
            Layout.fillWidth: true
            text: qsTr("Choose a destination. Nothing is sent until you press Send in the conversation.")
            visible: sheet.hasShare
        }
        Image {
            visible: String(sheet.photo).length > 0
            Layout.alignment: Qt.AlignHCenter
            Layout.preferredHeight: visible ? 92 : 0
            Layout.preferredWidth: visible ? 92 : 0
            source: sheet.photo
            fillMode: Image.PreserveAspectFit
            Accessible.name: qsTr("Shared photo preview")
        }
        Caption {
            Layout.fillWidth: true
            Layout.fillHeight: visible
            visible: sheet.plain.length > 0
            text: sheet.plain
            elide: Text.ElideRight
            maximumLineCount: 6
        }
        ListView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: sheet.files.length > 0
            clip: true
            spacing: 4
            model: sheet.files
            ScrollBar.vertical: ScrollBar { LayoutMirroring.enabled: false; anchors.right: parent.right }
            delegate: AttachmentReviewRow {
                required property var modelData
                app: sheet.app
                width: ListView.view.width - 12
                name: modelData.name
                sizeLabel: attachments.displaySize(modelData)
            }
        }
        Caption {
            Layout.fillWidth: true
            text: sheet.problem
            visible: text.length > 0
        }
        NLComboBox {
            theme: sheet.app
            id: picker
            Layout.fillWidth: true
            visible: sheet.hasShare
            model: sheet.destinations
            textRole: "name"
            currentIndex: sheet.destination
            displayText: currentIndex < 0 ? qsTr("Select a chat or Room") : currentText
            Accessible.name: qsTr("Shared file destination")
            onActivated: index => { sheet.destination = index; sheet.problem = "" }
            onModelChanged: sheet.destination = -1
        }
        Caption {
            Layout.fillWidth: true
            visible: sheet.hasShare && !sheet.destinations.length
            text: qsTr("No eligible destination. Open a Nearby chat, connect a supported Room, or sign into a linked account first.")
        }
        Flow {
            Layout.fillWidth: true
            Layout.preferredHeight: childrenRect.height
            spacing: 6
            Action {
                text: qsTr("Open conversation")
                visible: sheet.hasShare
                enabled: sheet.destination >= 0 && sheet.destination < sheet.destinations.length
                onClicked: sheet.destinationChosen(sheet.destinations[sheet.destination], sheet.files.map(file => file.url), sheet.plain)
            }
            Action {
                text: qsTr("Send to linked clipboards")
                visible: sheet.clipboardEnabled && ((sheet.plain.length > 0 && !sheet.files.length)
                          || (sheet.files.length === 1 && sheet.files[0].image))
                onClicked: sheet.clipboardChosen(sheet.files.map(file => file.url), sheet.plain)
            }
            Action {
                text: qsTr("Use as profile photo")
                visible: String(sheet.photo).length > 0
                onClicked: profileConfirm.open()
            }
        }
    }
    Dialog {
        id: profileConfirm
        anchors.centerIn: Overlay.overlay
        width: Math.min(sheet.width, 360)
        modal: true
        title: qsTr("Change profile photo?")
        standardButtons: Dialog.Ok | Dialog.Cancel
        palette: sheet.palette
        // Popup sizing follows the wrapped text at the explicit dialog width.
        // Do not feed the dialog's implicit content size back into the text.
        contentWidth: Math.max(1, width - leftPadding - rightPadding)
        contentHeight: photoCopy.contentHeight
        contentItem: Caption {
            id: photoCopy
            width: profileConfirm.contentWidth
            text: qsTr("This replaces the device profile photo visible to nearby peers and in joined Rooms. The photo will not be sent to a chat.")
        }
        onAccepted: {
            if (sheet.files.length !== 1) return
            preferences.beginProfileEdit()
            if (preferences.chooseProfilePhoto(sheet.files[0].url) && preferences.saveProfilePhoto())
                sheet.close()
            else {
                preferences.beginProfileEdit()
                sheet.problem = qsTr("The profile photo could not be saved.")
            }
        }
    }
}
