pragma ComponentBehavior: Bound
import QtQuick

// A passive tap grab allows the containing ListView to take a drag normally.
Item {
    id: trigger
    required property string messageId
    required property color focusColor
    signal menuRequested(string messageId, point scenePosition)
    activeFocusOnTab: enabled && messageId.length > 0
    Accessible.role: Accessible.Button
    Accessible.name: qsTr("Message actions")
    Accessible.onPressAction: trigger.openCentered()
    function openCentered() {
        if (messageId.length) menuRequested(messageId, mapToItem(null, width / 2, height / 2))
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
        visible: trigger.activeFocus
        color: "transparent"
        radius: 12
        border.color: trigger.focusColor
        border.width: 1
    }
    TapHandler {
        acceptedDevices: PointerDevice.TouchScreen | PointerDevice.Stylus
        gesturePolicy: TapHandler.DragThreshold
        onLongPressed: {
            if (trigger.messageId.length) trigger.menuRequested(trigger.messageId, point.scenePosition)
        }
    }
    TapHandler {
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        acceptedButtons: Qt.RightButton
        gesturePolicy: TapHandler.DragThreshold
        onTapped: (eventPoint, button) => {
            if (button === Qt.RightButton && trigger.messageId.length)
                trigger.menuRequested(trigger.messageId, eventPoint.scenePosition)
        }
    }
}
