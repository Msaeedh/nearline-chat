pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id: view
    required property var app
    required property var link
    readonly property var snapshot: link.snapshot
    readonly property bool pageValid: !!snapshot && snapshot.pages > 0
    readonly property bool busy: pageValid && snapshot.busy
    spacing: 10

    Label {
        Layout.fillWidth: true
        text: qsTr("Presentation remote · PDF preview")
        font.bold: true
        color: view.app.ink
    }
    Label {
        Layout.fillWidth: true
        text: view.link.connected
            ? (view.pageValid ? (view.snapshot.live ? qsTr("Live on the selected PC display") : qsTr("Audience display covered"))
                            : qsTr("Open a PDF on the linked PC to preview it here."))
            : view.link.message || qsTr("Enable this phone on the presentation panel on your PC.")
        wrapMode: Text.Wrap
        color: view.app.hint
    }
    Label {
        Layout.fillWidth: true
        visible: view.pageValid
        text: view.pageValid ? qsTr("%1 · %2 of %3").arg(view.snapshot.title).arg(view.snapshot.page + 1).arg(view.snapshot.pages) : ""
        textFormat: Text.PlainText
        elide: Text.ElideRight
        color: view.app.ink
    }
    Image {
        visible: view.pageValid
        Layout.fillWidth: true
        Layout.preferredHeight: visible ? 210 : 0
        source: view.pageValid ? view.snapshot.preview || "" : ""
        fillMode: Image.PreserveAspectFit
        sourceSize.width: 640
        sourceSize.height: 480
        cache: false
    }
    Label {
        visible: text.length > 0
        Layout.fillWidth: true
        text: view.snapshot.message || ""
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
        color: view.app.hint
    }
    RowLayout {
        Layout.fillWidth: true
        visible: view.pageValid
        Button {
            text: qsTr("Previous")
            enabled: !view.busy && view.snapshot.page > 0
            onClicked: view.link.control(view.snapshot.live ? "jump" : "preview", view.snapshot.page - 1)
        }
        Button {
            text: qsTr("Next")
            enabled: !view.busy && view.snapshot.page + 1 < view.snapshot.pages
            onClicked: view.link.control(view.snapshot.live ? "jump" : "preview", view.snapshot.page + 1)
        }
        SpinBox {
            id: pagePicker
            Layout.fillWidth: true
            from: 1
            to: Math.max(1, view.snapshot.pages || 1)
            editable: true
            Accessible.name: qsTr("Page number")
        }
        Button {
            text: qsTr("Go")
            enabled: !view.busy
            onClicked: view.link.control(view.snapshot.live ? "jump" : "preview", pagePicker.value - 1)
        }
    }
    NLComboBox {
        id: coverStyle
        Layout.fillWidth: true
        visible: view.pageValid
        theme: view.app
        Accessible.name: qsTr("Audience cover")
        model: [qsTr("Black cover"), qsTr("White cover"), qsTr("Neutral cover")]
    }
    RowLayout {
        Layout.fillWidth: true
        visible: view.pageValid
        Button {
            text: view.snapshot.live ? qsTr("Pause") : view.snapshot.paused ? qsTr("Resume") : qsTr("Present")
            enabled: !view.busy || !!view.snapshot.live
            onClicked: view.link.control(view.snapshot.live ? "pause" : view.snapshot.paused ? "resume" : "start", coverStyle.currentIndex)
        }
        Button {
            text: qsTr("End and keep covered")
            onClicked: view.link.control("end", coverStyle.currentIndex)
        }
    }
}
