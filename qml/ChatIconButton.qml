pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls

NLButton {
    id: control
    required property string glyph
    property int faceSize: 33
    property bool roundFace: false
    padding: 0
    implicitWidth: 44
    implicitHeight: 44

    background: Item {
        Rectangle {
            anchors.centerIn: parent
            width: control.faceSize
            height: width
            radius: control.roundFace ? width / 2 : 9
            color: control.down ? Qt.darker(control.base, 1.17)
                : control.hovered ? Qt.lighter(control.base, 1.13) : control.base
            border.width: control.visualFocus ? 2 : 1
            border.color: control.visualFocus ? control.focusColor : control.stroke
            opacity: control.enabled ? 1 : 0.55
        }
    }

    contentItem: Item {
        Canvas {
            id: drawing
            anchors.centerIn: parent
            width: 20
            height: 20
            opacity: control.enabled ? 1 : 0.62
            onPaint: {
                const ctx = getContext("2d")
                ctx.clearRect(0, 0, 20, 20)
                ctx.strokeStyle = control.ink
                ctx.fillStyle = control.ink
                ctx.lineWidth = 1.65
                ctx.lineCap = "round"
                ctx.lineJoin = "round"
                ctx.beginPath()
                switch (control.glyph) {
                case "menu":
                    for (let y = 5; y <= 15; y += 5) {
                        ctx.beginPath()
                        ctx.arc(10, y, 1.35, 0, 2 * Math.PI)
                        ctx.fill()
                    }
                    break
                case "nav":
                    for (let y = 5; y <= 15; y += 5) {
                        ctx.moveTo(4, y)
                        ctx.lineTo(16, y)
                    }
                    ctx.stroke()
                    break
                case "mic":
                    ctx.moveTo(7.5, 6)
                    ctx.quadraticCurveTo(7.5, 3.2, 10, 3.2)
                    ctx.quadraticCurveTo(12.5, 3.2, 12.5, 6)
                    ctx.lineTo(12.5, 9.5)
                    ctx.quadraticCurveTo(12.5, 12, 10, 12)
                    ctx.quadraticCurveTo(7.5, 12, 7.5, 9.5)
                    ctx.closePath()
                    ctx.moveTo(5, 9.5)
                    ctx.quadraticCurveTo(5, 14.5, 10, 14.5)
                    ctx.quadraticCurveTo(15, 14.5, 15, 9.5)
                    ctx.moveTo(10, 14.5)
                    ctx.lineTo(10, 17)
                    ctx.moveTo(7, 17)
                    ctx.lineTo(13, 17)
                    ctx.stroke()
                    break
                case "clip":
                    ctx.moveTo(8, 11)
                    ctx.lineTo(13.5, 5.5)
                    ctx.quadraticCurveTo(15.8, 3.2, 17.2, 5)
                    ctx.quadraticCurveTo(18.9, 6.7, 16.9, 8.7)
                    ctx.lineTo(10, 15.6)
                    ctx.quadraticCurveTo(7, 18.6, 4.6, 16.1)
                    ctx.quadraticCurveTo(2.2, 13.7, 5.1, 10.8)
                    ctx.lineTo(11.9, 4)
                    ctx.stroke()
                    break
                case "stop":
                    ctx.fillRect(6, 6, 8, 8)
                    break
                case "play":
                    ctx.moveTo(6, 4)
                    ctx.lineTo(16, 10)
                    ctx.lineTo(6, 16)
                    ctx.closePath()
                    ctx.fill()
                    break
                case "pause":
                    ctx.fillRect(6, 4.5, 2.8, 11)
                    ctx.fillRect(11.2, 4.5, 2.8, 11)
                    break
                case "trash":
                    ctx.moveTo(4, 5.5); ctx.lineTo(16, 5.5)
                    ctx.moveTo(8, 5.5); ctx.lineTo(8, 3.5)
                    ctx.lineTo(12, 3.5); ctx.lineTo(12, 5.5)
                    ctx.moveTo(5.5, 5.5); ctx.lineTo(6.7, 16.5)
                    ctx.lineTo(13.3, 16.5); ctx.lineTo(14.5, 5.5)
                    ctx.moveTo(8.7, 8.5); ctx.lineTo(8.7, 13.5)
                    ctx.moveTo(11.3, 8.5); ctx.lineTo(11.3, 13.5)
                    ctx.stroke()
                    break
                case "close":
                    ctx.moveTo(6, 6); ctx.lineTo(14, 14)
                    ctx.moveTo(14, 6); ctx.lineTo(6, 14)
                    ctx.stroke()
                    break
                case "back":
                    ctx.moveTo(control.mirrored ? 7.5 : 12.5, 5)
                    ctx.lineTo(control.mirrored ? 14 : 6, 10)
                    ctx.lineTo(control.mirrored ? 7.5 : 12.5, 15)
                    ctx.stroke()
                    break
                case "send":
                    ctx.save()
                    if (control.mirrored) { ctx.translate(20, 0); ctx.scale(-1, 1) }
                    ctx.moveTo(3.5, 4.5)
                    ctx.lineTo(16.5, 10)
                    ctx.lineTo(3.5, 15.5)
                    ctx.lineTo(6, 10)
                    ctx.closePath()
                    ctx.moveTo(6, 10); ctx.lineTo(12, 10)
                    ctx.stroke()
                    ctx.restore()
                    break
                }
            }
            Connections {
                target: control
                function onInkChanged() { drawing.requestPaint() }
                function onGlyphChanged() { drawing.requestPaint() }
                function onMirroredChanged() { drawing.requestPaint() }
            }
        }
    }
    ToolTip.visible: hovered && Qt.platform.os !== "android" && Qt.platform.os !== "ios"
    ToolTip.text: Accessible.name
}
