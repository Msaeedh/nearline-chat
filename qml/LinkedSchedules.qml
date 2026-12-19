pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Popup {
    id: sheet
    required property var app
    required property var store
    required property var timeParser
    objectName: "linkedSchedulesSheet"
    readonly property var actions: ["nearby", "rooms", "todo", "lock", "reminder", "downloads"]
    property string editing: ""
    property var selected: ["local"]
    property string permissionId: ""

    function actionName(action) {
        switch (action) {
        case "reminder": return qsTr("Show a reminder")
        case "downloads": return qsTr("Open Downloads")
        case "nearby": return qsTr("Open Nearby")
        case "rooms": return qsTr("Open Rooms")
        case "todo": return qsTr("Open Private To-do")
        default: return qsTr("Lock selected devices")
        }
    }

    function statusName(code, withdrawal) {
        switch (code) {
        case "pending": return withdrawal ? qsTr("Cancellation not confirmed") : qsTr("Waiting for confirmation")
        case "recorded": return withdrawal ? qsTr("Cancellation recorded") : qsTr("Saved on device")
        case "denied": return qsTr("Not allowed on device")
        case "expired": return qsTr("Not saved: expired")
        case "finished": return qsTr("Too late to change")
        case "unpaired": return qsTr("Unpaired; earlier action not confirmed canceled")
        case "stale":
        case "conflict": return qsTr("Device did not accept this change")
        case "completed": return qsTr("Completed")
        case "requested": return qsTr("Lock requested")
        case "blocked": return qsTr("Blocked")
        case "deferred": return qsTr("Ready to open")
        case "missed": return qsTr("Missed")
        case "canceled": return qsTr("Canceled")
        case "unconfirmed": return qsTr("Not confirmed")
        case "running": return qsTr("Running")
        default: return qsTr("Scheduled")
        }
    }

    function edit(entry) {
        editing = entry ? String(entry.id) : ""
        actionPicker.currentIndex = entry ? actions.indexOf(String(entry.action)) : 0
        when.text = entry ? Qt.formatDateTime(new Date(Number(entry.at)), "yyyy-MM-dd HH:mm") : ""
        selected = ["local"]
        editor.open()
    }

    function choose(id, checked) {
        selected = checked ? (selected.includes(id) ? selected : selected.concat([id]))
                           : selected.filter(item => item !== id)
    }

    anchors.centerIn: Overlay.overlay
    width: Math.min(app.width - 22, 590)
    height: Math.min(app.height - 44, 595)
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
    background: Rectangle { radius: 16; color: sheet.app.sidebar; border.color: sheet.app.divider }
    contentItem: ColumnLayout {
        spacing: 9
        RowLayout {
            Layout.fillWidth: true
            Label {
                Layout.fillWidth: true
                text: qsTr("Linked Schedules")
                color: sheet.app.ink
                font.pixelSize: 20
                font.bold: true
            }
            ScheduleButton { objectName: "addLinkedSchedule"; text: qsTr("Add"); onClicked: sheet.edit(null) }
            ScheduleButton { text: "×"; Accessible.name: qsTr("Close linked schedules"); onClicked: sheet.close() }
        }
        TabBar {
            id: tabs
            Layout.fillWidth: true
            TabButton { text: qsTr("Sent") }
            TabButton { text: qsTr("On this device") }
            TabButton { text: qsTr("Permissions") }
        }
        Label {
            Layout.fillWidth: true
            text: tabs.currentIndex === 2
                ? qsTr("Allow a paired device to schedule opening a Nearline page or locking this device. Off by default.")
                : qsTr("Nearline must be running when the action is due. Offline devices may still follow an older schedule until they confirm the change.")
            wrapMode: Text.Wrap
            color: sheet.app.hint
        }
        Label {
            visible: text.length > 0
            Layout.fillWidth: true
            text: sheet.store.error
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            color: sheet.app.hint
        }
        ListView {
            id: list
            objectName: "linkedScheduleList"
            Layout.fillHeight: true
            Layout.fillWidth: true
            spacing: 7
            clip: true
            model: tabs.currentIndex === 0 ? sheet.store.outgoing
                 : tabs.currentIndex === 1 ? sheet.store.incoming : sheet.store.devices
            ScrollBar.vertical: ScrollBar { LayoutMirroring.enabled: false; anchors.right: parent.right }
            Label {
                anchors.centerIn: parent
                visible: list.count === 0
                text: tabs.currentIndex === 2 ? qsTr("No paired devices.") : qsTr("Nothing scheduled yet.")
                color: sheet.app.hint
            }
            delegate: Rectangle {
                id: card
                required property var modelData
                readonly property bool sent: tabs.currentIndex === 0
                readonly property bool received: tabs.currentIndex === 1
                width: list.width - 8
                height: row.implicitHeight + 16
                radius: 8
                color: sheet.app.raised
                border.color: sheet.app.divider
                ColumnLayout {
                    id: row
                    anchors.fill: parent
                    anchors.margins: 8
                    Label {
                        Layout.fillWidth: true
                        color: sheet.app.ink
                        font.bold: true
                        textFormat: Text.PlainText
                        wrapMode: Text.Wrap
                        text: (card.sent || card.received) && card.modelData.action
                            ? sheet.actionName(card.modelData.action) : (card.modelData.label || "")
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: card.sent || card.received
                        textFormat: Text.PlainText
                        wrapMode: Text.Wrap
                        color: sheet.app.hint
                        text: !(card.sent || card.received) || !card.modelData.at ? ""
                            : Qt.formatDateTime(new Date(Number(card.modelData.at)), "yyyy-MM-dd HH:mm")
                            + (card.received ? " · " + card.modelData.label + " · " + sheet.statusName(card.modelData.state, false) : "")
                    }
                    Repeater {
                        model: card.sent ? (card.modelData.targets || []) : []
                        Label {
                            required property var modelData
                            Layout.fillWidth: true
                            color: sheet.app.hint
                            wrapMode: Text.Wrap
                            textFormat: Text.PlainText
                            text: modelData.label + " · " + sheet.statusName(modelData.status, card.modelData.withdrawn)
                        }
                    }
                    RowLayout {
                        visible: card.sent && !card.modelData.withdrawn
                        Button {
                            text: qsTr("Edit time")
                            visible: Number(card.modelData.at) > Date.now()
                            onClicked: sheet.edit(card.modelData)
                        }
                        Button {
                            objectName: "cancelLinkedSchedule"
                            text: qsTr("Cancel")
                            onClicked: sheet.store.cancel(card.modelData.id)
                        }
                    }
                    Button {
                        visible: card.received && card.modelData.state === "deferred"
                        text: qsTr("Open now")
                        onClicked: sheet.store.openDeferred(card.modelData.device, card.modelData.id)
                    }
                    Button {
                        visible: !card.sent && !card.received
                        text: card.modelData.allowed ? qsTr("Turn off scheduling access") : qsTr("Allow scheduling")
                        onClicked: {
                            if (card.modelData.allowed) sheet.store.setAllowed(card.modelData.id, false)
                            else { sheet.permissionId = card.modelData.id; permission.open() }
                        }
                    }
                }
            }
        }
    }

    Dialog {
        id: permission
        anchors.centerIn: parent
        width: Math.min(sheet.width - 12, 430)
        modal: true
        title: qsTr("Allow this paired device?")
        palette: sheet.palette
        background: Rectangle { radius: 12; color: sheet.app.sidebar; border.color: sheet.app.divider }
        standardButtons: Dialog.Yes | Dialog.No
        onAccepted: sheet.store.setAllowed(sheet.permissionId, true)
        // A bounded confirmation body keeps wrapping out of dialog sizing.
        contentWidth: Math.max(1, width - leftPadding - rightPadding)
        contentHeight: 108
        contentItem: Flickable {
            id: permissionTextViewport
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            contentWidth: width
            contentHeight: permissionText.implicitHeight
            ScrollBar.vertical: ScrollBar { LayoutMirroring.enabled: false; anchors.right: parent.right }
            Label {
                id: permissionText
                width: Math.max(1, permissionTextViewport.width - 12)
                color: sheet.app.ink
                text: qsTr("This device can schedule Nearline pages and lock your device without asking again. Turn this off in Permissions at any time.")
                wrapMode: Text.Wrap
            }
        }
    }

    Dialog {
        id: editor
        anchors.centerIn: parent
        width: Math.min(sheet.width - 12, 430)
        height: Math.min(500, sheet.height - 14)
        modal: true
        title: sheet.editing ? qsTr("Edit linked schedule") : qsTr("Schedule on selected devices")
        palette: sheet.palette
        background: Rectangle { radius: 12; color: sheet.app.sidebar; border.color: sheet.app.divider }
        contentItem: ColumnLayout {
            NLComboBox {
                id: actionPicker
                theme: sheet.app
                Layout.fillWidth: true
                enabled: !sheet.editing
                Accessible.name: qsTr("Scheduled action")
                model: sheet.actions.map(action => sheet.actionName(action))
            }
            TextField {
                id: when
                objectName: "linkedScheduleTime"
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
            ListView {
                id: targets
                visible: !sheet.editing
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                model: [{ "id": "local", "label": qsTr("This device") }].concat(sheet.store.devices)
                ScrollBar.vertical: ScrollBar { LayoutMirroring.enabled: false; anchors.right: parent.right }
                delegate: CheckBox {
                    id: targetBox
                    required property var modelData
                    width: targets.width - 8
                    checked: sheet.selected.includes(modelData.id)
                    text: modelData.label
                    onToggled: sheet.choose(modelData.id, checked)
                    contentItem: Label {
                        text: targetBox.text
                        color: sheet.app.ink
                        textFormat: Text.PlainText
                        leftPadding: targetBox.indicator.width + targetBox.spacing
                        verticalAlignment: Text.AlignVCenter
                        elide: Text.ElideRight
                    }
                }
            }
            CheckBox {
                id: lockConsent
                Layout.fillWidth: true
                visible: actionPicker.currentIndex === 3
                text: qsTr("Confirm scheduling the lock")
            }
            Label {
                visible: text.length > 0
                text: sheet.store.error
                Layout.fillWidth: true
                color: sheet.app.hint
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
            }
            RowLayout {
                Layout.fillWidth: true
                LayoutMirroring.enabled: false
                Item { Layout.fillWidth: true }
                ScheduleButton { text: qsTr("Cancel"); onClicked: editor.close() }
                ScheduleButton {
                id: saveButton
                objectName: "saveLinkedSchedule"
                text: qsTr("Save")
                readonly property double timestamp: Number(sheet.timeParser.parseReminder(when.text.trim()))
                enabled: timestamp > 0 && (sheet.editing.length > 0 || sheet.selected.length > 0)
                    && (actionPicker.currentIndex !== 3 || lockConsent.checked)
                onClicked: {
                    if (sheet.editing ? sheet.store.edit(sheet.editing, timestamp)
                          : sheet.store.save(sheet.actions[actionPicker.currentIndex], timestamp, sheet.selected))
                        editor.close()
                }
            }
            }
        }
        onOpened: { lockConsent.checked = false; when.forceActiveFocus() }
    }
}
