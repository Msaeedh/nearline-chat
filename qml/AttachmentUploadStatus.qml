pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id: status
    required property var upload
    required property string destination
    required property color ink
    required property color accent
    required property color track
    readonly property int percent: upload && upload.percent !== undefined ? upload.percent : 0
    readonly property int eta: upload && upload.eta !== undefined ? upload.eta : -1
    visible: !!(destination && upload && upload.id && upload.peer === destination)
    spacing: 4

    function interval(seconds) {
        if (seconds >= 3600) return qsTr("%1 h %2 min").arg(Math.floor(seconds / 3600)).arg(Math.floor((seconds % 3600) / 60))
        if (seconds >= 60) return qsTr("%1 min %2 s").arg(Math.floor(seconds / 60)).arg(seconds % 60)
        return qsTr("%1 s").arg(seconds)
    }
    Label {
        Layout.fillWidth: true
        text: !status.visible ? "" : status.percent >= 100 ? qsTr("100% uploaded · awaiting confirmation")
            : qsTr("%1 · %2% · %3").arg(status.upload.kind === "file" ? qsTr("Uploading file") : qsTr("Uploading voice note"))
                .arg(status.percent).arg(status.eta < 0 ? qsTr("Estimating…") : qsTr("About %1 left").arg(status.interval(status.eta)))
        color: status.ink
        font.pixelSize: 12
        elide: Text.ElideRight
    }
    Rectangle {
        Layout.fillWidth: true
        implicitHeight: 4
        radius: 2
        color: status.track
        Rectangle {
            width: parent.width * status.percent / 100
            height: parent.height
            radius: parent.radius
            color: status.accent
        }
    }
}
