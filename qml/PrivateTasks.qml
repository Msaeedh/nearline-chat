pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic as Basic
import QtQuick.Layouts

Popup {
    id: sheet
    objectName: "privateTasksSheet"

    // Tasks are available before pairing; the transport authorizes sync separately.
    required property var appWindow
    required property var taskStore
    property var taskSync: null
    property var windowsReminders: null
    readonly property bool available: Boolean(taskStore)
    property int selectedBucket: 0
    property date calendar: new Date()
    property string editingId: ""
    property string openedTitle: ""
    property string openedDue: ""
    property double openedReminder: 0
    readonly property double draftReminder: !remind.checked ? 0
        : (taskStore ? Number(taskStore.parseReminder(
            String(year.value).padStart(4, "0") + "-" +
            String(month.value).padStart(2, "0") + "-" +
            String(day.value).padStart(2, "0") + " " +
            String(hour.value).padStart(2, "0") + ":" +
            String(minute.value).padStart(2, "0"))) : -1)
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
        remind.checked = !row || openedReminder > 0
        const nextHour = Math.floor(Date.now() / 3600000) * 3600000 + 3600000
        const date = new Date(openedReminder > 0 ? openedReminder : nextHour)
        year.value = date.getFullYear()
        month.value = date.getMonth() + 1
        day.value = date.getDate()
        hour.value = date.getHours()
        minute.value = date.getMinutes()
        editError = ""
        titleInput.text = openedTitle
        dateInput.text = openedDue
        editor.open()
    }

    function openScheduledTask(id) {
        if (!available || editor.opened || deletion.opened) return false
        const task = taskStore.tasks.find(row => row.id === id && !row.draftConflict)
        if (!task) return false
        selectedBucket = bucket(task.due, new Date())
        open()
        edit(task)
        return true
    }

    onOpened: calendar = new Date()
    onClosed: {
        editor.close()
        deletion.close()
        editingId = ""
        deletingId = ""
        titleInput.clear()
        dateInput.clear()
    }
    onAvailableChanged: if (!available) {
        editor.close()
        deletion.close()
        titleInput.clear()
        dateInput.clear()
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

        Button {
            id: statusToggle
            checkable: true
            visible: sheet.taskSync && sheet.taskSync.deviceStatuses.length > 0
            text: checked ? qsTr("Hide device reminder status") : qsTr("Show device reminder status")
        }
        ListView {
            Layout.fillWidth: true
            Layout.preferredHeight: visible ? Math.min(contentHeight, 100) : 0
            visible: statusToggle.checked
            clip: true
            model: sheet.taskSync ? sheet.taskSync.deviceStatuses : []
            ScrollBar.vertical: ScrollBar { LayoutMirroring.enabled: false; anchors.right: parent.right }
            delegate: Label {
                required property var modelData
                textFormat: Text.PlainText
                width: ListView.view.width - 10
                elide: Text.ElideRight
                color: sheet.appWindow.ink
                text: qsTr("%1: %2").arg(modelData.name)
                    .arg(modelData.status === "ready" ? qsTr("Ready")
                        : modelData.status === "off" ? qsTr("Notifications off")
                        : modelData.status === "pending" ? qsTr("Waiting to sync") : qsTr("Unknown"))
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
            ScrollBar.vertical: ScrollBar { LayoutMirroring.enabled: false; anchors.right: parent.right }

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

    component TaskField: Basic.TextField {
        id: field
        Layout.fillWidth: true
        color: sheet.appWindow.ink
        placeholderTextColor: sheet.appWindow.hint
        selectionColor: sheet.appWindow.accent
        selectedTextColor: sheet.appWindow.accentInk
        background: Rectangle {
            implicitHeight: 40
            radius: 8
            color: sheet.appWindow.raised
            border.color: field.activeFocus ? sheet.appWindow.accent : sheet.appWindow.divider
            border.width: field.activeFocus ? 2 : 1
        }
    }

    component TaskSpin: Basic.SpinBox {
        id: spin
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        leftPadding: buttonWidth
        rightPadding: buttonWidth
        topPadding: 0
        bottomPadding: 0
        implicitHeight: 42
        readonly property real buttonWidth: Math.min(42, Math.max(32, Math.floor((width - 54) / 2)))
        contentItem: TextInput {
            text: spin.displayText
            color: sheet.appWindow.ink
            font: spin.font
            horizontalAlignment: Qt.AlignHCenter
            verticalAlignment: Qt.AlignVCenter
            readOnly: !spin.editable
            selectByMouse: true
            inputMethodHints: Qt.ImhDigitsOnly
            validator: spin.validator
            selectionColor: sheet.appWindow.accent
            selectedTextColor: sheet.appWindow.accentInk
        }
        background: Rectangle {
            radius: 8
            color: sheet.appWindow.raised
            border.color: spin.activeFocus ? sheet.appWindow.accent : sheet.appWindow.divider
        }
        down.indicator: Rectangle {
            x: spin.mirrored ? spin.width - width : 0
            width: spin.buttonWidth
            height: spin.height
            radius: 8
            color: spin.down.pressed ? sheet.appWindow.divider : "transparent"
            Text {
                anchors.centerIn: parent
                text: "−"
                color: spin.value > spin.from ? sheet.appWindow.ink : sheet.appWindow.hint
            }
        }
        up.indicator: Rectangle {
            x: spin.mirrored ? 0 : spin.width - width
            width: spin.buttonWidth
            height: spin.height
            radius: 8
            color: spin.up.pressed ? sheet.appWindow.divider : "transparent"
            Text {
                anchors.centerIn: parent
                text: "+"
                color: spin.value < spin.to ? sheet.appWindow.ink : sheet.appWindow.hint
            }
        }
        textFromValue: (value, locale) => String(value)
    }

    Basic.Dialog {
        id: editor
        anchors.centerIn: parent
        width: Math.min(sheet.width - 12, 420)
        modal: true
        title: sheet.editingId ? qsTr("Edit task") : qsTr("Add task")
        objectName: "privateTaskEditor"
        padding: 14
        palette.window: sheet.appWindow.sidebar
        palette.windowText: sheet.appWindow.ink
        palette.text: sheet.appWindow.ink
        palette.base: sheet.appWindow.raised
        palette.button: sheet.appWindow.raised
        palette.buttonText: sheet.appWindow.ink
        palette.highlight: sheet.appWindow.accent
        palette.highlightedText: sheet.appWindow.accentInk
        palette.placeholderText: sheet.appWindow.hint
        background: Rectangle {
            radius: 14
            color: sheet.appWindow.sidebar
            border.color: sheet.appWindow.divider
        }
        header: Label {
            text: editor.title
            color: sheet.appWindow.ink
            padding: 14
            font.bold: true
            font.pixelSize: 18
        }
        footer: RowLayout {
            Item { Layout.fillWidth: true }
            NLButton {
                text: qsTr("Cancel")
                base: sheet.appWindow.raised
                ink: sheet.appWindow.ink
                stroke: sheet.appWindow.divider
                focusColor: sheet.appWindow.accent
                Layout.rightMargin: 14
                Layout.bottomMargin: 12
                onClicked: editor.reject()
            }
        }
        onOpened: titleInput.forceActiveFocus()
        height: Math.min(implicitHeight, sheet.appWindow.height - 24)

        contentItem: ScrollView {
            id: editorScroll
            clip: true
            contentWidth: availableWidth
            ColumnLayout {
                width: editorScroll.availableWidth
                TaskField {
                    id: titleInput
                    objectName: "privateTaskTitleInput"
                    Layout.fillWidth: true
                    placeholderText: qsTr("Task title")
                    Accessible.name: placeholderText
                    maximumLength: 256
                    onAccepted: if (save.enabled) save.clicked()
                }
                TaskField {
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
                Basic.Switch {
                    id: remind
                    objectName: "privateTaskRemindSwitch"
                    text: qsTr("Remind me")
                    palette.windowText: sheet.appWindow.ink
                    palette.mid: sheet.appWindow.divider
                    palette.highlight: sheet.appWindow.accent
                }
                GridLayout {
                    Layout.fillWidth: true
                    visible: remind.checked
                    columns: width < 374 ? 2 : 3
                    columnSpacing: 8
                    rowSpacing: 3
                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        Label { text: qsTr("Year"); color: sheet.appWindow.ink }
                        TaskSpin {
                            id: year
                            objectName: "privateTaskReminderYear"
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            Accessible.name: qsTr("Year")
                            editable: true
                            // The store accepts 2000–2099 UTC. Preserve an
                            // existing local boundary year after a zone change.
                            from: Math.min(2000, sheet.openedReminder > 0
                                ? new Date(sheet.openedReminder).getFullYear() : 2000)
                            to: Math.max(2099, sheet.openedReminder > 0
                                ? new Date(sheet.openedReminder).getFullYear() : 2099)
                        }
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        Label { text: qsTr("Month"); color: sheet.appWindow.ink }
                        TaskSpin {
                            id: month
                            objectName: "privateTaskReminderMonth"
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            Accessible.name: qsTr("Month")
                            editable: true
                            from: 1
                            to: 12
                        }
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        Label { text: qsTr("Day"); color: sheet.appWindow.ink }
                        TaskSpin {
                            id: day
                            objectName: "privateTaskReminderDay"
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            Accessible.name: qsTr("Day")
                            editable: true
                            from: 1
                            to: new Date(year.value, month.value, 0).getDate()
                        }
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        Label { text: qsTr("Hour (24h)"); color: sheet.appWindow.ink }
                        TaskSpin {
                            id: hour
                            objectName: "privateTaskReminderHour"
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            Accessible.name: qsTr("Hour (24h)")
                            editable: true
                            from: 0
                            to: 23
                        }
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        Label { text: qsTr("Minute"); color: sheet.appWindow.ink }
                        TaskSpin {
                            id: minute
                            objectName: "privateTaskReminderMinute"
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            Accessible.name: qsTr("Minute")
                            editable: true
                            from: 0
                            to: 59
                        }
                    }
                }
                Label {
                    Layout.fillWidth: true
                    visible: remind.checked
                    text: sheet.draftReminder < 0
                        ? qsTr("Choose a valid date and local time.")
                        : qsTr("The reminder syncs to your paired devices when they’re reachable. Each device needs notifications enabled.")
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
                NLButton {
                    id: save
                    base: sheet.appWindow.accent
                    ink: sheet.appWindow.accentInk
                    stroke: sheet.appWindow.accent
                    focusColor: sheet.appWindow.ink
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
