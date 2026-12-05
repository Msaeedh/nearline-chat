pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id: view
    required property var appWindow
    required property var task
    signal pauseRequested(bool pause)
    signal cancelRequested()
    readonly property int percent: task.size > 0
        ? (task.moved >= task.size ? 100 : Math.min(99, Math.max(0, Math.floor(100 * task.moved / task.size))))
        : 0
    readonly property string estimate: {
        if (task.paused || !(task.eta >= 0)) return ""
        const seconds = Math.max(1, Math.ceil(task.eta))
        if (seconds < 60) return qsTr("%1 s left").arg(seconds)
        if (seconds < 3600) return qsTr("%1 min left").arg(Math.ceil(seconds / 60))
        return qsTr("%1 h left").arg(Math.ceil(seconds / 3600))
    }
    spacing: 5

    component TransferIcon: Button {
        id: control
        required property string label
        implicitWidth: 42
        implicitHeight: 40
        Accessible.name: label
        ToolTip.text: label
        ToolTip.visible: hovered || visualFocus
        font.pixelSize: 17
        background: Rectangle {
            radius: 8
            color: control.down ? view.appWindow.tone : view.appWindow.raised
            border.color: control.hovered || control.visualFocus ? view.appWindow.accent : view.appWindow.divider
        }
        contentItem: Label {
            text: control.text
            color: view.appWindow.ink
            font: control.font
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }
    }

    RowLayout {
        Layout.fillWidth: true
        Label {
            Layout.fillWidth: true
            visible: !!view.task.streaming
            text: view.percent + "%" + (view.estimate ? "  ·  " + view.estimate : "")
            color: view.appWindow.ink
            font.pixelSize: 13
        }
        Item { Layout.fillWidth: true; visible: !view.task.streaming }
        TransferIcon {
            visible: !!view.task.pauseSupported
            enabled: !!view.task.canPause
            label: view.task.localPaused ? qsTr("Resume transfer") : qsTr("Pause transfer")
            text: view.task.localPaused ? "▶" : "Ⅱ"
            onClicked: view.pauseRequested(!view.task.localPaused)
        }
        TransferIcon {
            label: qsTr("Cancel transfer")
            text: "×"
            onClicked: view.cancelRequested()
        }
    }
    ProgressBar {
        visible: !!view.task.streaming
        Layout.fillWidth: true
        from: 0
        to: 100
        value: view.percent
        Accessible.name: qsTr("File transfer progress")
    }
}
