pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import QtMultimedia

Popup {
    id: sheet
    required property var appWindow
    required property var inviteTools
    signal inviteReady(string value)

    property string feedback: ""
    property bool cameraGranted: false
    property bool requesting: false
    property bool showCamera: false
    readonly property bool cameraAvailable: cameras.videoInputs.length > 0

    objectName: "inviteQrScanner"
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(440, appWindow.width - 22)
    height: Math.min(550, appWindow.height - 24)
    padding: 14
    modal: true
    focus: true
    closePolicy: Popup.CloseOnEscape
    onClosed: {
        showCamera = false
        cameraGranted = false
        requesting = false
        feedback = ""
        inviteTools.setScannerVideo(null)
    }
    background: Rectangle {
        color: sheet.appWindow.sidebar
        border.color: sheet.appWindow.divider
        radius: 17
    }

    function startCamera() {
        feedback = ""
        requesting = true
        inviteTools.requestScannerCamera()
    }

    function previewInvite(candidate) {
        if (!candidate.length) {
            feedback = qsTr("No valid Nearline invite was found. Try a clear photo of the whole code.")
            return
        }
        showCamera = false
        close()
        inviteReady(candidate)
    }

    MediaDevices { id: cameras }
    Camera {
        id: camera
        active: sheet.opened && sheet.cameraGranted && sheet.showCamera
                && Qt.application.state === Qt.ApplicationActive && !qrFile.visible
        onErrorOccurred: function(error, message) {
            sheet.showCamera = false
            sheet.feedback = qsTr("Camera unavailable. You can choose a QR image instead.")
        }
    }
    CaptureSession {
        camera: camera
        videoOutput: preview
    }
    Connections {
        target: sheet.inviteTools
        function onScannerCameraPermission(granted) {
            if (!sheet.opened || !sheet.requesting) return
            sheet.requesting = false
            sheet.cameraGranted = granted
            if (granted) {
                sheet.inviteTools.setScannerVideo(preview.videoSink)
                sheet.showCamera = true
                sheet.feedback = ""
            } else {
                sheet.feedback = qsTr("Camera access is off. Allow it in system settings or choose a QR image.")
            }
        }
        function onScannerInviteDecoded(value) {
            if (sheet.opened && sheet.showCamera && !qrFile.visible) sheet.previewInvite(value)
        }
    }

    FileDialog {
        id: qrFile
        objectName: "openInviteQrImageDialog"
        title: qsTr("Choose an invite QR image")
        fileMode: FileDialog.OpenFile
        nameFilters: [qsTr("Images (*.jpg *.jpeg *.png)")]
        onAccepted: sheet.previewInvite(sheet.inviteTools.decodeQrFile(selectedFile))
    }

    component ScannerAction: NLButton {
        base: sheet.appWindow.raised
        ink: sheet.appWindow.ink
        stroke: sheet.appWindow.divider
        focusColor: sheet.appWindow.accent
    }

    contentItem: ColumnLayout {
        LayoutMirroring.enabled: !!sheet.appWindow.rtl
        LayoutMirroring.childrenInherit: true
        spacing: 10
        RowLayout {
            Layout.fillWidth: true
            Label {
                text: qsTr("Scan room QR")
                color: sheet.appWindow.ink
                font.pixelSize: 24
                font.weight: Font.DemiBold
                Layout.fillWidth: true
            }
            ScannerAction { text: qsTr("Cancel"); onClicked: sheet.close() }
        }
        Label {
            text: qsTr("Point the camera at a private Nearline QR code, or pick an image. You’ll review the room before joining.")
            wrapMode: Text.WordWrap
            color: sheet.appWindow.hint
            Layout.fillWidth: true
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 45
            color: sheet.showCamera ? "#101415" : sheet.appWindow.canvas
            border.color: sheet.appWindow.divider
            radius: 12
            clip: true
            VideoOutput {
                id: preview
                anchors.fill: parent
                anchors.margins: 1
                visible: sheet.showCamera
                fillMode: VideoOutput.PreserveAspectFit
            }
            Rectangle {
                visible: sheet.showCamera
                anchors.centerIn: parent
                width: Math.max(0, Math.min(172, parent.width - 40, parent.height - 14))
                height: width
                color: "transparent"
                border.color: sheet.appWindow.accent
                border.width: 2
                radius: 10
            }
            Label {
                visible: !sheet.showCamera
                anchors.centerIn: parent
                width: Math.max(0, parent.width - 20)
                horizontalAlignment: Text.AlignHCenter
                text: sheet.cameraAvailable ? qsTr("Camera is off") : qsTr("No camera found")
                color: sheet.appWindow.hint
            }
        }
        Label {
            visible: sheet.feedback.length > 0
            text: sheet.feedback
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            color: sheet.appWindow.ink
        }
        RowLayout {
            Layout.fillWidth: true
            ScannerAction {
                objectName: "startInviteScannerCamera"
                visible: sheet.cameraAvailable
                Layout.fillWidth: true
                text: sheet.showCamera ? qsTr("Stop camera") : qsTr("Start camera")
                enabled: !sheet.requesting
                onClicked: {
                    if (sheet.showCamera) {
                        sheet.showCamera = false
                        sheet.inviteTools.setScannerVideo(null)
                    } else sheet.startCamera()
                }
            }
            ScannerAction {
                objectName: "chooseInviteQrImage"
                Layout.fillWidth: true
                text: qsTr("Choose QR image")
                base: sheet.appWindow.accent
                ink: sheet.appWindow.accentInk
                filled: true
                onClicked: qrFile.open()
            }
        }
    }
}
