pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls

// Native Explorer/Finder drags arrive as URLs. The recipient and file are
// checked again at drop time, and this item never submits a message itself.
DropArea {
    id: target
    required property color accent
    required property color surface
    required property string hint
    required property var stageFiles
    property int maxFiles: 0

    function localFiles(event) {
        return event.hasUrls && event.urls.length > 0 && (!maxFiles || event.urls.length <= maxFiles)
            && Array.from(event.urls).every(url => String(url).toLowerCase().startsWith("file:///"))
    }
    onEntered: function(event) {
        event.accepted = localFiles(event) && !!(event.supportedActions & Qt.CopyAction)
    }
    onDropped: function(event) {
        const accepted = localFiles(event) && !!(event.supportedActions & Qt.CopyAction)
            && stageFiles(event.urls)
        if (accepted)
            event.accept(Qt.CopyAction)
        else
            event.accepted = false
    }

    Rectangle {
        anchors.fill: parent
        anchors.margins: 7
        visible: target.containsDrag
        color: "transparent"
        border.width: 2
        border.color: target.accent
        radius: 11
        Accessible.ignored: true

        Label {
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 76
            width: Math.min(290, parent.width - 22)
            padding: 10
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
            text: target.hint
            color: target.accent
            font.weight: Font.DemiBold
            background: Rectangle {
                radius: 9
                color: target.surface
                border.color: target.accent
            }
        }
    }
}
