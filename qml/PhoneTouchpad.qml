pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtCore

ColumnLayout {
    id: pad
    required property var app
    required property var bridge
    property bool controlsOnly: false
    readonly property real pointerGain: options.pointerGain
    readonly property real scrollGain: options.scrollGain
    readonly property bool dragGesture: options.dragGesture && !held
    property bool held: false
    property bool keyboardOpen: false
    property bool settingsOpen: false
    spacing: 6

    function releaseButton() {
        if (held) { bridge.touchpadButton(false); held = false }
    }
    onVisibleChanged: if (!visible) {
        releaseButton()
        if (keyboardOpen) {
            keyboardOpen = false
            keyboard.focus = false
            Qt.inputMethod.hide()
        }
    }
    Component.onDestruction: releaseButton()

    Settings {
        id: options
        category: "phoneTouchpad"
        property real pointerGain: 1.0
        property real scrollGain: 1.0
        property bool dragGesture: true
    }

    component PadButton: NLButton {
        base: pad.app.raised; ink: pad.app.ink
        stroke: pad.app.divider; focusColor: pad.app.accent
    }

    Rectangle {
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.minimumHeight: visible ? 95 : 0
        visible: !pad.controlsOnly
        radius: 14
        color: pad.app.raised
        border.color: pad.app.divider
        Column {
            anchors.centerIn: parent
            width: parent.width - 22
            spacing: 3
            Label {
                width: parent.width
                text: qsTr("Touchpad")
                horizontalAlignment: Text.AlignHCenter
                color: pad.app.ink
            }
            Label {
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                text: qsTr("Two fingers to scroll · Double tap and drag to move a window")
                color: pad.app.hint
            }
        }
        TouchpadGesture {
            anchors.fill: parent
            bridge: pad.bridge
            pointerGain: pad.pointerGain
            scrollGain: pad.scrollGain
            dragGesture: pad.dragGesture
        }
    }

    RowLayout {
        Layout.fillWidth: true
        PadButton {
            Layout.fillWidth: true
            text: qsTr("Left click")
            onClicked: if (!pad.held) pad.bridge.touchpadClick(false)
        }
        PadButton {
            Layout.fillWidth: true
            text: pad.held ? qsTr("Release left") : qsTr("Hold left")
            filled: pad.held
            onClicked: {
                if (pad.held) pad.releaseButton()
                else pad.held = pad.bridge.touchpadButton(true) !== false
            }
        }
        PadButton {
            Layout.fillWidth: true
            text: qsTr("Right click")
            onClicked: if (!pad.held) pad.bridge.touchpadClick(true)
        }
    }
    RowLayout {
        Layout.fillWidth: true
        PadButton {
            Layout.fillWidth: true
            text: pad.keyboardOpen ? qsTr("Close keyboard") : qsTr("Open Keyboard")
            onClicked: {
                pad.keyboardOpen = !pad.keyboardOpen
                if (pad.keyboardOpen) {
                    keyboard.forceActiveFocus()
                    Qt.inputMethod.show()
                } else {
                    keyboard.focus = false
                    Qt.inputMethod.hide()
                }
            }
        }
        PadButton {
            text: "⚙"
            Accessible.name: qsTr("Touchpad settings")
            onClicked: pad.settingsOpen = !pad.settingsOpen
        }
    }
    RowLayout {
        visible: pad.keyboardOpen
        Layout.fillWidth: true
        TextArea {
            id: keyboard
            objectName: "phoneTouchpadLiveEditor"
            Layout.fillWidth: true
            Layout.preferredHeight: 40
            clip: true
            color: pad.app.ink
            placeholderText: qsTr("Type in the focused PC field")
            Accessible.name: placeholderText
            inputMethodHints: Qt.ImhNoPredictiveText | Qt.ImhSensitiveData
            wrapMode: TextEdit.NoWrap
            // A one-character anchor makes a soft keyboard's Backspace
            // observable even though committed text is never kept locally.
            readonly property string anchorText: "\u200b"
            property bool resetting: false
            text: anchorText
            Component.onCompleted: cursorPosition = text.length

            function flush() {
                if (!pad.keyboardOpen || !activeFocus || inputMethodComposing || resetting
                        || text === anchorText) return
                const committed = text.startsWith(anchorText) ? text.substring(1) : text
                let sent = true
                if (!text.length)
                    sent = pad.bridge.touchpadEditingKey(false)
                else for (let i = 0; i < committed.length;) {
                    let end = Math.min(i + 128, committed.length)
                    if (end < committed.length && /[\uD800-\uDBFF]/.test(committed[end - 1])) end--
                    if (!pad.bridge.touchpadText(committed.slice(i, end))) {
                        sent = false
                        break
                    }
                    i = end
                }
                resetting = true
                text = anchorText
                cursorPosition = text.length
                resetting = false
                if (!sent) feedback.text = qsTr("Input could not be sent. Check the connection.")
                else feedback.text = ""
            }
            onTextChanged: if (!resetting) Qt.callLater(flush)
            onInputMethodComposingChanged: if (!inputMethodComposing) Qt.callLater(flush)
            Keys.onPressed: function(event) {
                if (inputMethodComposing || text !== anchorText) return
                if (event.key === Qt.Key_Backspace) {
                    pad.bridge.touchpadEditingKey(false)
                    event.accepted = true
                } else if (event.key === Qt.Key_Enter || event.key === Qt.Key_Return) {
                    pad.bridge.touchpadEditingKey(true)
                    event.accepted = true
                }
            }
        }
        PadButton {
            text: "⌫"
            focusPolicy: Qt.NoFocus
            Accessible.name: qsTr("Backspace on PC")
            onClicked: { Qt.inputMethod.commit(); keyboard.flush(); pad.bridge.touchpadEditingKey(false) }
        }
        PadButton {
            text: "↵"
            focusPolicy: Qt.NoFocus
            Accessible.name: qsTr("Enter on PC")
            onClicked: { Qt.inputMethod.commit(); keyboard.flush(); pad.bridge.touchpadEditingKey(true) }
        }
    }
    Label {
        id: feedback
        Layout.fillWidth: true
        visible: pad.keyboardOpen && text.length > 0
        color: pad.app.hint
        wrapMode: Text.WordWrap

    }
    ColumnLayout {
        Layout.fillWidth: true
        visible: pad.settingsOpen
        Label { text: qsTr("Pointer speed"); color: pad.app.ink }
        Slider {
            Layout.fillWidth: true
            from: 0.4; to: 2.4; stepSize: 0.1; value: options.pointerGain
            onMoved: options.pointerGain = value
        }
        Label { text: qsTr("Scroll speed"); color: pad.app.ink }
        Slider {
            Layout.fillWidth: true
            from: 0.4; to: 2.4; stepSize: 0.1; value: options.scrollGain
            onMoved: options.scrollGain = value
        }
        CheckBox {
            text: qsTr("Double-tap and drag")
            checked: options.dragGesture
            onToggled: options.dragGesture = checked
            palette.text: pad.app.ink
            palette.windowText: pad.app.ink
        }
    }
}
