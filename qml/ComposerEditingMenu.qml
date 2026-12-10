pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic as Basic

Item {
    id: editing
    required property TextInput field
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
                        editing.field.cursorPosition = editing.field.positionAt(pos.x)
                        editing.field.selectWord()
                    }
                    editingMenu.popup(pos)
                })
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
