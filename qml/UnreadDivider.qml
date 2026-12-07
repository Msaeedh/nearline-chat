pragma ComponentBehavior: Bound
import QtQuick

Item {
    id: divider
    required property color ink
    objectName: "unreadMessagesDivider"
    implicitHeight: visible ? 25 : 0
    height: implicitHeight
    Accessible.role: Accessible.StaticText
    Accessible.name: label.text

    Rectangle {
        anchors.left: parent.left
        anchors.right: label.left
        anchors.rightMargin: 8
        anchors.verticalCenter: parent.verticalCenter
        height: 1
        color: divider.ink
    }
    Text {
        id: label
        anchors.centerIn: parent
        color: divider.ink
        text: qsTr("Unread messages")
        font.pixelSize: 12
        font.weight: Font.DemiBold
        Accessible.ignored: true
    }
    Rectangle {
        anchors.left: label.right
        anchors.leftMargin: 8
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        height: 1
        color: divider.ink
    }
}
