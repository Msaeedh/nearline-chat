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
    property var roomsForScheduling: []
    property var chatsForScheduling: []
    property var tasksForScheduling: []
    readonly property var kinds: ["nearby", "rooms", "todo", "reminder", "downloads", "room", "chat", "task"]
        .concat(canLock ? ["lock"] : [])
    property bool canLock: Qt.platform.os === "windows" || Qt.platform.os === "android"
    readonly property string currentKind: kinds[actionPicker.currentIndex] || ""
    readonly property bool needsTarget: ["room", "chat", "task"].includes(currentKind)
    property string targetId: ""
    readonly property var currentTargets: targetsFor(currentKind)

    function targetsFor(kind) {
        const rows = kind === "room" ? roomsForScheduling : kind === "chat" ? chatsForScheduling
            : kind === "task" ? tasksForScheduling : []
        return rows.filter(row => row.id && /^[a-fA-F0-9-]{36}$/.test(row.id) && !row.draftConflict)
            .map(row => ({ id: row.id, label: row.title || row.name || row.room || qsTr("Untitled") }))
    }
    readonly property double timestamp: Number(timeParser.parseReminder(when.text.trim()))

    function label(action) {
        const parts = action.split(":")
        if (parts.length === 2) {
            const row = targetsFor(parts[0]).find(item => item.id === parts[1])
            return label(parts[0]) + " · " + (row ? row.label : qsTr("Unavailable"))
        }
        switch (action) {
        case "reminder": return qsTr("Show a reminder")
        case "downloads": return qsTr("Open Downloads")
        case "room": return qsTr("Open a specific Room")
        case "chat": return qsTr("Open a specific Nearby chat")
        case "task": return qsTr("Open a specific to-do")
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
        const parts = entry ? String(entry.action).split(":") : []
        actionPicker.currentIndex = entry ? Math.max(0, kinds.indexOf(parts[0])) : 0
        targetId = parts[1] || ""
        when.text = entry ? Qt.formatDateTime(new Date(Number(entry.at)), "yyyy-MM-dd HH:mm") : ""
        editor.open()
    }

    function save() {
        const action = needsTarget ? currentKind + ":" + targetId : currentKind
        if (store.save(editing, action, timestamp)) editor.close()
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
    palette.button: app.raised
    palette.buttonText: app.ink
    palette.highlight: app.accent
    palette.highlightedText: app.accentInk
    palette.placeholderText: app.hint

    component ScheduleButton: NLButton {
        base: sheet.app.raised
        ink: sheet.app.ink
        stroke: sheet.app.divider
        focusColor: sheet.app.accent
    }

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
            ScheduleButton { text: qsTr("Add"); onClicked: sheet.edit(null) }
            ScheduleButton { text: "×"; Accessible.name: qsTr("Close schedules"); onClicked: sheet.close() }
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
            ScrollBar.vertical: ScrollBar { LayoutMirroring.enabled: false; anchors.right: parent.right }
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
        palette: sheet.palette
        background: Rectangle { radius: 12; color: sheet.app.sidebar; border.color: sheet.app.divider }
        contentItem: ColumnLayout {
            NLComboBox {
                id: actionPicker
                theme: sheet.app
                Layout.fillWidth: true
                Accessible.name: qsTr("Scheduled action")
                model: sheet.kinds.map(action => sheet.label(action))
                onActivated: sheet.targetId = ""
            }
            NLComboBox {
                id: targetPicker
                theme: sheet.app
                Layout.fillWidth: true
                visible: sheet.needsTarget && count > 0
                model: sheet.currentTargets
                textRole: "label"
                valueRole: "id"
                currentIndex: sheet.currentTargets.findIndex(row => row.id === sheet.targetId)
                displayText: currentIndex < 0 ? qsTr("Choose an item") : currentText
                Accessible.name: qsTr("Scheduled action target")
                onActivated: sheet.targetId = currentValue
            }
            Label {
                Layout.fillWidth: true
                visible: sheet.needsTarget && !sheet.currentTargets.length
                text: qsTr("No saved items are available for this action.")
                color: sheet.app.hint
                wrapMode: Text.Wrap
            }
            TextField {
                id: when
                objectName: "deviceScheduleTime"
                Layout.fillWidth: true
                maximumLength: 16
                placeholderText: qsTr("Local time (YYYY-MM-DD HH:MM)")
                Accessible.name: placeholderText
                color: sheet.app.ink
                placeholderTextColor: sheet.app.hint
                background: Rectangle {
                    radius: 8
                    color: sheet.app.canvas
                    border.color: when.activeFocus ? sheet.app.accent : sheet.app.divider
                }
            }
            CheckBox {
                id: confirmLock
                Layout.fillWidth: true
                visible: sheet.currentKind === "lock"
                text: qsTr("I want this device to lock at that time")
            }
            Label {
                Layout.fillWidth: true
                visible: sheet.currentKind === "lock"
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
            RowLayout {
                Layout.fillWidth: true
                LayoutMirroring.enabled: false
                Item { Layout.fillWidth: true }
                ScheduleButton { text: qsTr("Cancel"); onClicked: editor.close() }
                ScheduleButton {
                objectName: "deviceScheduleSave"
                text: qsTr("Save")
                enabled: sheet.timestamp > 0 && (sheet.currentKind !== "lock" || confirmLock.checked)
                    && (!sheet.needsTarget || sheet.currentTargets.some(row => row.id === sheet.targetId))
                onClicked: sheet.save()
            }
            }
        }
        onOpened: { confirmLock.checked = false; when.forceActiveFocus() }
    }
}
