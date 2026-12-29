pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic as Basic

Item {
    id: editing
    required property var field
    required property var app
    // Returns true if an image was found (whether staged or rejected); false
    // falls through to the editor's standard text paste.
    required property var pastePhoto
    anchors.fill: parent

    function paste() {
        if (field.enabled && !field.readOnly && !pastePhoto()) field.paste()
    }
    function clearSent() {
        // The sender waits for preedit to finish before accepting a text
        // send. Reset the old editable state without blurring the composer:
        // losing Android input focus closes the user's keyboard.
        const androidEditor = Qt.platform.os === "android" && field.activeFocus
        if (androidEditor) Qt.inputMethod.reset()
        field.clear()
        if (androidEditor)
            Qt.inputMethod.update(Qt.ImSurroundingText | Qt.ImCursorPosition | Qt.ImAnchorPosition)
    }

    TapHandler {
        enabled: editing.field.enabled && Qt.platform.os !== "android"
        acceptedButtons: Qt.RightButton
        onTapped: point => editingMenu.popup(point.position)
    }
    TapHandler {
        id: hold
        enabled: editing.visible && editing.field.enabled && Qt.platform.os === "android"
        acceptedDevices: PointerDevice.TouchScreen
        gesturePolicy: TapHandler.DragThreshold
        longPressThreshold: 0.65
        property bool armed: false
        property int generation: 0
        onLongPressed: armed = pressed
        onCanceled: { ++generation; armed = false }
        onPressedChanged: {
            if (pressed) {
                ++generation
                armed = false
            } else if (armed) {
                const expected = generation
                const pos = point.position
                armed = false
                Qt.callLater(function() {
                    if (expected !== hold.generation || !hold.enabled || !editing.field.activeFocus
                            || !editing.contains(pos)) return
                    if (editing.field.selectionStart === editing.field.selectionEnd && editing.field.text.length) {
                        editing.field.cursorPosition = editing.field.positionAt(pos.x, pos.y)
                        editing.field.selectWord()
                    }
                    touchEditing.open()
                })
            }
        }
    }

    // A Menu can take focus on Android and hide the IME. This floating
    // toolbar leaves both focus and the selected range on the text field.
    Basic.Popup {
        id: touchEditing
        parent: editing
        x: Math.max(0, (editing.width - width) / 2)
        y: -height - 5
        width: Math.min(editing.width, 360)
        padding: 3
        modal: false
        focus: false
        closePolicy: Basic.Popup.CloseOnEscape | Basic.Popup.CloseOnPressOutside
        background: Rectangle { radius: 8; color: editing.app.sidebar; border.color: editing.app.divider }
        contentItem: Flow {
            width: touchEditing.availableWidth
            spacing: 2
            Repeater {
                model: [
                    { name: qsTr("Undo"), available: editing.field.canUndo, action: () => editing.field.undo() },
                    { name: qsTr("Redo"), available: editing.field.canRedo, action: () => editing.field.redo() },
                    { name: qsTr("Cut"), available: editing.field.selectedText.length > 0, action: () => editing.field.cut() },
                    { name: qsTr("Copy"), available: editing.field.selectedText.length > 0, action: () => editing.field.copy() },
                    { name: qsTr("Paste"), available: !editing.field.readOnly, action: () => editing.paste() },
                    { name: qsTr("Delete selection"), available: editing.field.selectedText.length > 0,
                        action: () => editing.field.remove(editing.field.selectionStart, editing.field.selectionEnd) },
                    { name: qsTr("Select all"), available: editing.field.length > 0, action: () => editing.field.selectAll() }
                ]
                NLButton {
                    required property var modelData
                    visible: modelData.available
                    height: 40
                    focusPolicy: Qt.NoFocus
                    text: modelData.name
                    ink: editing.app.ink
                    base: editing.app.raised
                    stroke: editing.app.divider
                    focusColor: editing.app.accent
                    onClicked: {
                        const action = modelData.action
                        touchEditing.close()
                        action()
                    }
                }
            }
        }
    }

    Basic.Menu {
        id: editingMenu
        parent: editing
        font: editing.field.font
        palette.window: editing.app.sidebar
        palette.base: editing.app.sidebar
        palette.text: editing.app.ink
        palette.windowText: editing.app.ink
        palette.button: editing.app.raised
        palette.buttonText: editing.app.ink
        palette.highlight: editing.app.accent
        palette.highlightedText: editing.app.accentInk
        background: Rectangle { radius: 8; color: editing.app.sidebar; border.color: editing.app.divider }
        Basic.MenuItem { text: qsTr("Undo"); enabled: editing.field.canUndo; onTriggered: editing.field.undo() }
        Basic.MenuItem { text: qsTr("Redo"); enabled: editing.field.canRedo; onTriggered: editing.field.redo() }
        Basic.MenuSeparator {}
        Basic.MenuItem { text: qsTr("Cut"); enabled: editing.field.selectedText.length > 0; onTriggered: editing.field.cut() }
        Basic.MenuItem { text: qsTr("Copy"); enabled: editing.field.selectedText.length > 0; onTriggered: editing.field.copy() }
        // Do not inspect Android clipboard contents merely to open the menu.
        Basic.MenuItem { text: qsTr("Paste"); enabled: editing.field.enabled && !editing.field.readOnly; onTriggered: editing.paste() }
        Basic.MenuItem {
            text: qsTr("Delete selection")
            enabled: editing.field.selectedText.length > 0
            onTriggered: editing.field.remove(editing.field.selectionStart, editing.field.selectionEnd)
        }
        Basic.MenuSeparator {}
        Basic.MenuItem { text: qsTr("Select all"); enabled: editing.field.length > 0; onTriggered: editing.field.selectAll() }
    }
}
