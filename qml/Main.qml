pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ApplicationWindow {
    id: win
    objectName: "nearlineMain"
    width: 1120
    height: 760
    minimumWidth: 320
    minimumHeight: 480
    visible: true
    title: "Nearline Chat"

    readonly property bool compact: width < 730
    readonly property bool dark: preferences.themeMode !== "light"
    readonly property string choice: preferences.paletteName
    readonly property color accent: dark
        ? (choice === "ember" ? "#ffc298" : choice === "iris" ? "#d6c1ff" : "#a8e7c1")
        : (choice === "ember" ? "#8c431f" : choice === "iris" ? "#62439e" : "#206443")
    readonly property color accentInk: dark
        ? (choice === "ember" ? "#382016" : choice === "iris" ? "#261a39" : "#152c22")
        : "#ffffff"
    readonly property color tone: dark
        ? (choice === "ember" ? "#382620" : choice === "iris" ? "#30263d" : "#21362d")
        : (choice === "ember" ? "#f5e1d5" : choice === "iris" ? "#eee4f9" : "#dcefe1")
    readonly property color canvas: dark ? "#111917" : "#f7f5ee"
    readonly property color sidebar: dark ? "#18221e" : "#fbfaf5"
    readonly property color raised: dark ? "#202d27" : "#ffffff"
    readonly property color divider: dark ? "#36453d" : "#d7dcd3"
    readonly property color ink: dark ? "#f0f3e9" : "#1d2b24"
    readonly property color hint: dark ? "#adbbb1" : "#536259"
    readonly property color offlineDot: dark ? "#9ba9a1" : "#697970"
    readonly property string activePeerId: mesh.selectedPeerId || ""
    readonly property bool selected: activePeerId.length > 0
    readonly property var peerData: mesh.peers
    readonly property var messageData: mesh.messages
    readonly property bool selectedOnline: {
        const people = peerData || []
        for (let i = 0; i < people.length; ++i)
            if (people[i].id === win.activePeerId) return !!people[i].online
        return false
    }

    readonly property bool someoneNearby: {
        const people = peerData || []
        for (let i = 0; i < people.length; ++i)
            if (people[i].online) return true
        return false
    }
    property bool mobileConversation: false
    property string composerNotice: ""
    onActivePeerIdChanged: {
        mobileConversation = activePeerId.length > 0
        if (composer) restoreDraft()
    }
    Component.onCompleted: {
        if (activePeerId) {
            mobileConversation = true
            restoreDraft()
        }
    }
    onClosing: function(event) {
        if (Qt.platform.os === "android" && compact && mobileConversation && !settings.opened && !nameSheet.opened) {
            event.accepted = false
            leaveConversation()
        }
    }
    property var drafts: ({})
    property string draftPeer: ""
    color: canvas
    font.family: Qt.platform.os === "windows" ? "Segoe UI" : Qt.platform.os === "android" ? "Roboto" : "DejaVu Sans"

    function initials(name) {
        const chunks = (name || "?").trim().split(/\s+/)
        if (!chunks[0]) return "?"
        return (Array.from(chunks[0])[0] + (chunks.length > 1 ? Array.from(chunks[chunks.length - 1])[0] : "")).toUpperCase()
    }
    function enterPeer(peerId) {
        stash()
        mesh.selectPeer(peerId)
        if (compact && activePeerId === peerId) {
            mobileConversation = true
            Qt.inputMethod.hide()
        }
    }
    function leaveConversation() {
        stash()
        mobileConversation = false
        mesh.selectPeer("")
        Qt.inputMethod.hide()
    }
    function stash() {
        if (draftPeer) drafts[draftPeer] = composer.text
    }
    function restoreDraft() {
        stash()
        draftPeer = activePeerId
        composer.text = drafts[draftPeer] || ""
        composerNotice = ""
        Qt.callLater(chatList.positionViewAtEnd)
    }
    function sendCurrent() {
        const text = composer.text.trim()
        if (!selected || !selectedOnline || !text.length) return
        if (mesh.send(text)) {
            composer.clear()
            composerNotice = ""
            stash()
            Qt.callLater(chatList.positionViewAtEnd)
        } else {
            composerNotice = mesh.statusText || "This message could not be sent."
        }
    }
    function formattedDelivery(state) {
        if (state === "sent") return "Delivered"
        if (state === "sending") return "Sending…"
        if (state === "failed") return "Not sent"
        return state || ""
    }
    function scrollAfterChange() {
        Qt.callLater(function() {
            if (chatList.count > 0) chatList.positionViewAtEnd()
        })
    }

    component LabelText: Label {
        textFormat: Text.PlainText
        color: win.ink
        font.pixelSize: 14
        elide: Text.ElideRight
    }
    component SmallText: LabelText {
        color: win.hint
        font.pixelSize: 12
    }
    component BadgeText: LabelText {
        color: win.accent
        font.pixelSize: 11
        font.weight: Font.DemiBold
        font.letterSpacing: 1.3
    }
    component Action: NLButton {
        base: win.raised
        ink: win.ink
        stroke: win.divider
        focusColor: win.accent
    }
    component AccentAction: Action {
        base: win.accent
        ink: win.accentInk
        filled: true
    }
    component Avatar: Rectangle {
        property string person: "?"
        property bool live: false
        property int side: 42
        implicitWidth: side
        implicitHeight: side
        radius: side * 0.29
        color: win.tone
        border.color: win.divider
        Accessible.ignored: true
        Text {
            anchors.centerIn: parent
            text: win.initials(parent.person)
            color: win.accent
            font.family: win.font.family
            font.pixelSize: parent.side * 0.31
            font.weight: Font.DemiBold
        }
        Rectangle {
            visible: parent.live
            width: 11
            height: 11
            radius: width / 2
            color: win.accent
            border.color: win.sidebar
            border.width: 2
            anchors.right: parent.right
            anchors.bottom: parent.bottom
        }
    }
    component PaletteAction: Action {
        id: option
        required property string key
        required property color swatch
        Layout.fillWidth: true
        objectName: "palette_" + key
        checkable: true
        autoExclusive: true
        checked: win.choice === key
        base: checked ? win.tone : win.raised
        stroke: checked ? win.accent : win.divider
        Accessible.name: text + " palette"
        onClicked: preferences.paletteName = key
        contentItem: RowLayout {
            spacing: 5
            Rectangle { Layout.preferredWidth: 10; Layout.preferredHeight: 10; radius: 5; color: option.swatch; Accessible.ignored: true }
            LabelText { Layout.fillWidth: true; text: option.text; font.weight: Font.DemiBold; font.pixelSize: 13 }
        }
    }
    component SmallDot: Rectangle {
        property bool live: true
        width: 7
        height: 7
        radius: width / 2
        color: live ? win.accent : win.offlineDot
        Accessible.ignored: true
    }

    Item {
        anchors.fill: parent
        anchors.leftMargin: win.compact ? 0 : 20
        anchors.rightMargin: win.compact ? 0 : 20
        anchors.topMargin: win.compact ? 0 : 14
        anchors.bottomMargin: win.compact ? 0 : 20

        ColumnLayout {
            anchors.fill: parent
            spacing: win.compact ? 0 : 12

            RowLayout {
                Layout.fillWidth: true
                Layout.preferredHeight: win.compact ? 61 : 54
                Layout.leftMargin: win.compact ? 15 : 0
                Layout.rightMargin: win.compact ? 15 : 0
                spacing: 10

                Rectangle {
                    Layout.preferredWidth: 40
                    Layout.preferredHeight: 40
                    radius: 12
                    color: win.accent
                    Accessible.ignored: true
                    Text {
                        anchors.centerIn: parent
                        color: win.accentInk
                        text: "N"
                        font.family: win.font.family
                        font.pixelSize: 23
                        font.weight: Font.DemiBold
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 1
                    LabelText { text: "Nearline"; font.pixelSize: 18; font.weight: Font.DemiBold; Layout.fillWidth: true }
                    SmallText { text: "Local network chat"; Layout.fillWidth: true }
                }

                RowLayout {
                    visible: !win.compact
                    spacing: 7
                    SmallDot {}
                    SmallText { text: "NEARBY NETWORK"; font.letterSpacing: 0.9 }
                }
                Action { objectName: "settingsButton"; text: "Settings"; onClicked: settings.open() }
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                color: win.canvas
                border.color: win.divider
                border.width: 1
                radius: win.compact ? 0 : 21
                clip: true

                RowLayout {
                    anchors.fill: parent
                    anchors.margins: 1
                    spacing: 0

                    Rectangle {
                        id: peoplePane
                        objectName: "peoplePane"
                        visible: !win.compact || !win.mobileConversation
                        Layout.fillHeight: true
                        Layout.fillWidth: win.compact
                        Layout.preferredWidth: win.compact ? -1 : Math.max(278, Math.min(350, win.width * 0.30))
                        color: win.sidebar

                        ColumnLayout {
                            anchors.fill: parent
                            anchors.margins: win.compact ? 15 : 17
                            spacing: 10

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 6
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2
                                    BadgeText { text: "DISCOVERY"; Layout.fillWidth: true }
                                    LabelText { text: "Nearby people"; font.pixelSize: 22; font.weight: Font.DemiBold; Layout.fillWidth: true }
                                }
                                Action {
                                    objectName: "refreshButton"
                                    text: "Refresh"
                                    Accessible.description: "Scan for nearby devices on this network"
                                    onClicked: mesh.refresh()
                                }
                            }
                            SmallText {
                                text: "Open Nearline on another device using the same Wi-Fi or LAN."
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                                Layout.bottomMargin: 6
                            }

                            Item {
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                ListView {
                                    id: peopleList
                                    objectName: "peerList"
                                    anchors.fill: parent
                                    model: win.peerData
                                    clip: true
                                    spacing: 6
                                    boundsBehavior: Flickable.StopAtBounds
                                    ScrollBar.vertical: ScrollBar {}
                                    delegate: Button {
                                        id: peerRow
                                        required property var modelData
                                        readonly property bool active: modelData.id === win.activePeerId
                                        objectName: "peerRow_" + modelData.id
                                        width: peopleList.width
                                        height: 64
                                        hoverEnabled: true
                                        Accessible.name: modelData.name + (modelData.online ? ", nearby" : ", offline")
                                        Accessible.description: "Open conversation"
                                        onClicked: win.enterPeer(modelData.id)
                                        background: Rectangle {
                                            radius: 13
                                            color: peerRow.active ? win.tone : ((peerRow.hovered || peerRow.down) ? win.raised : "transparent")
                                            border.color: peerRow.visualFocus ? win.accent : (peerRow.active ? win.divider : "transparent")
                                            border.width: peerRow.visualFocus ? 2 : 1
                                        }
                                        contentItem: RowLayout {
                                            spacing: 10
                                            Avatar { person: peerRow.modelData.name; live: !!peerRow.modelData.online }
                                            ColumnLayout {
                                                Layout.fillWidth: true
                                                spacing: 2
                                                LabelText { text: peerRow.modelData.name; font.weight: Font.DemiBold; Layout.fillWidth: true }
                                                SmallText { text: peerRow.modelData.online ? "Nearby" : "Offline"; Layout.fillWidth: true }
                                            }
                                            LabelText { text: "›"; visible: win.compact; font.pixelSize: 21; color: win.hint; Accessible.ignored: true }
                                        }
                                    }
                                }

                                Rectangle {
                                    id: emptyPeerCard
                                    visible: peopleList.count === 0
                                    width: parent.width
                                    implicitHeight: emptyPeople.implicitHeight + 27
                                    radius: 13
                                    color: win.raised
                                    border.color: win.divider
                                    ColumnLayout {
                                        id: emptyPeople
                                        anchors.left: parent.left
                                        anchors.right: parent.right
                                        anchors.top: parent.top
                                        anchors.margins: 13
                                        spacing: 7
                                        SmallDot {}
                                        LabelText { text: "No one nearby yet"; font.weight: Font.DemiBold; Layout.fillWidth: true }
                                        SmallText {
                                            text: "Both devices need Nearline open. Guest Wi-Fi may block discovery."
                                            wrapMode: Text.WordWrap
                                            Layout.fillWidth: true
                                        }
                                    }
                                }
                                Item {
                                    visible: win.compact && peopleList.count === 0 && height >= 150
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.top: emptyPeerCard.bottom
                                    anchors.bottom: parent.bottom
                                    ColumnLayout {
                                        anchors.centerIn: parent
                                        width: Math.min(290, parent.width)
                                        spacing: 3
                                        Radar {
                                            Layout.alignment: Qt.AlignHCenter
                                            Layout.preferredWidth: Math.min(210, parent.parent.height - 44)
                                            Layout.preferredHeight: Layout.preferredWidth
                                            accent: win.accent
                                            ink: win.canvas
                                            surface: win.tone
                                        }
                                        BadgeText { Layout.fillWidth: true; horizontalAlignment: Text.AlignHCenter; text: "LOCAL DISCOVERY" }
                                    }
                                }
                            }

                            Rectangle {
                                Layout.fillWidth: true
                                Layout.preferredHeight: 66
                                color: win.raised
                                border.color: win.divider
                                radius: 13
                                RowLayout {
                                    anchors.fill: parent
                                    anchors.margins: 9
                                    spacing: 8
                                    Avatar { person: mesh.displayName; side: 36 }
                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 2
                                        LabelText { text: mesh.displayName || "This device"; font.weight: Font.DemiBold; Layout.fillWidth: true }
                                        SmallText { text: "Visible to nearby devices"; Layout.fillWidth: true }
                                    }
                                    Action { objectName: "editNameButton"; text: "Edit"; Accessible.name: "Edit display name"; onClicked: openName() }
                                }
                            }
                        }
                    }

                    Rectangle {
                        visible: !win.compact
                        Layout.preferredWidth: 1
                        Layout.fillHeight: true
                        color: win.divider
                    }

                    Item {
                        objectName: "conversationPane"
                        visible: !win.compact || win.mobileConversation
                        Layout.fillWidth: true
                        Layout.fillHeight: true

                        ColumnLayout {
                            anchors.fill: parent
                            spacing: 0

                            Rectangle {
                                visible: win.selected || (win.compact && win.mobileConversation)
                                Layout.fillWidth: true
                                Layout.preferredHeight: 67
                                color: win.sidebar
                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: win.compact ? 10 : 20
                                    anchors.rightMargin: win.compact ? 10 : 20
                                    spacing: 10
                                    Action {
                                        visible: win.compact
                                        objectName: "backToPeopleButton"
                                        text: "Back"
                                        Accessible.name: "Back to nearby people"
                                        onClicked: win.leaveConversation()
                                    }
                                    Avatar { person: mesh.selectedPeerName; live: win.selectedOnline; side: 39 }
                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 2
                                        LabelText { text: mesh.selectedPeerName || "Conversation"; font.pixelSize: 17; font.weight: Font.DemiBold; Layout.fillWidth: true }
                                        SmallText { text: win.selectedOnline ? "Nearby · Ready to chat" : "Offline · Messages unavailable"; Layout.fillWidth: true }
                                    }
                                }
                                Rectangle { width: parent.width; height: 1; anchors.bottom: parent.bottom; color: win.divider }
                            }

                            Item {
                                Layout.fillWidth: true
                                Layout.fillHeight: true

                                ListView {
                                    id: chatList
                                    objectName: "messageList"
                                    visible: win.selected && count > 0
                                    anchors.fill: parent
                                    anchors.leftMargin: win.compact ? 12 : 22
                                    anchors.rightMargin: win.compact ? 12 : 22
                                    topMargin: 15
                                    bottomMargin: 15
                                    spacing: 10
                                    model: win.selected ? win.messageData : []
                                    clip: true
                                    boundsBehavior: Flickable.StopAtBounds
                                    onCountChanged: win.scrollAfterChange()
                                    ScrollBar.vertical: ScrollBar {}

                                    delegate: Item {
                                        id: messageRow
                                        required property var modelData
                                        readonly property bool outbound: !!modelData.outgoing
                                        width: chatList.width
                                        height: messageBody.implicitHeight + 17
                                        Accessible.role: Accessible.StaticText
                                        Accessible.name: (outbound ? "You: " : mesh.selectedPeerName + ": ") + modelData.text

                                        ColumnLayout {
                                            id: messageBody
                                            anchors.top: parent.top
                                            x: messageRow.outbound ? parent.width - width - 8 : 0
                                            width: Math.min(parent.width * 0.79, 560, Math.max(Math.min(parent.width * 0.79, 125), messageLabel.implicitWidth + 26))
                                            spacing: 4

                                            Rectangle {
                                                Layout.fillWidth: true
                                                implicitHeight: messageLabel.implicitHeight + 20
                                                radius: 14
                                                color: messageRow.outbound ? win.tone : win.raised
                                                border.color: win.divider
                                                LabelText {
                                                    id: messageLabel
                                                    anchors.fill: parent
                                                    anchors.leftMargin: 12
                                                    anchors.rightMargin: 12
                                                    anchors.topMargin: 10
                                                    anchors.bottomMargin: 10
                                                    text: messageRow.modelData.text || ""
                                                    textFormat: Text.PlainText
                                                    wrapMode: Text.Wrap
                                                    elide: Text.ElideNone
                                                    color: win.ink
                                                    font.pixelSize: 15
                                                }
                                            }
                                            SmallText {
                                                Layout.fillWidth: true
                                                horizontalAlignment: messageRow.outbound ? Text.AlignRight : Text.AlignLeft
                                                text: [messageRow.modelData.time || "", messageRow.outbound ? win.formattedDelivery(messageRow.modelData.delivery) : ""].filter(Boolean).join("  ·  ")
                                                color: messageRow.modelData.delivery === "failed" ? (win.dark ? "#ffac98" : "#973627") : win.hint
                                            }
                                        }
                                    }
                                }

                                ColumnLayout {
                                    visible: !win.selected || chatList.count === 0
                                    anchors.centerIn: parent
                                    width: Math.min(parent.width - 30, 430)
                                    spacing: 8

                                    Radar {
                                        id: emptyRadar
                                        Layout.alignment: Qt.AlignHCenter
                                        Layout.preferredWidth: Math.max(64, Math.min(226, parent.parent.height * 0.55))
                                        Layout.preferredHeight: Layout.preferredWidth
                                        accent: win.accent
                                        ink: win.canvas
                                        surface: win.tone
                                        motion: !win.selected
                                    }
                                    BadgeText {
                                        Layout.fillWidth: true
                                        horizontalAlignment: Text.AlignHCenter
                                        text: win.selected ? "DIRECT CONVERSATION" : "LOCAL ONLY"
                                    }
                                    LabelText {
                                        Layout.fillWidth: true
                                        horizontalAlignment: Text.AlignHCenter
                                        font.weight: Font.DemiBold
                                        font.pixelSize: win.compact ? 23 : 29
                                        wrapMode: Text.WordWrap
                                        text: win.selected ? (win.selectedOnline ? "Say hello." : "This person is offline.") : "Start a nearby chat."
                                    }
                                    SmallText {
                                        Layout.fillWidth: true
                                        horizontalAlignment: Text.AlignHCenter
                                        font.pixelSize: 14
                                        wrapMode: Text.WordWrap
                                        text: win.selected
                                              ? (win.selectedOnline ? "Your first message starts the conversation." : "You can write a draft while you wait for them to come back.")
                                              : "Pick a person from the list to talk directly over your local network."
                                    }
                                }
                            }

                            LabelText {
                                visible: win.selected && win.composerNotice.length > 0
                                objectName: "composerNotice"
                                Layout.fillWidth: true
                                Layout.leftMargin: win.compact ? 11 : 17
                                Layout.rightMargin: win.compact ? 11 : 17
                                Layout.bottomMargin: 6
                                wrapMode: Text.WordWrap
                                color: win.dark ? "#ffac98" : "#973627"
                                text: win.composerNotice
                            }
                            Rectangle {
                                visible: win.selected
                                Layout.fillWidth: true
                                Layout.preferredHeight: composerRow.implicitHeight + 20
                                color: win.sidebar
                                Rectangle { width: parent.width; height: 1; color: win.divider }
                                RowLayout {
                                    id: composerRow
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.verticalCenter: parent.verticalCenter
                                    anchors.leftMargin: win.compact ? 10 : 17
                                    anchors.rightMargin: win.compact ? 10 : 17
                                    spacing: 8

                                    TextField {
                                        id: composer
                                        objectName: "messageInput"
                                        Layout.fillWidth: true
                                        implicitHeight: 48
                                        enabled: win.selected
                                        placeholderText: win.selectedOnline ? "Write a message" : "Write a draft"
                                        Accessible.name: "Message"
                                        color: win.ink
                                        placeholderTextColor: win.hint
                                        selectionColor: win.accent
                                        selectedTextColor: win.accentInk
                                        font.pixelSize: 15
                                        maximumLength: 2000
                                        leftPadding: 13
                                        rightPadding: 13
                                        background: Rectangle {
                                            radius: 12
                                            color: win.raised
                                            border.color: composer.activeFocus ? win.accent : win.divider
                                            border.width: composer.activeFocus ? 2 : 1
                                        }
                                        onAccepted: win.sendCurrent()
                                        onTextEdited: win.composerNotice = ""
                                    }
                                    AccentAction {
                                        objectName: "sendButton"
                                        text: "Send"
                                        Layout.preferredHeight: 48
                                        enabled: win.selectedOnline && composer.text.trim().length > 0
                                        onClicked: win.sendCurrent()
                                    }
                                }
                            }
                        }
                    }
                }
            }

            RowLayout {
                visible: !win.compact
                Layout.fillWidth: true
                spacing: 7
                SmallDot { live: win.someoneNearby }
                SmallText { Layout.fillWidth: true; text: mesh.statusText || "Nearline is looking for nearby devices." }
                SmallText { text: "DIRECT DEVICE-TO-DEVICE"; font.letterSpacing: 0.9 }
            }
        }
    }

    function openName() {
        nameField.text = mesh.displayName || ""
        nameSheet.open()
        nameField.forceActiveFocus()
        nameField.selectAll()
    }
    function saveName() {
        const candidate = nameField.text.trim()
        if (!candidate.length) return
        mesh.displayName = candidate
        nameSheet.close()
        Qt.inputMethod.hide()
    }

    component Sheet: Popup {
        width: Math.min(430, win.width - 26)
        padding: 18
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        background: Rectangle {
            radius: 20
            color: win.sidebar
            border.color: win.divider
        }
        Overlay.modal: Rectangle { color: "#990c100e" }
    }
    Sheet {
        id: nameSheet
        objectName: "nameSheet"
        contentItem: ColumnLayout {
            spacing: 12
            BadgeText { text: "YOUR DEVICE"; Layout.fillWidth: true }
            LabelText { text: "Display name"; font.pixelSize: 23; font.weight: Font.DemiBold; Layout.fillWidth: true }
            SmallText { text: "This is the name people see on your local network."; wrapMode: Text.WordWrap; Layout.fillWidth: true }
            TextField {
                id: nameField
                objectName: "displayNameInput"
                Accessible.name: "Display name"
                Layout.fillWidth: true
                implicitHeight: 46
                leftPadding: 12
                rightPadding: 12
                color: win.ink
                maximumLength: 32
                background: Rectangle { radius: 10; color: win.raised; border.color: nameField.activeFocus ? win.accent : win.divider }
                onAccepted: win.saveName()
            }
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                Action { text: "Cancel"; onClicked: nameSheet.close() }
                AccentAction { text: "Save"; objectName: "saveDisplayName"; enabled: nameField.text.trim().length > 0; onClicked: win.saveName() }
            }
        }
    }
    Sheet {
        id: settings
        objectName: "settingsSheet"
        contentItem: ColumnLayout {
            spacing: 11
            RowLayout {
                Layout.fillWidth: true
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 2
                    BadgeText { text: "YOUR PREFERENCES"; Layout.fillWidth: true }
                    LabelText { text: "Appearance"; font.pixelSize: 23; font.weight: Font.DemiBold; Layout.fillWidth: true }
                }
                Action { text: "Done"; objectName: "closeSettings"; onClicked: settings.close() }
            }
            SmallText { text: "Choose your mode and highlight color."; wrapMode: Text.WordWrap; Layout.fillWidth: true }
            LabelText { text: "Mode"; font.weight: Font.DemiBold; Layout.topMargin: 4 }
            RowLayout {
                Layout.fillWidth: true
                ButtonGroup { id: modeGroup }
                Action {
                    objectName: "darkThemeButton"
                    text: "Dark"
                    Layout.fillWidth: true
                    checkable: true
                    autoExclusive: true
                    ButtonGroup.group: modeGroup
                    checked: win.dark
                    base: win.dark ? win.tone : win.raised
                    stroke: win.dark ? win.accent : win.divider
                    onClicked: preferences.themeMode = "dark"
                }
                Action {
                    objectName: "lightThemeButton"
                    text: "Light"
                    Layout.fillWidth: true
                    checkable: true
                    autoExclusive: true
                    ButtonGroup.group: modeGroup
                    checked: !win.dark
                    base: !win.dark ? win.tone : win.raised
                    stroke: !win.dark ? win.accent : win.divider
                    onClicked: preferences.themeMode = "light"
                }
            }
            LabelText { text: "Palette"; font.weight: Font.DemiBold; Layout.topMargin: 4 }
            RowLayout {
                Layout.fillWidth: true
                ButtonGroup { id: paletteGroup }
                PaletteAction { key: "aurora"; text: "Aurora"; swatch: "#72b88d"; ButtonGroup.group: paletteGroup }
                PaletteAction { key: "ember"; text: "Ember"; swatch: "#df9a72"; ButtonGroup.group: paletteGroup }
                PaletteAction { key: "iris"; text: "Iris"; swatch: "#ae91dd"; ButtonGroup.group: paletteGroup }
            }
        }
    }

    Shortcut {
        sequence: "Esc"
        enabled: win.compact && win.mobileConversation && !settings.opened && !nameSheet.opened
        onActivated: win.leaveConversation()
    }
}
