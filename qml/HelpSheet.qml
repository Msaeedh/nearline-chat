pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Popup {
    id: help
    required property var appWindow
    property int selectedTopic: -1
    objectName: "helpAboutSheet"
    width: Math.min(560, appWindow.width - 22)
    height: Math.max(168, Math.min(640, appWindow.height - 24))
    padding: 16
    x: Math.round((appWindow.width - width) / 2)
    y: Math.round((appWindow.height - height) / 2)
    modal: true
    focus: true
    onClosed: selectedTopic = -1
    background: Rectangle { radius: 21; color: help.appWindow.sidebar; border.color: help.appWindow.divider }
    Overlay.modal: Rectangle { color: help.appWindow.dark ? "#aa060b08" : "#66334036" }

    readonly property var topics: [
        {title: qsTr("Getting started"), detail: qsTr("Pick a display name, then open Nearline on devices using the same trusted Wi-Fi. In Nearby, tap a person to message them. Guest Wi-Fi often blocks devices from seeing each other.")},
        {title: qsTr("How do I join a room?"), detail: qsTr("Open Rooms and choose Join / Create. Pick Join local room or Join Internet room. Open an invite link or paste it into the join form. Review the server and room, then confirm. You can also enter the server address, room ID and key manually.")},
        {title: qsTr("How do I create a room?"), detail: qsTr("Open Rooms → Join / Create. Under Local rooms, choose Host local room. Under Internet rooms, choose Create Internet room. Internet rooms need a compatible HTTPS relay with room creation enabled. If a device host goes offline, its rooms go offline too.")},
        {title: qsTr("How do I invite a friend?"), detail: qsTr("Open the room’s Invite action and send the private link or show its QR code. An invite contains the access key: share it only with people you want in the room.")},
        {title: qsTr("How do I send or unshare a file?"), detail: qsTr("On a computer, drop a file on a private conversation to attach it. Check the recipient and filename, then press Send. On a phone, use the attachment button. To stop offering a file in Shared Files, remove it from your list; this keeps the original file on your device. If a shared file has been moved or deleted, the person requesting it is notified and the stale entry is removed.")},
        {title: qsTr("Why choose Nearline?"), detail: qsTr("Nearby chat works without an account or a hosted server and shares with people on the same trusted Wi-Fi. Private room invites and voice calls help small groups connect. Nearline also has light and dark themes, palettes and accessibility-friendly text sizing. Nearby chat and file connections require encryption. A Room server can still read Room traffic. Nearline does not provide a public relay.")},
        {title: qsTr("Troubleshooting"), detail: qsTr("For Nearby, confirm both devices are on the same trusted network and that device isolation or a firewall is not blocking discovery. For an Internet room, check the invite and whether its host or relay is reachable. If your microphone is blocked, review Nearline’s microphone permission in your device settings.")}
    ]

    contentItem: ColumnLayout {
        LayoutMirroring.enabled: !!help.appWindow.rtl
        LayoutMirroring.childrenInherit: true
        spacing: 12
        RowLayout {
            Layout.fillWidth: true
            spacing: 10
            Image { source: "nearline-launcher.png"; fillMode: Image.PreserveAspectFit; Layout.preferredWidth: 40; Layout.preferredHeight: 40; Accessible.ignored: true }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2
                Label { text: qsTr("NEARLINE GUIDE"); font.letterSpacing: 1.4; font.pixelSize: 10; color: help.appWindow.accent; Layout.fillWidth: true }
                Label { text: qsTr("Help & About"); font.pixelSize: 22; font.weight: Font.DemiBold; color: help.appWindow.ink; Layout.fillWidth: true }
            }
            NLButton {
                text: qsTr("Done")
                objectName: "closeHelpAbout"
                base: help.appWindow.raised
                ink: help.appWindow.ink
                stroke: help.appWindow.divider
                focusColor: help.appWindow.accent
                onClicked: help.close()
            }
        }
        ScrollView {
            id: helpScroll
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentWidth: availableWidth
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
            ColumnLayout {
                width: Math.max(1, helpScroll.availableWidth - 6)
                spacing: 8
                Repeater {
                    model: help.topics
                    delegate: ColumnLayout {
                        id: topic
                        required property int index
                        required property var modelData
                        Layout.fillWidth: true
                        spacing: 0
                        NLButton {
                            text: topic.modelData.title
                            objectName: "helpTopic" + topic.index
                            Layout.fillWidth: true
                            base: help.selectedTopic === topic.index ? help.appWindow.tone : help.appWindow.raised
                            ink: help.appWindow.ink
                            stroke: help.selectedTopic === topic.index ? help.appWindow.accent : help.appWindow.divider
                            focusColor: help.appWindow.accent
                            Accessible.name: text
                            Accessible.description: help.selectedTopic === topic.index ? qsTr("Expanded") : qsTr("Collapsed")
                            onClicked: help.selectedTopic = help.selectedTopic === topic.index ? -1 : topic.index
                            contentItem: Label {
                                color: help.appWindow.ink
                                text: (help.selectedTopic === topic.index ? "−  " : "+  ") + topic.modelData.title
                                font.pixelSize: 14
                                font.weight: Font.DemiBold
                                verticalAlignment: Text.AlignVCenter
                                textFormat: Text.PlainText
                            }
                        }
                        Label {
                            visible: help.selectedTopic === topic.index
                            Layout.fillWidth: true
                            Layout.margins: 10
                            text: topic.modelData.detail
                            color: help.appWindow.hint
                            font.pixelSize: 13
                            wrapMode: Text.Wrap
                            textFormat: Text.PlainText
                        }
                    }
                }
                Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; Layout.topMargin: 8; color: help.appWindow.divider }
                Label {
                    text: qsTr("Nearline Chat") + (Qt.application.version ? " · v" + Qt.application.version : "") + "\n" + qsTr("Created by Saeed Nazerian")
                          + "\n" + qsTr("Contact: %1").arg("\u2066sdzhr8394@gmail.com\u2069")
                    Layout.fillWidth: true
                    color: help.appWindow.ink
                    font.pixelSize: 13
                    lineHeight: 1.3
                    wrapMode: Text.Wrap
                }
                Label {
                    Layout.fillWidth: true
                    color: help.appWindow.accent
                    text: '<a href="https://github.com/Msaeedh/nearline-chat" style="color:' + help.appWindow.accent + '">' + qsTr("Open the Nearline project") + '</a>'
                    textFormat: Text.RichText
                    font.pixelSize: 13
                    onLinkActivated: link => Qt.openUrlExternally(link)
                }
            }
        }
    }
}
