pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls

Button {
    id: quote
    required property var app
    property var message: null
    signal navigate()
    padding: 5
    implicitHeight: 25
    enabled: !!message
    hoverEnabled: true
    Accessible.name: message ? qsTr("Jump to quoted message: %1").arg(contentLabel.text)
                             : qsTr("Original message is not available")
    onClicked: navigate()
    background: Rectangle {
        color: quote.hovered ? quote.app.raised : quote.app.sidebar
        radius: 5
        border.color: quote.visualFocus ? quote.app.accent : quote.app.divider
    }
    contentItem: Label {
        id: contentLabel
        color: quote.app.accent
        font.pixelSize: 12
        textFormat: Text.PlainText
        elide: Text.ElideRight
        verticalAlignment: Text.AlignVCenter
        text: !quote.message ? qsTr("Original message unavailable")
            : quote.message.kind === "voice" || quote.message.kind === "room-voice" ? qsTr("↪ Voice message")
            : "↪ " + (quote.message.text || quote.message.name || quote.message.filename || qsTr("Attachment")).replace(/\s+/g, " ")
    }
}
