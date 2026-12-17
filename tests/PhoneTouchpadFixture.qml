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
    property int buttonsDown: 0
    property int buttonsUp: 0
    property int gesture: -1
    property string inputLog: ""
    property string keyboardLog: ""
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
        function touchpadMove(x, y) { win.movement += Math.abs(x) + Math.abs(y); win.inputLog += "M" }
        function touchpadButton(down) {
            if (down) win.buttonsDown++
            else win.buttonsUp++
            win.inputLog += down ? "D" : "U"
            return true
        }
        function touchpadGesture(action) { win.gesture = action }
        function touchpadText(text) { win.keyboardLog += text; return text.length > 0 }
        function touchpadEditingKey(enter) { win.keyboardLog += enter ? "\n" : "<backspace>"; return true }
        function touchpadScroll(steps) { win.scroll += steps }
    }
    PhoneTouchpad { objectName: "testTouchpad"; anchors.fill: parent; app: theme; bridge: recorder }
}
