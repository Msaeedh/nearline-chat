pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id: pad
    required property var app
    required property var bridge

    Rectangle {
        id: surface
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.minimumHeight: 140
        radius: 14
        color: pad.app.raised
        border.color: pad.app.divider
        Label {
            anchors.centerIn: parent
            text: qsTr("Touchpad")
            color: pad.app.hint
        }

        MultiPointTouchArea {
            id: gesture
            anchors.fill: parent
            mouseEnabled: false
            minimumTouchPoints: 1
            maximumTouchPoints: 2
            property bool multi: false
            property bool moved: false
            property bool held: false
            property real previousX: 0
            property real previousY: 0
            property real dx: 0
            property real dy: 0
            property real wheel: 0
            property point start: Qt.point(0, 0)
            touchPoints: [TouchPoint { id: first }, TouchPoint { id: second }]

            function flush() {
                const x = Math.max(-120, Math.min(120, Math.trunc(dx)))
                const y = Math.max(-120, Math.min(120, Math.trunc(dy)))
                if (x || y) {
                    dx -= x
                    dy -= y
                    pad.bridge.touchpadMove(x, y)
                }
                const steps = Math.max(-4, Math.min(4, Math.trunc(wheel / 20)))
                if (steps) {
                    wheel -= steps * 20
                    pad.bridge.touchpadScroll(steps)
                }
            }

            function reset() {
                longPress.stop()
                multi = moved = held = false
                dx = dy = wheel = 0
            }

            onPressed: {
                if (first.pressed && second.pressed) {
                    longPress.stop()
                    multi = true
                    dx = dy = 0
                    previousY = (first.y + second.y) / 2
                } else if (first.pressed && !multi) {
                    start = Qt.point(first.x, first.y)
                    previousX = first.x
                    previousY = first.y
                    longPress.restart()
                }
            }
            onUpdated: {
                if (first.pressed && second.pressed && multi) {
                    const y = (first.y + second.y) / 2
                    wheel = Math.max(-80, Math.min(80, wheel + y - previousY))
                    previousY = y
                } else if (first.pressed && !multi && !held) {
                    if (!moved && Math.hypot(first.x - start.x, first.y - start.y) >= 8) {
                        moved = true
                        longPress.stop()
                    }
                    if (moved) {
                        dx = Math.max(-120, Math.min(120, dx + first.x - previousX))
                        dy = Math.max(-120, Math.min(120, dy + first.y - previousY))
                        previousX = first.x
                        previousY = first.y
                    }
                }
            }
            onReleased: {
                if (!first.pressed && !second.pressed) {
                    flush()
                    if (!multi && !moved && !held && longPress.running)
                        pad.bridge.touchpadClick(false)
                    reset()
                }
            }
            onCanceled: reset()
            Timer {
                id: longPress
                interval: 520
                onTriggered: {
                    if (!gesture.multi && !gesture.moved && first.pressed && !second.pressed) {
                        gesture.held = true
                        pad.bridge.touchpadClick(true)
                    }
                }
            }
            Timer {
                interval: 24
                repeat: true
                running: pad.visible && (first.pressed || second.pressed)
                onTriggered: gesture.flush()
            }
        }
    }

    RowLayout {
        Layout.fillWidth: true
        NLButton {
            Layout.fillWidth: true
            text: qsTr("Left click")
            base: pad.app.raised; ink: pad.app.ink
            stroke: pad.app.divider; focusColor: pad.app.accent
            onClicked: pad.bridge.touchpadClick(false)
        }
        NLButton {
            Layout.fillWidth: true
            text: qsTr("Right click")
            base: pad.app.raised; ink: pad.app.ink
            stroke: pad.app.divider; focusColor: pad.app.accent
            onClicked: pad.bridge.touchpadClick(true)
        }
    }
}
