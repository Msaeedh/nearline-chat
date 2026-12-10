pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Popup {
    id: admin
    required property var app
    required property var relay
    property string roomName: ""
    property url roomAddress
    property string roomTitle: ""
    property string feedback: ""
    property string generatedInvite: ""
    property string confirmMember: ""
    property string confirmName: ""
    parent: Overlay.overlay
    anchors.centerIn: Overlay.overlay
    width: Math.min(570, parent ? Math.max(220, parent.width - 22) : 570)
    height: Math.min(650, parent ? Math.max(150, parent.height - 26) : 650)
    modal: true
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    background: Rectangle { radius: 14; color: admin.app.sidebar; border.color: admin.app.divider }
    onClosed: { feedback = ""; generatedInvite = ""; confirmMember = ""; confirmName = "" }
    onRoomNameChanged: if (visible) close()
    readonly property bool ready: relay && relay.state === "online" && !relay.roomAdminBusy
    function request(action, fields) {
        if (!relay.roomAdmin(action, fields)) feedback = qsTr("Could not request the Room change.")
        else feedback = qsTr("Waiting for the Room server…")
    }
    Connections {
        target: admin.relay
        function onRoomAdminFinished(ok, token) {
            if (!admin.opened) return
            admin.feedback = ok ? qsTr("Room updated.") : qsTr("The Room server refused this change.")
            if (ok && token) admin.generatedInvite = invites.makeInvite(admin.roomAddress, admin.roomName, token, admin.roomTitle)
        }
    }
    component Action: NLButton {
        base: admin.app.raised; ink: admin.app.ink; stroke: admin.app.divider; focusColor: admin.app.accent
        implicitHeight: 34
    }
    component Caption: Label {
        color: admin.app.ink
        wrapMode: Text.Wrap
        textFormat: Text.PlainText
    }
    contentItem: ColumnLayout {
        spacing: 8
        RowLayout {
            Layout.fillWidth: true
            Caption { Layout.fillWidth: true; text: qsTr("Room administration"); font.bold: true; font.pixelSize: 17 }
            Action { text: qsTr("Done"); onClicked: admin.close() }
        }
        Caption { Layout.fillWidth: true; visible: !!text; text: admin.feedback; color: admin.app.hint }
        ScrollView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
            ColumnLayout {
                width: parent ? parent.width : 300
                spacing: 8
                Caption {
                    visible: admin.relay.roomOwner
                    Layout.fillWidth: true
                    text: qsTr("Create an expiring invite. Revoking or expiring an invite stops new joins; it does not remove existing members.")
                }
                RowLayout {
                    visible: admin.relay.roomOwner
                    Layout.fillWidth: true
                    NLComboBox {
                        theme: admin.app
                        id: duration
                        Accessible.name: qsTr("Invite lifetime")
                        Layout.fillWidth: true
                        model: [qsTr("10 minutes"), qsTr("1 hour"), qsTr("24 hours")]
                    }
                    CheckBox { id: once; text: qsTr("Single use"); checked: true }
                }
                Action {
                    visible: admin.relay.roomOwner
                    enabled: admin.ready
                    Layout.fillWidth: true
                    text: qsTr("Create managed invite")
                    onClicked: { admin.generatedInvite = ""; admin.request("invite", {minutes: [10, 60, 1440][duration.currentIndex], once: once.checked}) }
                }
                TextField {
                    visible: !!admin.generatedInvite
                    Layout.fillWidth: true
                    readOnly: true
                    selectByMouse: true
                    color: admin.app.ink
                    text: admin.generatedInvite
                    Accessible.name: qsTr("Managed invite link")
                }
                Action {
                    visible: !!admin.generatedInvite
                    Layout.fillWidth: true
                    text: qsTr("Copy managed invite")
                    onClicked: { notices.copyText(admin.generatedInvite); admin.feedback = qsTr("Private invite link copied.") }
                }
                Repeater {
                    model: admin.relay.managedInvites || []
                    RowLayout {
                        id: inviteEntry
                        required property var modelData
                        Layout.fillWidth: true
                        Caption {
                            Layout.fillWidth: true
                            text: (inviteEntry.modelData.once ? qsTr("Single use") : qsTr("Reusable"))
                                + (inviteEntry.modelData.used ? " · " + qsTr("Used") : " · " + qsTr("%1 min left").arg(Math.ceil(inviteEntry.modelData.remaining / 60)))
                                + " · " + String(inviteEntry.modelData.id).slice(0, 8)
                        }
                        Action {
                            text: qsTr("Revoke invite")
                            enabled: admin.ready
                            onClicked: { admin.generatedInvite = ""; admin.request("revoke", {invite: inviteEntry.modelData.id}) }
                        }
                    }
                }
                Caption {
                    Layout.fillWidth: true
                    text: qsTr("Room members")
                    font.bold: true
                }
                Repeater {
                    model: (admin.relay.peers || []).filter(peer => peer.roomMember)
                    ColumnLayout {
                        id: member
                        required property var modelData
                        Layout.fillWidth: true
                        Caption {
                            Layout.fillWidth: true
                            text: member.modelData.name + (member.modelData.roomCreator ? " · " + qsTr("Creator")
                                : member.modelData.roomModerator ? " · " + qsTr("Moderator") : "")
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            Action {
                                visible: admin.relay.roomOwner && !member.modelData.roomCreator
                                enabled: admin.ready
                                text: member.modelData.roomModerator ? qsTr("Remove moderator") : qsTr("Make moderator")
                                onClicked: admin.request(member.modelData.roomModerator ? "demote" : "grant", {member: member.modelData.id})
                            }
                            Action {
                                visible: !member.modelData.roomCreator && (admin.relay.roomOwner || !member.modelData.roomModerator)
                                enabled: admin.ready
                                text: qsTr("Remove member")
                                onClicked: { admin.confirmMember = member.modelData.id; admin.confirmName = member.modelData.name }
                            }
                        }
                    }
                }
            }
        }
        RowLayout {
            visible: !!admin.confirmMember
            Layout.fillWidth: true
            Caption { Layout.fillWidth: true; text: qsTr("Remove %1 from this Room?").arg(admin.confirmName) }
            Action {
                text: qsTr("Remove")
                enabled: admin.ready
                onClicked: { const member = admin.confirmMember; admin.confirmMember = ""; admin.request("kick", {member: member}) }
            }
            Action { text: qsTr("Cancel"); onClicked: admin.confirmMember = "" }
        }
    }
}
