pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Popup {
    id: devicePanel
    required property var app
    required property var bridge
    parent: Overlay.overlay
    anchors.centerIn: Overlay.overlay
    width: Math.min(parent.width - 18, 660)
    height: Math.min(parent.height - 18, 620)
    modal: true
    focus: true
    padding: 12
    closePolicy: Popup.NoAutoClose
    background: Rectangle { radius: 12; color: devicePanel.app.sidebar; border.color: devicePanel.app.divider }
    onClosed: {
        remoteText.clear()
        bridge.disable()
    }

    contentItem: ColumnLayout {
        spacing: 9
        RowLayout {
            Layout.fillWidth: true
            Label {
                Layout.fillWidth: true
                text: qsTr("Device Connections")
                color: devicePanel.app.ink
                font.bold: true
                font.pixelSize: 18
            }
            NLButton {
                text: qsTr("Close")
                base: devicePanel.app.raised; ink: devicePanel.app.ink
                stroke: devicePanel.app.divider; focusColor: devicePanel.app.accent
                onClicked: devicePanel.close()
            }
        }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: devicePanel.bridge.message || qsTr("Use linked devices on the same local network. The other device must approve each session.")
            color: devicePanel.app.hint
        }
        ColumnLayout {
            Layout.fillWidth: true
            visible: devicePanel.bridge.state === "idle"
            NLButton {
                text: devicePanel.bridge.listening ? qsTr("Stop accepting requests") : qsTr("Accept linked-device requests")
                base: devicePanel.app.raised; ink: devicePanel.app.ink
                stroke: devicePanel.app.divider; focusColor: devicePanel.app.accent
                onClicked: {
                    if (devicePanel.bridge.listening) devicePanel.bridge.disable()
                    else devicePanel.bridge.enableIncoming()
                }
            }
            NLButton {
                visible: Qt.platform.os === "android"
                text: qsTr("Open Android input permission settings")
                base: devicePanel.app.raised; ink: devicePanel.app.ink
                stroke: devicePanel.app.divider; focusColor: devicePanel.app.accent
                onClicked: devicePanel.bridge.openAndroidInputSettings()
            }
        }

        ListView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: devicePanel.bridge.state === "idle"
            clip: true
            spacing: 6
            model: devicePanel.bridge.devices
            delegate: Rectangle {
                id: connectionRow
                required property var modelData
                width: ListView.view.width
                implicitHeight: deviceRow.implicitHeight + 16
                radius: 8
                color: devicePanel.app.raised
                border.color: devicePanel.app.divider
                ColumnLayout {
                    id: deviceRow
                    anchors.fill: parent
                    anchors.margins: 8
                    Label {
                        Layout.fillWidth: true
                        text: connectionRow.modelData.device_name
                        color: devicePanel.app.ink
                        elide: Text.ElideRight
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        NLButton {
                            text: qsTr("View")
                            enabled: connectionRow.modelData.localSessionAvailable
                            base: devicePanel.app.raised; ink: devicePanel.app.ink
                            stroke: devicePanel.app.divider; focusColor: devicePanel.app.accent
                            onClicked: devicePanel.bridge.startViewing(connectionRow.modelData.device_id, false)
                        }
                        NLButton {
                            text: qsTr("Request control")
                            visible: connectionRow.modelData.device_type === "pc" || connectionRow.modelData.device_type === "phone"
                            enabled: connectionRow.modelData.localSessionAvailable
                            base: devicePanel.app.raised; ink: devicePanel.app.ink
                            stroke: devicePanel.app.divider; focusColor: devicePanel.app.accent
                            onClicked: devicePanel.bridge.startViewing(connectionRow.modelData.device_id, true)
                        }
                        NLButton {
                            text: qsTr("Touchpad")
                            visible: Qt.platform.os === "android" && connectionRow.modelData.device_type === "pc"
                            enabled: connectionRow.modelData.localSessionAvailable
                            base: devicePanel.app.raised; ink: devicePanel.app.ink
                            stroke: devicePanel.app.divider; focusColor: devicePanel.app.accent
                            onClicked: devicePanel.bridge.startTouchpad(connectionRow.modelData.device_id)
                        }
                    }
                }
            }
        }

        RowLayout {
            visible: devicePanel.bridge.state === "offer"
            NLButton {
                visible: !devicePanel.bridge.requestedPointer
                text: qsTr("Share screen only")
                base: devicePanel.app.raised; ink: devicePanel.app.ink
                stroke: devicePanel.app.divider; focusColor: devicePanel.app.accent
                onClicked: devicePanel.bridge.approve(false)
            }
            NLButton {
                text: qsTr("Allow touchpad")
                visible: Qt.platform.os === "windows" && devicePanel.bridge.requestedPointer
                base: devicePanel.app.raised; ink: devicePanel.app.ink
                stroke: devicePanel.app.divider; focusColor: devicePanel.app.accent
                onClicked: devicePanel.bridge.approve(true)
            }
            NLButton {
                text: qsTr("Allow requested input")
                visible: devicePanel.bridge.requestedControl
                      && (Qt.platform.os === "windows" || (Qt.platform.os === "android" && devicePanel.bridge.androidInputEnabled))
                base: devicePanel.app.raised; ink: devicePanel.app.ink
                stroke: devicePanel.app.divider; focusColor: devicePanel.app.accent
                onClicked: devicePanel.bridge.approve(true)
            }
        }

        NLButton {
            visible: devicePanel.bridge.state === "androidInputApproval"
            text: qsTr("Choose app and approve taps")
            base: devicePanel.app.raised; ink: devicePanel.app.ink
            stroke: devicePanel.app.divider; focusColor: devicePanel.app.accent
            onClicked: devicePanel.bridge.chooseAndroidInputApp()
        }
        Label {
            visible: devicePanel.bridge.controlling && devicePanel.bridge.androidTarget
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: qsTr("Android input is limited to taps in the locally approved app. Keyboard and system controls are unavailable.")
            color: devicePanel.app.hint
        }

        Loader {
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: active
            active: devicePanel.bridge.state === "touchpad"
            sourceComponent: PhoneTouchpad { app: devicePanel.app; bridge: devicePanel.bridge }
        }

        Image {
            id: remoteImage
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: devicePanel.bridge.state === "viewing"
            fillMode: Image.PreserveAspectFit
            source: devicePanel.bridge.imageUrl
            cache: false
            asynchronous: true
            focus: devicePanel.bridge.controlling
            Keys.onPressed: function(event) {
                if (!devicePanel.bridge.controlling) return
                const keys = [Qt.Key_Backspace, Qt.Key_Tab, Qt.Key_Return, Qt.Key_Escape,
                              Qt.Key_Delete, Qt.Key_Left, Qt.Key_Right, Qt.Key_Up, Qt.Key_Down,
                              Qt.Key_Home, Qt.Key_End, Qt.Key_PageUp, Qt.Key_PageDown]
                if (event.key === Qt.Key_Escape) {
                    devicePanel.bridge.stop()
                    event.accepted = true
                    return
                }
                const index = keys.indexOf(event.key)
                if (index >= 0) event.accepted = devicePanel.bridge.key(index)
            }
            TapHandler {
                enabled: devicePanel.bridge.controlling && remoteImage.status === Image.Ready
                onTapped: function(point) {
                    const x = (point.position.x - (remoteImage.width - remoteImage.paintedWidth) / 2)
                        / remoteImage.paintedWidth
                    const y = (point.position.y - (remoteImage.height - remoteImage.paintedHeight) / 2)
                        / remoteImage.paintedHeight
                    if (devicePanel.bridge.tap(x, y)) remoteImage.forceActiveFocus()
                }
            }
        }
        RowLayout {
            visible: devicePanel.bridge.controlling && !devicePanel.bridge.androidTarget
            Layout.fillWidth: true
            TextField {
                id: remoteText
                Layout.fillWidth: true
                visible: devicePanel.bridge.controlling
                placeholderText: qsTr("Type on the other device")
                maximumLength: 160
                color: devicePanel.app.ink
                onAccepted: {
                    if (devicePanel.bridge.typeText(text)) clear()
                }
            }
            NLButton {
                text: qsTr("Type")
                base: devicePanel.app.raised; ink: devicePanel.app.ink
                stroke: devicePanel.app.divider; focusColor: devicePanel.app.accent
                onClicked: { if (devicePanel.bridge.typeText(remoteText.text)) remoteText.clear() }
            }
        }
        NLButton {
            visible: devicePanel.bridge.state !== "idle"
            text: qsTr("Stop device session")
            base: devicePanel.app.raised; ink: devicePanel.app.ink
            stroke: devicePanel.app.divider; focusColor: devicePanel.app.accent
            onClicked: { remoteText.clear(); devicePanel.bridge.stop() }
        }
    }
}
