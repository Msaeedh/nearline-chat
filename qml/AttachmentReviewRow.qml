pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic as Basic
import QtQuick.Layouts

RowLayout {
    id: row
    required property var app
    required property string name
    property string sizeLabel: ""
    height: 36
    spacing: 7

    Item {
        Layout.preferredWidth: 22
        Layout.preferredHeight: 24
        Rectangle {
            anchors.fill: parent
            anchors.margins: 2
            radius: 3
            color: row.app.raised
            border.color: row.app.accent
        }
        Basic.Label {
            anchors.centerIn: parent
            color: row.app.ink
            font.pixelSize: 8
            text: {
                const dot = row.name.lastIndexOf(".")
                return dot > 0 && row.name.length - dot < 6
                    ? row.name.slice(dot + 1).toUpperCase() : ""
            }
        }
    }
    Basic.Label {
        Layout.fillWidth: true
        color: row.app.ink
        text: row.sizeLabel.length ? row.name + " · " + row.sizeLabel : row.name
        textFormat: Text.PlainText
        elide: Text.ElideMiddle
        Accessible.name: text
    }
}
