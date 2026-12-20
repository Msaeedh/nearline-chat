pragma ComponentBehavior: Bound
import QtQuick

MultiPointTouchArea {
    id: area
    required property var bridge
    property real pointerGain: 1.0
    property real scrollGain: 1.0
    property bool dragGesture: true
    signal clickGesture()
    mouseEnabled: false
    minimumTouchPoints: 1
    maximumTouchPoints: 4
    touchPoints: [TouchPoint { id: a }, TouchPoint { id: b }, TouchPoint { id: c }, TouchPoint { id: d }]
    property int peak: 0
    property bool moved: false
    property bool longClick: false
    property bool dragging: false
    property bool doubleCandidate: false
    property point lastTapPosition: Qt.point(0, 0)
    property point origin: Qt.point(0, 0)
    property point previous: Qt.point(0, 0)
    property point multiDelta: Qt.point(0, 0)
    property real dx: 0
    property real dy: 0
    property real wheel: 0
    function count() { return Number(a.pressed) + Number(b.pressed) + Number(c.pressed) + Number(d.pressed) }
    function center(n) {
        return Qt.point(((a.pressed ? a.x : 0) + (b.pressed ? b.x : 0) + (c.pressed ? c.x : 0) + (d.pressed ? d.x : 0)) / n,
                        ((a.pressed ? a.y : 0) + (b.pressed ? b.y : 0) + (c.pressed ? c.y : 0) + (d.pressed ? d.y : 0)) / n)
    }
    function flush() {
        const x = Math.max(-120, Math.min(120, Math.trunc(dx)))
        const y = Math.max(-120, Math.min(120, Math.trunc(dy)))
        if (x || y) {
            dx -= x; dy -= y
            bridge.touchpadMove(x, y)
        }
        const steps = Math.max(-4, Math.min(4, Math.trunc(wheel / 20)))
        if (steps) {
            wheel -= steps * 20
            bridge.touchpadScroll(steps)
        }
    }
    function leftClick() {
        bridge.touchpadClick(false)
        area.clickGesture()
    }
    function flushPendingTap() {
        if (!pendingTap.running) return
        pendingTap.stop()
        leftClick()
    }
    function reset(forgetTap) {
        longPress.stop()
        if (dragging) bridge.touchpadButton(false)
        dragging = moved = longClick = doubleCandidate = false
        peak = dx = dy = wheel = 0
        multiDelta = Qt.point(0, 0)
        if (forgetTap) pendingTap.stop()
    }
    onDragGestureChanged: if (!dragGesture) flushPendingTap()
    onEnabledChanged: if (!enabled) reset(true)
    onVisibleChanged: if (!visible) reset(true)
    Component.onDestruction: if (dragging) bridge.touchpadButton(false)
    onPressed: {
        const n = count()
        if (n <= peak) return
        peak = n
        const point = center(n)
        origin = previous = point
        multiDelta = Qt.point(0, 0)
        if (n === 1) {
            doubleCandidate = dragGesture && pendingTap.running
                && Math.hypot(point.x - lastTapPosition.x, point.y - lastTapPosition.y) <= 64
            if (doubleCandidate) {
                // Consume the first tap. Sending it before the second press can
                // turn a title-bar drag into a Windows double-click/maximize.
                pendingTap.stop()
            } else {
                flushPendingTap()
                longPress.restart()
            }
        } else {
            longPress.stop()
            if (dragging) bridge.touchpadButton(false)
            dragging = false
            dx = dy = wheel = 0
            flushPendingTap()
            doubleCandidate = false
        }
    }
    onUpdated: {
        const n = count()
        if (!n || n !== peak) return
        const point = center(n)
        if (n === 2) {
            wheel = Math.max(-80, Math.min(80, wheel + (point.y - previous.y) * scrollGain))
            previous = point
        } else if (n >= 3) {
            multiDelta = Qt.point(point.x - origin.x, point.y - origin.y)
        } else if (!longClick) {
            if (!moved && Math.hypot(point.x - origin.x, point.y - origin.y) >= 5) {
                moved = true
                longPress.stop()
                if (doubleCandidate) {
                    const accepted = bridge.touchpadButton(true)
                    dragging = accepted !== false
                }
            }
            if (moved) {
                dx = Math.max(-240, Math.min(240, dx + (point.x - previous.x) * pointerGain))
                dy = Math.max(-240, Math.min(240, dy + (point.y - previous.y) * pointerGain))
                previous = point
            }
        }
    }
    onReleased: {
        if (count()) return
        flush()
        if (dx || dy) flush()
        if (peak === 1 && !moved && !longClick) {
            if (doubleCandidate) {
                leftClick()
                leftClick()
            } else if (longPress.running && dragGesture) {
                lastTapPosition = origin
                pendingTap.restart()
            } else if (longPress.running) {
                leftClick()
            }
        } else if (peak === 3 && Math.abs(multiDelta.y) >= 45 && Math.abs(multiDelta.y) > Math.abs(multiDelta.x)) {
            bridge.touchpadGesture(multiDelta.y > 0 ? 0 : 1)
        } else if (peak === 4 && Math.abs(multiDelta.x) >= 45 && Math.abs(multiDelta.x) > Math.abs(multiDelta.y)) {
            bridge.touchpadGesture(multiDelta.x > 0 ? 3 : 2)
        }
        reset(false)
    }
    onCanceled: reset(true)
    Timer {
        id: pendingTap
        interval: 420
        onTriggered: if (area.enabled && area.visible) area.leftClick()
    }
    Timer {
        id: longPress
        interval: 520
        onTriggered: {
            if (area.peak === 1 && !area.moved && a.pressed) {
                area.longClick = true
                area.bridge.touchpadClick(true)
            }
        }
    }
    Timer {
        interval: 12
        repeat: true
        running: area.enabled && area.visible && area.peak > 0
        onTriggered: area.flush()
    }
}
