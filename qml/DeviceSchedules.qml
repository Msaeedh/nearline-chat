pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Popup {
    id: sheet
    objectName: "deviceSchedulesSheet"
    required property var app
    required property var store
    required property var timeParser
    signal openLinked()
    property string editing: ""
    property string error: ""
    readonly property var kinds: ["nearby", "rooms", "todo", "lock"]
    property bool canLock: Qt.platform.os === "windows" || Qt.platform.os === "android"
    readonly property double timestamp: Number(timeParser.parseReminder(when.text.trim()))

    function label(action) {
        switch (action) {
        case "nearby": return qsTr("Open Nearby")
        case "rooms": return qsTr("Open Rooms")
        case "todo": return qsTr("Open Private To-do")
        default: return qsTr("Lock this device")
        }
    }

    function outcome(state) {
        switch (state) {
        case "scheduled": return qsTr("Scheduled")
        case "completed": return qsTr("Completed")
        case "requested": return qsTr("Lock requested")
        case "blocked": return qsTr("Blocked by device or permissions")
        case "missed": return qsTr("Missed")
        case "canceled": return qsTr("Canceled")
        case "unconfirmed": return qsTr("Result unconfirmed; not retried")
        case "deferred": return qsTr("Ready to open")
        default: return qsTr("Running")
        }
    }

    function edit(entry) {
        editing = entry ? String(entry.id) : ""
        error = ""
        actionPicker.currentIndex = entry ? Math.max(0, kinds.indexOf(String(entry.action))) : 0
        when.text = entry ? Qt.formatDateTime(new Date(Number(entry.at)), "yyyy-MM-dd HH:mm") : ""
        editor.open()
    }

    function save() {
        if (store.save(editing, kinds[actionPicker.currentIndex], timestamp)) editor.close()
        else error = store.error || qsTr("Choose a future time and try again.")
    }

    anchors.centerIn: Overlay.overlay
    width: Math.min(app.width - 22, 560)
    height: Math.min(app.height - 44, 550)
    modal: true
    focus: true
    padding: 14
    palette.window: app.sidebar
    palette.windowText: app.ink
    palette.base: app.raised
    palette.text: app.ink

    background: Rectangle {
        radius: 16
        color: sheet.app.sidebar
        border.color: sheet.app.divider
    }

    contentItem: ColumnLayout {
        spacing: 8
        RowLayout {
            Layout.fillWidth: true
            Label {
                Layout.fillWidth: true
                text: qsTr("Scheduled device actions")
                color: sheet.app.ink
                font.pixelSize: 20
                font.bold: true
            }
            Button { text: qsTr("Add"); onClicked: sheet.edit(null) }
            ToolButton { text: "×"; Accessible.name: qsTr("Close schedules"); onClicked: sheet.close() }
        }
        Button { objectName: "openLinkedSchedules"; text: qsTr("Linked devices"); onClicked: sheet.openLinked() }
        Label {
            Layout.fillWidth: true
            text: qsTr("This device only · Nearline must be running. Missed locks never run later.")
            color: sheet.app.hint
            wrapMode: Text.Wrap
        }
        Label {
            visible: text.length > 0
            Layout.fillWidth: true
            text: sheet.store.error
            color: sheet.app.hint
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
        }
        ListView {
            id: schedules
            objectName: "deviceSchedulesList"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 7
            model: sheet.store.entries.slice().sort((a, b) => Number(a.at) - Number(b.at))
            ScrollBar.vertical: ScrollBar {}
            Label {
                anchors.centerIn: parent
                visible: schedules.count === 0
                color: sheet.app.hint
                text: qsTr("No device schedules.")
            }
            delegate: Rectangle {
                id: card
                required property var modelData
                readonly property string stateName: String(modelData.status)
                width: schedules.width - 8
                height: row.implicitHeight + 14
                radius: 8
                color: sheet.app.raised
                border.color: sheet.app.divider
                ColumnLayout {
                    id: row
                    anchors.fill: parent
                    anchors.margins: 7
                    Label {
                        Layout.fillWidth: true
                        text: sheet.label(card.modelData.action)
                        color: sheet.app.ink
                        font.bold: true
                    }
                    Label {
                        Layout.fillWidth: true
                        text: Qt.formatDateTime(new Date(Number(card.modelData.at)), "yyyy-MM-dd HH:mm")
                            + " · " + sheet.outcome(card.stateName)
                        textFormat: Text.PlainText
                        color: sheet.app.hint
                        wrapMode: Text.Wrap
                    }
                    Flow {
                        Layout.fillWidth: true
                        spacing: 4
                        Button {
                            text: qsTr("Edit")
                            visible: card.stateName === "scheduled"
                            onClicked: sheet.edit(card.modelData)
                        }
                        Button {
                            text: qsTr("Cancel")
                            visible: card.stateName === "scheduled" || card.stateName === "deferred"
                            onClicked: sheet.store.cancel(card.modelData.id)
                        }
                        Button {
                            text: qsTr("Open now")
                            visible: card.stateName === "deferred"
                            onClicked: { sheet.close(); sheet.store.openDeferred(card.modelData.id) }
                        }
                        Button {
                            text: qsTr("Remove")
                            visible: !["scheduled", "running", "deferred"].includes(card.stateName)
                            onClicked: sheet.store.removeFinished(card.modelData.id)
                        }
                    }
                }
            }
        }
    }

    Dialog {
        id: editor
        anchors.centerIn: parent
        width: Math.min(sheet.width - 12, 405)
        modal: true
        title: sheet.editing ? qsTr("Edit schedule") : qsTr("Schedule on this device")
        standardButtons: Dialog.Cancel
        contentItem: ColumnLayout {
            NLComboBox {
                id: actionPicker
                theme: sheet.app
                Layout.fillWidth: true
                Accessible.name: qsTr("Scheduled action")
                model: sheet.kinds.slice(0, sheet.canLock ? 4 : 3).map(action => sheet.label(action))
            }
            TextField {
                id: when
                objectName: "deviceScheduleTime"
                Layout.fillWidth: true
                maximumLength: 16
                placeholderText: qsTr("Local time (YYYY-MM-DD HH:MM)")
                Accessible.name: placeholderText
            }
            CheckBox {
                id: confirmLock
                Layout.fillWidth: true
                visible: actionPicker.currentIndex === 3
                text: qsTr("I want this device to lock at that time")
            }
            Label {
                Layout.fillWidth: true
                visible: actionPicker.currentIndex === 3
                text: qsTr("Lock runs only if the operating system has granted Nearline permission.")
                wrapMode: Text.Wrap
                color: sheet.app.hint
            }
            Label {
                Layout.fillWidth: true
                text: sheet.error
                visible: text.length > 0
                wrapMode: Text.Wrap
                textFormat: Text.PlainText
                color: sheet.app.hint
            }
            Button {
                objectName: "deviceScheduleSave"
                text: qsTr("Save")
                enabled: sheet.timestamp > 0 && (actionPicker.currentIndex !== 3 || confirmLock.checked)
                onClicked: sheet.save()
            }
        }
        onOpened: { confirmLock.checked = false; when.forceActiveFocus() }
    }
}
