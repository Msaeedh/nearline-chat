pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import "../qml" as Nearline

ApplicationWindow {
    id: win
    width: 320
    height: 640
    visible: true
    property int mode: 0
    property string lastOperation: ""
    property int argument: -1

    Nearline.PresenterPhone {
        width: win.width - 16
        x: 8
        app: QtObject {
            property color ink: "#ffffff"
            property color hint: "#999999"
            property color raised: "#202930"
            property color sidebar: "#171b20"
            property color divider: "#505050"
            property color accent: "#eeee88"
            property color accentInk: "#000000"
        }
        link: QtObject {
            property bool connected: win.mode !== 0
            property string message: ""
            property bool uploading: win.mode === 4
            property bool uploadCancelable: uploading
            property int uploaded: 4096
            property int uploadSize: 16384
            property var thumbnails: ({})
            function requestThumbnails(first) {
                win.lastOperation = "thumbnails"
                win.argument = first
            }
            function clearThumbnails() { thumbnails = ({}) }
            function cancelUpload() {
                win.lastOperation = "cancel-upload"
                win.mode = 1
            }
            property var snapshot: connected ? ({
                deck: "mock-pdf", pages: 10, page: 2, live: win.mode === 2, paused: win.mode === 3,
                busy: false, canStage: win.mode < 2, title: "Test PDF", preview: "", message: ""
            }) : ({})
            function control(operation, value) {
                win.lastOperation = operation
                win.argument = value === undefined ? -1 : value
                return true
            }
        }
    }
}
