pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Popup {
    id: sheet
    objectName: "privateTasksSheet"

    // Tasks are available before pairing; the transport authorizes sync separately.
    required property var appWindow
    required property var taskStore
    property var windowsReminders: null
    readonly property bool available: Boolean(taskStore)
    property int selectedBucket: 0
    property date calendar: new Date()
    property string editingId: ""
    property string openedTitle: ""
    property string openedDue: ""
    property double openedReminder: 0
    property string openedReminderText: ""
    readonly property double draftReminder: reminderInput.text === openedReminderText ? openedReminder
        : (taskStore ? Number(taskStore.parseReminder(reminderInput.text.trim())) : -1)
    property string editError: ""
    property string deletingId: ""

    readonly property var visibleTasks: {
        const rows = taskStore && available ? taskStore.tasks || [] : []
        return rows.filter(row => row.draftConflict || bucket(row.due, calendar) === selectedBucket)
            .sort((a, b) => Number(Boolean(b.draftConflict)) - Number(Boolean(a.draftConflict))
                || Number(Boolean(a.done)) - Number(Boolean(b.done))
                || String(a.due || "").localeCompare(String(b.due || ""))
                || String(a.title || "").localeCompare(String(b.title || ""))
                || String(a.id).localeCompare(String(b.id)))
    }

    function bucket(due, now) {
        if (!due) return 5
        const localDay = new Date(now.getFullYear(), now.getMonth(), now.getDate(), 12)
        const tomorrow = new Date(localDay)
        tomorrow.setDate(localDay.getDate() + 1)
        const first = Number(Qt.locale().firstDayOfWeek) % 7
        const weekEnd = new Date(localDay)
        weekEnd.setDate(localDay.getDate() + 6 - (localDay.getDay() - first + 7) % 7)
        if (due <= Qt.formatDate(localDay, "yyyy-MM-dd")) return 0
        if (due === Qt.formatDate(tomorrow, "yyyy-MM-dd")) return 1
        if (due <= Qt.formatDate(weekEnd, "yyyy-MM-dd")) return 2
        if (due.slice(0, 7) === Qt.formatDate(localDay, "yyyy-MM")) return 3
        return 4
    }

    function validDue(value) {
        if (!value) return true
        if (!/^\d{4}-\d{2}-\d{2}$/.test(value)) return false
        const parsed = Date.fromLocaleDateString(Qt.locale("en_US"), value, "yyyy-MM-dd")
        return !isNaN(parsed.getTime()) && Qt.formatDate(parsed, "yyyy-MM-dd") === value
    }

    function conflictSummary(version) {
        if (version.deleted) return qsTr("Deleted")
        const title = version.title || qsTr("Untitled task")
        return [title, version.due || qsTr("Undated"), version.done ? qsTr("Complete") : qsTr("Incomplete"),
            version.reminder ? qsTr("Remind %1").arg(formatReminder(version.reminder)) : qsTr("No reminder")].join(" · ")
    }

    function formatReminder(stamp) {
        return stamp > 0 ? Qt.formatDateTime(new Date(Number(stamp)), "yyyy-MM-dd HH:mm") : ""
    }

    function edit(row) {
        editingId = row ? String(row.id) : ""
        openedTitle = row ? String(row.title || "") : ""
        openedDue = row ? String(row.due || "") : ""
        openedReminder = row ? Number(row.reminder || 0) : 0
        openedReminderText = formatReminder(openedReminder)
        reminderInput.text = openedReminderText
        editError = ""
        titleInput.text = openedTitle
        dateInput.text = openedDue
        editor.open()
    }

    onOpened: calendar = new Date()
    onClosed: {
        editor.close()
        deletion.close()
        editingId = ""
        deletingId = ""
        titleInput.clear()
        dateInput.clear()
        reminderInput.clear()
    }
    onAvailableChanged: if (!available) {
        editor.close()
        deletion.close()
        titleInput.clear()
        dateInput.clear()
        reminderInput.clear()
        editingId = ""
        deletingId = ""
    }

    anchors.centerIn: Overlay.overlay
    width: Math.min(appWindow.width - 22, 560)
    height: Math.min(appWindow.height - 44, 610)
    modal: true
    focus: true
    padding: 14
    palette.window: appWindow.sidebar
    palette.windowText: appWindow.ink
    palette.text: appWindow.ink
    palette.base: appWindow.raised
    palette.button: appWindow.raised
    palette.buttonText: appWindow.ink
    palette.highlight: appWindow.accent
    palette.placeholderText: appWindow.hint

    Timer {
        interval: 60000
        running: sheet.opened
        repeat: true
        onTriggered: sheet.calendar = new Date()
    }

    background: Rectangle {
        radius: 16
        color: sheet.appWindow.sidebar
        border.color: sheet.appWindow.divider
    }

    contentItem: ColumnLayout {
        spacing: 9

        RowLayout {
            Layout.fillWidth: true
            Label {
                Layout.fillWidth: true
                text: qsTr("Private To-do")
                color: sheet.appWindow.ink
                font.bold: true
                font.pixelSize: 20
            }
            Button {
                text: qsTr("Add task")
                visible: sheet.available
                onClicked: sheet.edit(null)
            }
            ToolButton {
                text: "×"
                Accessible.name: qsTr("Close Private To-do")
                onClicked: sheet.close()
            }
        }

        Label {
            Layout.fillWidth: true
            text: qsTr("Available offline. Syncs only with your paired Nearby devices.")
            wrapMode: Text.Wrap
            color: sheet.appWindow.hint
        }

        Label {
            visible: text.length > 0
            Layout.fillWidth: true
            text: sheet.taskStore ? String(sheet.taskStore.message || "") : ""
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            color: sheet.appWindow.hint
        }

        RowLayout {
            visible: Boolean(sheet.windowsReminders && sheet.windowsReminders.available)
            Layout.fillWidth: true
            Label {
                Layout.fillWidth: true
                text: sheet.windowsReminders && sheet.windowsReminders.status
                    ? sheet.windowsReminders.status
                    : qsTr("Allow Windows to check reminders every minute while you’re signed in, even after Nearline closes.")
                wrapMode: Text.Wrap
                textFormat: Text.PlainText
                color: sheet.appWindow.hint
            }
            Button {
                text: sheet.windowsReminders && sheet.windowsReminders.enabled
                    ? qsTr("Turn off") : qsTr("Enable Windows reminders")
                onClicked: if (sheet.windowsReminders) sheet.windowsReminders.setEnabled(!sheet.windowsReminders.enabled)
            }
        }

        NLComboBox {
            theme: sheet.appWindow
            id: filter
            objectName: "privateTaskBucket"
            Layout.fillWidth: true
            visible: sheet.available
            Accessible.name: qsTr("Task due date range")
            currentIndex: sheet.selectedBucket
            onActivated: (index) => sheet.selectedBucket = index
            model: [qsTr("Today"), qsTr("Tomorrow"), qsTr("This week"),
                qsTr("This month"), qsTr("Later"), qsTr("Undated")]
        }

        Label {
            visible: sheet.available && sheet.selectedBucket === 0
            text: qsTr("Today includes overdue tasks.")
            color: sheet.appWindow.hint
        }

        ListView {
            id: list
            objectName: "privateTaskList"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            visible: sheet.available
            spacing: 6
            model: sheet.visibleTasks
            ScrollBar.vertical: ScrollBar {}

            Label {
                anchors.centerIn: parent
                visible: list.count === 0
                text: qsTr("No tasks in this view.")
                color: sheet.appWindow.hint
            }

            delegate: Rectangle {
                id: card
                required property var modelData
                readonly property bool conflict: Boolean(modelData.draftConflict)
                width: list.width - 11
                height: rowLayout.implicitHeight + 14
                radius: 9
                color: sheet.appWindow.raised
                border.color: conflict ? sheet.appWindow.accent : sheet.appWindow.divider

                ColumnLayout {
                    id: rowLayout
                    anchors.fill: parent
                    anchors.margins: 7

                    RowLayout {
                        Layout.fillWidth: true
                        CheckBox {
                            visible: !card.conflict
                            checked: Boolean(card.modelData.done)
                            Accessible.name: qsTr("Mark complete: %1").arg(card.modelData.title)
                            onToggled: sheet.taskStore.setDone(String(card.modelData.id), checked)
                        }
                        Label {
                            Layout.fillWidth: true
                            color: sheet.appWindow.ink
                            text: card.modelData.title || qsTr("Untitled task")
                            textFormat: Text.PlainText
                            wrapMode: Text.Wrap
                        }
                    }

                    Label {
                        visible: text.length > 0 && !card.conflict
                        text: card.modelData.due || ""
                        textFormat: Text.PlainText
                        color: sheet.appWindow.hint
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: !card.conflict && !card.modelData.done && Number(card.modelData.reminder || 0) > 0
                        text: qsTr("Remind %1").arg(sheet.formatReminder(card.modelData.reminder))
                        textFormat: Text.PlainText
                        color: sheet.appWindow.hint
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: card.conflict
                        text: qsTr("This task changed on another device. Choose which version to keep.")
                        wrapMode: Text.Wrap
                        color: sheet.appWindow.hint
                    }
                    Repeater {
                        model: card.conflict ? card.modelData.versions || [] : []
                        delegate: RowLayout {
                            id: choiceRow
                            required property int index
                            required property var modelData
                            Layout.fillWidth: true
                            Label {
                                Layout.fillWidth: true
                                text: sheet.conflictSummary(choiceRow.modelData)
                                textFormat: Text.PlainText
                                wrapMode: Text.Wrap
                                color: sheet.appWindow.ink
                            }
                            Button {
                                text: qsTr("Keep")
                                Accessible.name: qsTr("Keep version %1").arg(choiceRow.index + 1)
                                onClicked: sheet.taskStore.resolveChoice(String(card.modelData.id), choiceRow.index)
                            }
                        }
                    }
                    Flow {
                        Layout.fillWidth: true
                        spacing: 4
                        Button {
                            visible: !card.conflict
                            text: qsTr("Edit")
                            onClicked: sheet.edit(card.modelData)
                        }
                        Button {
                            visible: !card.conflict
                            text: qsTr("Delete")
                            onClicked: {
                                sheet.deletingId = String(card.modelData.id)
                                deletion.open()
                            }
                        }
                    }
                }
            }
        }

        Item { Layout.fillHeight: true; visible: !sheet.available }
    }

    Dialog {
        id: editor
        anchors.centerIn: parent
        width: Math.min(sheet.width - 12, 420)
        modal: true
        title: sheet.editingId ? qsTr("Edit task") : qsTr("Add task")
        standardButtons: Dialog.Cancel
        onOpened: titleInput.forceActiveFocus()

        contentItem: ColumnLayout {
            TextField {
                id: titleInput
                objectName: "privateTaskTitleInput"
                Layout.fillWidth: true
                placeholderText: qsTr("Task title")
                Accessible.name: placeholderText
                maximumLength: 256
                onAccepted: if (save.enabled) save.clicked()
            }
            TextField {
                id: dateInput
                objectName: "privateTaskDueInput"
                Layout.fillWidth: true
                placeholderText: qsTr("Optional due date (YYYY-MM-DD)")
                Accessible.name: placeholderText
                maximumLength: 10
                onAccepted: if (save.enabled) save.clicked()
            }
            Label {
                visible: !sheet.validDue(dateInput.text)
                text: qsTr("Enter a valid date in YYYY-MM-DD format.")
                color: sheet.appWindow.hint
                Layout.fillWidth: true
                wrapMode: Text.Wrap
            }
            TextField {
                id: reminderInput
                objectName: "privateTaskReminderInput"
                Layout.fillWidth: true
                placeholderText: qsTr("Reminder (YYYY-MM-DD HH:MM)")
                Accessible.name: qsTr("Reminder date and local time")
                maximumLength: 16
                onAccepted: if (save.enabled) save.clicked()
            }
            Label {
                Layout.fillWidth: true
                visible: reminderInput.text.length > 0
                text: sheet.draftReminder < 0
                    ? qsTr("Enter a valid local date and 24-hour time.")
                    : qsTr("The same instant syncs to your paired devices. Nearline must be running to alert you.")
                color: sheet.appWindow.hint
                wrapMode: Text.Wrap
            }
            Label {
                visible: sheet.editError.length > 0
                text: sheet.editError
                textFormat: Text.PlainText
                color: sheet.appWindow.hint
                Layout.fillWidth: true
                wrapMode: Text.Wrap
            }
            Button {
                id: save
                objectName: "privateTaskSave"
                text: qsTr("Save")
                enabled: sheet.available && titleInput.text.trim().length > 0
                    && sheet.validDue(dateInput.text) && sheet.draftReminder >= 0
                onClicked: {
                    const saved = sheet.taskStore.saveWithReminder(sheet.editingId, titleInput.text, dateInput.text,
                        sheet.draftReminder, sheet.openedTitle, sheet.openedDue, sheet.openedReminder)
                    if (saved !== false) {
                        if (!sheet.editingId || dateInput.text !== sheet.openedDue)
                            sheet.selectedBucket = sheet.bucket(dateInput.text, sheet.calendar)
                        editor.close()
                    } else sheet.editError = sheet.taskStore.message || qsTr("Could not save this task.")
                }
            }
        }
    }

    Dialog {
        id: deletion
        anchors.centerIn: parent
        width: Math.min(sheet.width - 12, 420)
        modal: true
        title: qsTr("Delete this task?")
        standardButtons: Dialog.Yes | Dialog.Cancel
        onAccepted: if (sheet.available && sheet.deletingId) sheet.taskStore.erase(sheet.deletingId)
        contentItem: Label {
            text: qsTr("The task will be deleted from your linked devices when they sync.")
            wrapMode: Text.Wrap
        }
    }
}
