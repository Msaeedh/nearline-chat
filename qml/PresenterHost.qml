pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs

ColumnLayout {
    id: view
    required property var app
    required property var host
    property var link: null
    property string phoneId: ""
    spacing: 9

    component PresenterAction: NLButton {
        base: view.app.raised
        ink: view.app.ink
        stroke: view.app.divider
        focusColor: view.app.accent
        Layout.fillWidth: true
        Layout.minimumWidth: 0
    }

    FileDialog {
        id: filePicker
        title: qsTr("Choose a local PDF")
        fileMode: FileDialog.OpenFile
        nameFilters: [qsTr("PDF presentations (*.pdf)")]
        onAccepted: view.host.stage(selectedFile)
    }

    Label {
        Layout.fillWidth: true
        text: qsTr("Presentation · Windows PDF preview")
        font.bold: true
        color: view.app.ink
    }
    Label {
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        text: !view.host.opened && !view.host.outputs.length
            ? qsTr("Connect a separate display and choose Extend in Windows first.")
            : qsTr("Keep these controls on your main display. Only the presentation output appears on the selected display.")
        color: view.app.hint
    }
    NLComboBox {
        id: audienceDisplay
        objectName: "presenterAudienceDisplay"
        Layout.fillWidth: true
        visible: !view.host.opened && count > 0
        theme: view.app
        model: view.host.outputs
        textRole: "label"
        valueRole: "token"
        Accessible.name: qsTr("Presentation display")
    }
    NLComboBox {
        id: coverStyle
        objectName: "presenterCoverStyle"
        Layout.fillWidth: true
        theme: view.app
        Accessible.name: qsTr("Audience cover")
        model: [qsTr("Black cover"), qsTr("White cover"), qsTr("Neutral cover")]
    }
    PresenterAction {
        objectName: "presenterOpenOutput"
        visible: !view.host.opened && audienceDisplay.count > 0
        text: qsTr("Cover audience display")
        onClicked: view.host.openOutput(audienceDisplay.currentValue, coverStyle.currentIndex)
    }
    PresenterAction {
        objectName: "presenterArmPhone"
        visible: !!view.link && (view.phoneId.length > 0 || view.link.armedDevice.length > 0)
        text: !!view.link && view.link.armedDevice.length > 0 ? qsTr("Turn off phone control") : qsTr("Enable selected phone for this presentation")
        onClicked: view.link.armedDevice.length ? view.link.disarm() : view.link.arm(view.phoneId)
    }
    Label {
        Layout.fillWidth: true
        visible: !!view.link && view.link.armedDevice.length > 0 && !view.host.ready
        text: qsTr("Phone enabled. Cover the extended display to let it connect.")
        color: view.app.hint
        wrapMode: Text.Wrap
    }
    PresenterAction {
        objectName: "presenterChoosePdf"
        visible: view.host.opened && !view.host.live
        enabled: view.host.ready && !view.host.busy
        text: qsTr("Choose PDF on this PC")
        onClicked: filePicker.open()
    }
    Label {
        Layout.fillWidth: true
        visible: !!view.host && !!view.host.status
        text: view.host.status
        color: view.app.hint
        wrapMode: Text.Wrap
    }
    Label {
        Layout.fillWidth: true
        visible: view.host.pageCount > 0
        color: view.app.ink
        textFormat: Text.PlainText
        text: qsTr("%1 · %2 of %3").arg(view.host.title).arg(view.host.page + 1).arg(view.host.pageCount)
        elide: Text.ElideRight
    }
    Image {
        visible: view.host.pageCount > 0
        Layout.fillWidth: true
        Layout.preferredHeight: visible ? 210 : 0
        source: view.host.preview
        fillMode: Image.PreserveAspectFit
        cache: false
    }
    RowLayout {
        Layout.fillWidth: true
        visible: view.host.pageCount > 0
        PresenterAction {
            text: qsTr("Previous")
            enabled: !view.host.busy && view.host.page > 0
            onClicked: view.host.live ? view.host.jump(view.host.page - 1) : view.host.previewPage(view.host.page - 1)
        }
        PresenterAction {
            text: qsTr("Next")
            enabled: !view.host.busy && view.host.page + 1 < view.host.pageCount
            onClicked: view.host.live ? view.host.jump(view.host.page + 1) : view.host.previewPage(view.host.page + 1)
        }
        PresenterAction {
            text: view.host.live ? qsTr("Pause") : view.host.paused ? qsTr("Resume") : qsTr("Present")
            enabled: !view.host.busy || view.host.live
            onClicked: view.host.live ? view.host.pause(coverStyle.currentIndex)
                : view.host.paused ? view.host.resume() : view.host.start()
        }
    }
    RowLayout {
        Layout.fillWidth: true
        visible: view.host.opened
        PresenterAction {
            visible: view.host.pageCount > 0
            text: qsTr("End and keep covered")
            onClicked: view.host.endCovered(coverStyle.currentIndex)
        }
        PresenterAction {
            text: qsTr("Return display to Windows")
            onClicked: view.host.closeOutput()
        }
    }
}
