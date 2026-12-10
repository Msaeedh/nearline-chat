pragma ComponentBehavior: Bound
import QtQuick

// A passive tap grab allows the containing ListView to take a drag normally.
Item {
    id: trigger
    required property string messageId
    required property color focusColor
    property var selection: null
    readonly property bool choosing: !!selection && selection.active
    readonly property bool chosen: choosing && selection.has(messageId)
    signal menuRequested(string messageId, point scenePosition)
    activeFocusOnTab: enabled && messageId.length > 0
    Accessible.role: Accessible.Button
    Accessible.name: choosing ? (chosen ? qsTr("Deselect message") : qsTr("Select message")) : qsTr("Message actions")
    Accessible.checkable: choosing
    Accessible.checked: chosen
    Accessible.onPressAction: trigger.openCentered()
    function openCentered() {
        if (!messageId.length) return
        if (choosing) selection.toggle(messageId)
        else menuRequested(messageId, mapToItem(null, width / 2, height / 2))
    }
    Keys.onPressed: event => {
        if (event.key === Qt.Key_Menu ||
            (event.key === Qt.Key_F10 && (event.modifiers & Qt.ShiftModifier)) ||
            event.key === Qt.Key_Return || event.key === Qt.Key_Enter || event.key === Qt.Key_Space) {
            openCentered()
            event.accepted = true
        }
    }
    Rectangle {
        anchors.fill: parent
        visible: trigger.activeFocus || trigger.chosen
        color: "transparent"
        radius: 12
        border.color: trigger.focusColor
        border.width: trigger.chosen ? 2 : 1
    }
    TapHandler {
        enabled: trigger.choosing
        acceptedButtons: Qt.LeftButton
        gesturePolicy: TapHandler.DragThreshold
        onTapped: trigger.openCentered()
    }
    TapHandler {
        id: deliberateHold
        enabled: trigger.enabled && !trigger.choosing && trigger.visible
        acceptedDevices: PointerDevice.TouchScreen | PointerDevice.Stylus
        gesturePolicy: TapHandler.DragThreshold
        longPressThreshold: 0.65
        property int generation: 0
        property string pressedMessage: ""
        property bool armed: false
        onPressedChanged: {
            if (pressed) {
                ++generation
                pressedMessage = trigger.messageId
                armed = false
            } else if (armed) {
                const expected = generation
                const id = pressedMessage
                const pos = point.scenePosition
                armed = false
                // Wait for the initiating finger's release. It must not land
                // on an action in a menu that opened underneath that finger.
                Qt.callLater(function() {
                    if (expected !== deliberateHold.generation || !deliberateHold.enabled
                            || !id || id !== trigger.messageId) return
                    const local = trigger.mapFromItem(null, pos.x, pos.y)
                    if (local.x >= 0 && local.x <= trigger.width && local.y >= 0 && local.y <= trigger.height)
                        trigger.menuRequested(id, pos)
                })
            }
        }
        onCanceled: {
            ++generation
            armed = false
        }
        onLongPressed: armed = pressed && pressedMessage.length > 0 && pressedMessage === trigger.messageId
    }
    TapHandler {
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        acceptedButtons: Qt.RightButton
        gesturePolicy: TapHandler.DragThreshold
        onTapped: (eventPoint, button) => {
            if (button !== Qt.RightButton || !trigger.messageId.length) return
            if (trigger.choosing) trigger.selection.toggle(trigger.messageId)
            else trigger.menuRequested(trigger.messageId, eventPoint.scenePosition)
        }
    }
}
