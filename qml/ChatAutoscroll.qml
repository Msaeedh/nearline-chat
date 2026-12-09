pragma ComponentBehavior: Bound
import QtQuick

// A desktop-only overlay. Passive tap handlers leave normal list selection,
// wheel scrolling and scrollbar interactions intact.
Item {
    id: control
    required property ListView history
    required property bool windowActive
    required property color accent
    required property color surface
    property string conversation: ""
    readonly property bool desktop: Qt.platform.os !== "android" && Qt.platform.os !== "ios"
    property bool scrolling: false
    property point anchorPoint: Qt.point(0, 0)
    property real pointerY: 0
    anchors.fill: history
    visible: desktop && windowActive && history.visible && history.opacity > 0 && history.count > 0
    z: 2
    Accessible.ignored: true

    function stop() { scrolling = false }

    onVisibleChanged: if (!visible) stop()
    onConversationChanged: stop()

    TapHandler {
        acceptedDevices: PointerDevice.Mouse
        acceptedButtons: Qt.MiddleButton
        gesturePolicy: TapHandler.DragThreshold
        onTapped: function(eventPoint) {
            if (control.scrolling) {
                control.stop()
            } else if (control.history.contentHeight + control.history.topMargin
                       + control.history.bottomMargin > control.history.height) {
                control.history.cancelFlick()
                control.anchorPoint = control.mapFromItem(null, eventPoint.scenePosition.x,
                                                            eventPoint.scenePosition.y)
                control.pointerY = control.anchorPoint.y
                control.scrolling = true
            }
        }
    }

    TapHandler {
        enabled: control.scrolling
        acceptedDevices: PointerDevice.Mouse
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        gesturePolicy: TapHandler.DragThreshold
        onPressedChanged: if (pressed) control.stop()
    }

    HoverHandler {
        enabled: control.scrolling
        acceptedDevices: PointerDevice.Mouse
        cursorShape: Qt.SizeVerCursor
        onPointChanged: control.pointerY = point.position.y
        onHoveredChanged: if (!hovered) control.pointerY = control.anchorPoint.y
    }

    Shortcut { sequence: "Esc"; enabled: control.scrolling; onActivated: control.stop() }

    Timer {
        interval: 16
        repeat: true
        running: control.scrolling
        onTriggered: {
            const delta = control.pointerY - control.anchorPoint.y
            const distance = Math.max(0, Math.abs(delta) - 8)
            if (distance <= 0) return
            const step = Math.min(42, distance * 0.065 + distance * distance * 0.00055)
            const low = control.history.originY - control.history.topMargin
            const high = Math.max(low, control.history.originY + control.history.contentHeight
                                  + control.history.bottomMargin - control.history.height)
            control.history.contentY = Math.max(low, Math.min(high,
                control.history.contentY + (delta < 0 ? -step : step)))
        }
    }

    Rectangle {
        visible: control.scrolling
        x: control.anchorPoint.x - width / 2
        y: control.anchorPoint.y - height / 2
        width: 30
        height: 30
        radius: 15
        color: control.surface
        border.color: control.accent
        Text {
            anchors.centerIn: parent
            text: "↕"
            font.pixelSize: 17
            color: control.accent
        }
    }
}
