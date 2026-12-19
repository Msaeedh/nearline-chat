pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic as Basic

Basic.Menu {
    id: control
    required property var theme
    parent: Basic.Overlay.overlay
    margins: 4
    padding: 5
    width: 235
    background: Rectangle {
        color: control.theme.sidebar
        border.color: control.theme.divider
        radius: 11
    }

    function openFor(anchor, frame) {
        if (!parent || !anchor || !frame) return
        const pane = frame.mapToItem(parent, 0, 0)
        const button = anchor.mapToItem(parent, 0, 0)
        const left = Math.max(4, pane.x + 3)
        const right = Math.min(parent.width - 4, pane.x + frame.width - 3)
        const top = Math.max(4, pane.y + 3)
        const bottom = Math.min(parent.height - 4, pane.y + frame.height - 3)
        if (right <= left || bottom <= top) return
        width = Math.min(235, right - left)
        const heightNeeded = Math.min(implicitHeight, bottom - top)
        height = heightNeeded
        const below = button.y + anchor.height
        const origin = below + heightNeeded <= bottom ? below : button.y - heightNeeded
        x = Math.max(left, Math.min(right - width, button.x + anchor.width - width))
        y = Math.max(top, Math.min(bottom - heightNeeded, origin))
        open()
    }
}
