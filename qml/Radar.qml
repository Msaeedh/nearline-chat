pragma ComponentBehavior: Bound
import QtQuick

Item {
    id: radar
    property color accent: "#92e4bc"
    property color ink: "#121e1a"
    property color surface: "#182b23"
    property bool motion: true
    property bool scanning: true
    property int contacts: 0

    readonly property real diameter: Math.min(width, height)
    readonly property bool sweeping: visible && motion && scanning &&
                                     Qt.application.state === Qt.ApplicationActive
    readonly property int plottedContacts: Math.min(contacts, 8)
    // An illustration, not ranging: discovery knows neither direction nor distance.
    readonly property var positions: [[0.66, 0.32], [0.26, 0.54], [0.70, 0.72], [0.47, 0.19],
                                      [0.36, 0.73], [0.79, 0.46], [0.24, 0.34], [0.52, 0.82]]
    Accessible.ignored: true

    function tint(alpha) {
        return Qt.rgba(accent.r, accent.g, accent.b, alpha)
    }

    Item {
        id: disc
        width: radar.diameter
        height: width
        anchors.centerIn: parent

        Rectangle {
            anchors.centerIn: parent
            width: parent.width * 0.94
            height: width
            radius: width / 2
            color: radar.ink
            border.color: radar.tint(0.31)
        }

        Repeater {
            model: 3
            delegate: Rectangle {
                required property int index
                anchors.centerIn: parent
                width: disc.width * (0.25 + 0.20 * index)
                height: width
                radius: width / 2
                color: "transparent"
                border.color: radar.tint(0.23)
            }
        }

        Rectangle {
            anchors.centerIn: parent
            width: disc.width * 0.9
            height: 1
            color: radar.tint(0.13)
        }
        Rectangle {
            anchors.centerIn: parent
            width: 1
            height: disc.height * 0.9
            color: radar.tint(0.13)
        }

        Repeater {
            model: 24
            delegate: Item {
                required property int index
                anchors.fill: parent
                rotation: index * 15
                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter
                    y: disc.height * 0.064
                    width: 1
                    height: Math.max(2, disc.height * (parent.index % 6 === 0 ? 0.055 : 0.03))
                    color: radar.tint(parent.index % 6 === 0 ? 0.57 : 0.27)
                }
            }
        }

        Canvas {
            id: wedge
            objectName: "radarSweep"
            anchors.fill: parent
            visible: radar.scanning
            rotation: -42
            onWidthChanged: requestPaint()
            onHeightChanged: requestPaint()
            Connections {
                target: radar
                function onAccentChanged() { wedge.requestPaint() }
            }
            onPaint: {
                const ctx = getContext("2d")
                ctx.clearRect(0, 0, width, height)
                if (width <= 0 || height <= 0) return
                const cx = width / 2
                const cy = height / 2
                const radius = width * 0.465
                const slices = 40
                const fan = Math.PI * 0.44
                for (let i = 0; i < slices; ++i) {
                    const strength = i / (slices - 1)
                    ctx.beginPath()
                    ctx.moveTo(cx, cy)
                    ctx.arc(cx, cy, radius, -fan + i * fan / slices, -fan + (i + 1) * fan / slices + 0.002)
                    ctx.closePath()
                    ctx.fillStyle = radar.tint(0.32 * strength * strength)
                    ctx.fill()
                }
                ctx.beginPath()
                ctx.moveTo(cx, cy)
                ctx.lineTo(cx + radius, cy)
                ctx.strokeStyle = radar.tint(0.71)
                ctx.lineWidth = 1.15
                ctx.stroke()
            }

            // Pause the same animation instead of queuing redraws or restarting
            // discovery. The static frame stays legible with motion turned off.
            RotationAnimation on rotation {
                running: radar.sweeping
                from: -42
                to: 318
                duration: 4600
                loops: Animation.Infinite
                direction: RotationAnimation.Clockwise
            }
        }

        Repeater {
            model: radar.plottedContacts
            delegate: Rectangle {
                required property int index
                x: disc.width * radar.positions[index][0] - width / 2
                y: disc.height * radar.positions[index][1] - height / 2
                width: Math.max(10, disc.width * 0.119)
                height: width
                radius: width / 2
                color: radar.tint(0.19)
                border.color: radar.tint(0.45)
                Rectangle {
                    anchors.centerIn: parent
                    width: parent.width * 0.43
                    height: width
                    radius: width / 2
                    color: radar.accent
                }
            }
        }

        Rectangle {
            anchors.centerIn: parent
            width: Math.max(10, disc.width * 0.12)
            height: width
            radius: width / 2
            color: radar.surface
            border.color: radar.tint(0.75)
            Rectangle {
                anchors.centerIn: parent
                width: parent.width * 0.34
                height: width
                radius: width / 2
                color: radar.tint(0.89)
            }
        }
    }
}
