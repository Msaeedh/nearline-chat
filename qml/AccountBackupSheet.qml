pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs

Popup {
    id: sheet
    required property var appWindow
    required property var tools
    property bool exportMode: true
    property url chosenFile
    property string inputError: ""
    objectName: "accountBackupSheet"
    width: Math.min(540, appWindow.width - 22)
    height: Math.max(168, Math.min(560, appWindow.height - appWindow.keyboardLift - 24))
    padding: 14
    x: Math.round((appWindow.width - width) / 2)
    y: Math.max(8, Math.round((appWindow.height - appWindow.keyboardLift - height) / 2))
    modal: true
    focus: true
    closePolicy: Popup.NoAutoClose
    background: Rectangle { radius: 16; color: sheet.appWindow.raised; border.color: sheet.appWindow.divider }
    Overlay.modal: Rectangle { color: "#77000000" }

    function choose(creating) {
        tools.cancelPreview()
        exportMode = creating
        chosenFile = ""
        inputError = ""
        password.clear()
        repeatedPassword.clear()
        if (creating) output.open()
        else input.open()
    }
    function openRestore() {
        open()
        if (!tools.pending && !tools.busy) choose(false)
    }
    onClosed: {
        password.clear()
        repeatedPassword.clear()
        chosenFile = ""
        inputError = ""
        tools.cancelPreview()
        Qt.inputMethod.hide()
    }
    FileDialog {
        id: output
        title: qsTr("Save encrypted Nearline backup")
        fileMode: FileDialog.SaveFile
        defaultSuffix: "nearlinebackup"
        nameFilters: [qsTr("Nearline backup (*.nearlinebackup)"), qsTr("All files (*)")]
        onAccepted: {
            sheet.chosenFile = selectedFile
            password.forceActiveFocus()
        }
    }
    FileDialog {
        id: input
        title: qsTr("Open encrypted Nearline backup")
        fileMode: FileDialog.OpenFile
        nameFilters: [qsTr("Nearline backup (*.nearlinebackup)"), qsTr("All files (*)")]
        onAccepted: {
            sheet.chosenFile = selectedFile
            password.forceActiveFocus()
        }
    }
    contentItem: ScrollView {
        id: scroll
        contentWidth: availableWidth
        clip: true
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
        ScrollBar.vertical.policy: ScrollBar.AsNeeded
        ColumnLayout {
            width: scroll.availableWidth
            spacing: 10

            Label {
                text: qsTr("Backup and restore")
                color: sheet.appWindow.ink
                font.pixelSize: 22
                font.weight: Font.DemiBold
                Layout.fillWidth: true
            }
            Label {
                text: qsTr("Save your profile, chats, Room information, settings, and available chat attachments in a password-protected file. Shared Area, device sign-ins, and Room access keys are not included.")
                color: sheet.appWindow.hint
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            Label {
                text: qsTr("Restore works on a fresh installation. Rejoin Rooms and link this device again where needed. Separately exported files are not included.")
                color: sheet.appWindow.hint
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            Button {
                text: qsTr("Save backup")
                objectName: "saveAccountBackup"
                visible: !sheet.appWindow.needsProfile && !sheet.tools.pending
                enabled: !sheet.tools.busy
                Layout.fillWidth: true
                onClicked: sheet.choose(true)
            }
            Button {
                text: qsTr("Open backup")
                objectName: "openAccountBackup"
                visible: !sheet.tools.pending
                enabled: !sheet.tools.busy
                Layout.fillWidth: true
                onClicked: sheet.choose(false)
            }
            ColumnLayout {
                visible: sheet.chosenFile.toString().length > 0 && !sheet.tools.pending && !sheet.tools.previewReady
                Layout.fillWidth: true
                TextField {
                    id: password
                    objectName: "backupPassword"
                    placeholderText: qsTr("Backup password (12–128 characters)")
                    Accessible.name: placeholderText
                    echoMode: TextInput.Password
                    maximumLength: 128
                    Layout.fillWidth: true
                }
                TextField {
                    id: repeatedPassword
                    visible: sheet.exportMode
                    placeholderText: qsTr("Repeat backup password")
                    Accessible.name: placeholderText
                    echoMode: TextInput.Password
                    maximumLength: 128
                    Layout.fillWidth: true
                }
                Button {
                    text: sheet.exportMode ? qsTr("Encrypt and save") : qsTr("Unlock and preview")
                    enabled: !sheet.tools.busy && password.length >= 12
                    Layout.fillWidth: true
                    onClicked: {
                        if (sheet.exportMode && password.text !== repeatedPassword.text) {
                            sheet.inputError = qsTr("The two passwords don’t match.")
                            repeatedPassword.forceActiveFocus()
                            return
                        }
                        sheet.inputError = ""
                        const secret = password.text
                        password.clear()
                        repeatedPassword.clear()
                        Qt.inputMethod.hide()
                        if (sheet.exportMode) sheet.tools.exportBackup(sheet.chosenFile, secret)
                        else sheet.tools.previewBackup(sheet.chosenFile, secret)
                    }
                }
            }
            Label {
                text: sheet.inputError.length > 0 ? sheet.inputError : sheet.tools.status
                color: sheet.appWindow.ink
                visible: text.length > 0
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            BusyIndicator {
                visible: sheet.tools.busy
                running: visible
                Layout.alignment: Qt.AlignHCenter
            }
            Label {
                text: sheet.tools.summary
                color: sheet.appWindow.ink
                visible: sheet.tools.previewReady
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            Button {
                text: qsTr("Confirm restore")
                objectName: "confirmAccountRestore"
                visible: sheet.tools.previewReady
                enabled: !sheet.tools.busy
                Layout.fillWidth: true
                onClicked: sheet.tools.confirmRestore()
            }
            Button {
                text: qsTr("Cancel pending restore")
                visible: sheet.tools.pending
                enabled: !sheet.tools.busy
                Layout.fillWidth: true
                onClicked: sheet.tools.cancelPendingRestore()
            }
            Label {
                text: qsTr("Rooms from your backup")
                font.weight: Font.DemiBold
                color: sheet.appWindow.ink
                visible: sheet.tools.roomsToRejoin.length > 0
                Layout.fillWidth: true
            }
            Repeater {
                model: sheet.tools.roomsToRejoin
                delegate: TextField {
                    required property string modelData
                    text: modelData
                    readOnly: true
                    selectByMouse: true
                    Layout.fillWidth: true
                }
            }
            Button {
                text: qsTr("Done")
                enabled: !sheet.tools.busy
                Layout.fillWidth: true
                onClicked: sheet.close()
            }
        }
    }
}
