pragma ComponentBehavior: Bound
import QtQuick

Canvas {
    id: icon
    required property color ink
    implicitWidth: 17
    implicitHeight: 17
    Accessible.ignored: true
    onInkChanged: requestPaint()
    onPaint: {
        const c = getContext("2d")
        c.clearRect(0, 0, width, height)
        c.save()
        c.scale(width / 18, height / 18)
        c.translate(9, 8)
        c.rotate(Math.PI / 5)
        c.strokeStyle = ink
        c.lineWidth = 1.4
        c.lineCap = "round"
        c.lineJoin = "round"
        c.beginPath()
        c.moveTo(-2.4, -5); c.lineTo(2.4, -5)
        c.lineTo(2, -0.5); c.lineTo(4, 1.5)
        c.lineTo(-4, 1.5); c.lineTo(-2, -0.5)
        c.closePath()
        c.moveTo(0, 1.5); c.lineTo(0, 6)
        c.stroke()
        c.restore()
    }
}
