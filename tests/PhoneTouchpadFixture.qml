import QtQuick
import "../qml"

Window {
    id: win
    visible: true
    width: 360
    height: 480
    property int leftClicks: 0
    property int rightClicks: 0
    property int movement: 0
    property int scroll: 0
    QtObject {
        id: theme
        property color raised: "#20242c"
        property color divider: "#535962"
        property color ink: "#ffffff"
        property color hint: "#dddddd"
        property color accent: "#89c9fa"
    }
    QtObject {
        id: recorder
        function touchpadClick(right) {
            if (right) win.rightClicks++
            else win.leftClicks++
        }
        function touchpadMove(x, y) { win.movement += Math.abs(x) + Math.abs(y) }
        function touchpadScroll(steps) { win.scroll += steps }
    }
    PhoneTouchpad { anchors.fill: parent; app: theme; bridge: recorder }
}
