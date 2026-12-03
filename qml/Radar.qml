pragma ComponentBehavior: Bound
import QtQuick

Item {
    id: art
    property color accent: "#92e4bc"
    property color ink: "#121e1a"
    property color surface: "#182b23"
    property bool motion: true
    readonly property real scaleUnit: Math.min(width, height)
    Accessible.ignored: true

    Repeater {
        model: 4
        delegate: Rectangle {
            required property int index
            anchors.centerIn: parent
            width: art.scaleUnit * (0.32 + index * 0.175)
            height: width
            radius: width / 2
            color: "transparent"
            border.width: 1
            border.color: art.accent
            opacity: 0.23 - index * 0.043
        }
    }

    Rectangle {
        id: pulse
        anchors.centerIn: parent
        width: art.scaleUnit * 0.49
        height: width
        radius: width / 2
        border.color: art.accent
        border.width: 1
        color: "transparent"
        opacity: 0.3
        SequentialAnimation {
            running: art.visible && art.motion
            loops: Animation.Infinite
            NumberAnimation { target: pulse; property: "opacity"; from: 0.31; to: 0.10; duration: 2300; easing.type: Easing.InOutSine }
            NumberAnimation { target: pulse; property: "opacity"; from: 0.10; to: 0.31; duration: 2300; easing.type: Easing.InOutSine }
        }
    }

    Item {
        anchors.centerIn: parent
        width: art.scaleUnit * 0.9
        height: width
        rotation: -22
        Rectangle { width: parent.width; height: 1; y: parent.height / 2; color: art.accent; opacity: 0.13 }
        Rectangle { width: 7; height: 7; radius: 4; x: parent.width * 0.15; y: parent.height / 2 - 3; color: art.accent }
        Rectangle { width: 5; height: 5; radius: 3; x: parent.width * 0.82; y: parent.height / 2 - 2; color: art.accent; opacity: 0.67 }
    }

    Rectangle {
        anchors.centerIn: parent
        width: art.scaleUnit * 0.30
        height: width
        radius: width * 0.29
        color: art.surface
        border.color: art.accent
        border.width: 1
        Text {
            anchors.centerIn: parent
            text: "N"
            color: art.accent
            font.pixelSize: art.scaleUnit * 0.17
            font.weight: Font.DemiBold
        }
    }
}
