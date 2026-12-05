pragma ComponentBehavior: Bound
import QtQuick

Item {
    id: label
    required property string text
    required property color ink
    required property color accent
    property font font
    implicitWidth: 24 + caption.implicitWidth
    implicitHeight: Math.max(19, caption.implicitHeight)
    Accessible.ignored: true

    Row {
        anchors.centerIn: parent
        spacing: 6
        width: Math.min(label.width, label.implicitWidth)

        SharedAreaIcon {
            width: 18
            height: width
            anchors.verticalCenter: parent.verticalCenter
            ink: label.accent
        }
        Text {
            id: caption
            width: Math.max(0, parent.width - 24)
            anchors.verticalCenter: parent.verticalCenter
            text: label.text
            font: label.font
            color: label.ink
            textFormat: Text.PlainText
            elide: Text.ElideRight
        }
    }
}
