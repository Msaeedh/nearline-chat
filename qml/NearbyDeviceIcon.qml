import QtQuick

Item {
    id: icon
    property string deviceType: ""
    property color ink: "#ffffff"
    readonly property string typeLabel: deviceType === "mobile" ? qsTr("Mobile")
        : deviceType === "desktop" ? qsTr("Desktop") : qsTr("Unknown device")
    implicitWidth: 18
    implicitHeight: 18
    Accessible.ignored: true

    Rectangle {
        visible: icon.deviceType === "mobile"
        anchors.centerIn: parent
        width: 10
        height: 16
        radius: 2
        color: "transparent"
        border.color: icon.ink
        border.width: 1.4
        Rectangle {
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 2
            width: 3
            height: 1
            color: icon.ink
        }
    }

    Item {
        visible: icon.deviceType === "desktop"
        anchors.centerIn: parent
        width: 16
        height: 14
        Rectangle {
            width: parent.width
            height: 10
            radius: 2
            color: "transparent"
            border.color: icon.ink
            border.width: 1.4
        }
        Rectangle { x: 7; y: 10; width: 2; height: 3; color: icon.ink }
        Rectangle { x: 4; y: 13; width: 8; height: 1; color: icon.ink }
    }

    Rectangle {
        visible: icon.deviceType !== "desktop" && icon.deviceType !== "mobile"
        anchors.centerIn: parent
        width: 14
        height: 14
        radius: 7
        color: "transparent"
        border.color: icon.ink
        border.width: 1.4
        Text {
            anchors.centerIn: parent
            text: "?"
            font.pixelSize: 10
            font.bold: true
            color: icon.ink
        }
    }
}
