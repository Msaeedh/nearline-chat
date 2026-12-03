import QtQuick
import QtQuick.Controls

Button {
    id: control
    property color base: "#1d2b24"
    property color ink: "#eaf5ee"
    property color stroke: "#40564a"
    property color focusColor: "#94d7b4"
    property bool filled: false

    implicitHeight: 44
    leftPadding: 13
    rightPadding: 13
    topPadding: 8
    bottomPadding: 8
    hoverEnabled: true
    font.pixelSize: 13
    font.weight: Font.DemiBold

    background: Rectangle {
        implicitWidth: 48
        implicitHeight: 44
        radius: 12
        color: control.down ? Qt.darker(control.base, 1.17) : (control.hovered ? Qt.lighter(control.base, 1.13) : control.base)
        border.width: control.visualFocus ? 2 : 1
        border.color: control.visualFocus ? control.focusColor : (control.filled ? color : control.stroke)
        opacity: control.enabled ? 1 : 0.55
    }
    contentItem: Text {
        text: control.text
        font: control.font
        color: control.ink
        opacity: control.enabled ? 1 : 0.76
        verticalAlignment: Text.AlignVCenter
        horizontalAlignment: Text.AlignHCenter
        elide: Text.ElideRight
    }
}
