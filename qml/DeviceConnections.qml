pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic as Basic
import QtQuick.Layouts
import QtQuick.Dialogs

Popup {
    id: devicePanel
    objectName: "deviceConnectionsPanel"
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
    onOpened: bridge.watchLockStatus(true)
    onClosed: {
        bridge.watchLockStatus(false)
        remoteText.clear()
        bridge.stop()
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
            text: devicePanel.bridge.message || qsTr("Pair devices in My Devices. Once paired, select a nearby device here to request an action. Every action still needs approval on that device.")
            color: devicePanel.app.hint
        }
        ColumnLayout {
            Layout.fillWidth: true
            visible: devicePanel.bridge.state === "idle"
            NLButton {
                visible: Qt.platform.os === "android"
                text: qsTr("Open Android accessibility settings")
                base: devicePanel.app.raised; ink: devicePanel.app.ink
                stroke: devicePanel.app.divider; focusColor: devicePanel.app.accent
                onClicked: devicePanel.bridge.openAndroidInputSettings()
            }
            NLButton {
                visible: Qt.platform.os === "android"
                text: devicePanel.bridge.androidLockAllowed ? qsTr("Disable Android lock permission")
                                                         : qsTr("Enable Android lock permission")
                base: devicePanel.app.raised; ink: devicePanel.app.ink
                stroke: devicePanel.app.divider; focusColor: devicePanel.app.accent
                onClicked: devicePanel.bridge.setAndroidLockPermission(!devicePanel.bridge.androidLockAllowed)
            }
        }

        Basic.CheckBox {
            id: clipboardToggle
            objectName: "linkedClipboardToggle"
            Layout.fillWidth: true
            Layout.minimumHeight: 44
            spacing: 9
            visible: devicePanel.bridge.state === "idle" || devicePanel.bridge.state === "offer"
            text: qsTr("Sync text clipboard during approved PC control")
            checked: devicePanel.bridge.clipboardEnabled
            palette.text: devicePanel.app.ink
            palette.windowText: devicePanel.app.ink
            palette.highlight: devicePanel.app.accent
            palette.highlightedText: devicePanel.app.accentInk
            indicator: Rectangle {
                implicitWidth: 22
                implicitHeight: 22
                x: clipboardToggle.mirrored ? clipboardToggle.width - width - clipboardToggle.rightPadding
                                             : clipboardToggle.leftPadding
                y: (clipboardToggle.height - height) / 2
                radius: 5
                color: clipboardToggle.checked ? (clipboardToggle.down ? Qt.darker(devicePanel.app.accent, 1.15)
                                                                      : devicePanel.app.accent) : devicePanel.app.raised
                border.width: clipboardToggle.visualFocus ? 2 : 1
                border.color: clipboardToggle.visualFocus || clipboardToggle.checked
                    ? devicePanel.app.accent : devicePanel.app.hint
                opacity: clipboardToggle.enabled ? 1 : 0.6
                Text {
                    anchors.centerIn: parent
                    visible: clipboardToggle.checked
                    text: "✓"
                    color: devicePanel.app.accentInk
                    font.pixelSize: 16
                    font.bold: true
                }
            }
            contentItem: Label {
                objectName: "linkedClipboardLabel"
                text: clipboardToggle.text
                font: clipboardToggle.font
                color: clipboardToggle.enabled ? devicePanel.app.ink : devicePanel.app.hint
                wrapMode: Text.WordWrap
                verticalAlignment: Text.AlignVCenter
                leftPadding: clipboardToggle.mirrored ? 0 : clipboardToggle.indicator.width + clipboardToggle.spacing
                rightPadding: clipboardToggle.mirrored ? clipboardToggle.indicator.width + clipboardToggle.spacing : 0
            }
            onToggled: devicePanel.bridge.clipboardEnabled = checked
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
                    Label {
                        Layout.fillWidth: true
                        text: !connectionRow.modelData.localSessionAvailable ? qsTr("Not reachable · Lock status unknown")
                            : connectionRow.modelData.lockState === 1 ? qsTr("Locked")
                            : connectionRow.modelData.lockState === 2 ? qsTr("Unlocked")
                            : qsTr("Lock status unknown")
                        color: devicePanel.app.hint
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
                            text: qsTr("Use phone as mouse")
                            visible: Qt.platform.os === "android" && connectionRow.modelData.device_type === "pc"
                            enabled: connectionRow.modelData.localSessionAvailable
                            base: devicePanel.app.raised; ink: devicePanel.app.ink
                            stroke: devicePanel.app.divider; focusColor: devicePanel.app.accent
                            onClicked: devicePanel.bridge.startTouchpad(connectionRow.modelData.device_id)
                        }
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        visible: connectionRow.modelData.device_type === "pc"
                        NLButton {
                            text: connectionRow.modelData.wakeConfigured ? qsTr("Wake PC") : qsTr("Set up Wake-on-LAN")
                            enabled: connectionRow.modelData.wakeConfigured || connectionRow.modelData.localSessionAvailable
                            base: devicePanel.app.raised; ink: devicePanel.app.ink
                            stroke: devicePanel.app.divider; focusColor: devicePanel.app.accent
                            onClicked: {
                                if (connectionRow.modelData.wakeConfigured)
                                    devicePanel.bridge.wakePc(connectionRow.modelData.device_id)
                                else devicePanel.bridge.configureWake(connectionRow.modelData.device_id)
                            }
                        }
                        NLButton {
                            visible: connectionRow.modelData.wakeConfigured
                            text: qsTr("Forget wake setup")
                            base: devicePanel.app.raised; ink: devicePanel.app.ink
                            stroke: devicePanel.app.divider; focusColor: devicePanel.app.accent
                            onClicked: devicePanel.bridge.forgetWake(connectionRow.modelData.device_id)
                        }
                    }
                    NLButton {
                        text: qsTr("View extended display")
                        visible: Qt.platform.os === "android" && connectionRow.modelData.device_type === "pc"
                        enabled: connectionRow.modelData.localSessionAvailable
                        base: devicePanel.app.raised; ink: devicePanel.app.ink
                        stroke: devicePanel.app.divider; focusColor: devicePanel.app.accent
                        onClicked: devicePanel.bridge.requestExtendedDisplay(connectionRow.modelData.device_id)
                    }
                    NLButton {
                        text: qsTr("Browse approved folder")
                        enabled: connectionRow.modelData.localSessionAvailable
                        base: devicePanel.app.raised; ink: devicePanel.app.ink
                        stroke: devicePanel.app.divider; focusColor: devicePanel.app.accent
                        onClicked: devicePanel.bridge.requestStorage(connectionRow.modelData.device_id)
                    }
                    NLButton {
                        text: qsTr("Listen to playback audio")
                        enabled: connectionRow.modelData.localSessionAvailable
                        base: devicePanel.app.raised; ink: devicePanel.app.ink
                        stroke: devicePanel.app.divider; focusColor: devicePanel.app.accent
                        onClicked: devicePanel.bridge.requestAudio(connectionRow.modelData.device_id)
                    }
                    NLButton {
                        text: connectionRow.modelData.device_type === "phone" ? qsTr("Request phone lock") : qsTr("Request PC lock")
                        visible: connectionRow.modelData.device_type === "pc" || connectionRow.modelData.canRequestPhoneLock === true
                        enabled: connectionRow.modelData.localSessionAvailable
                        base: devicePanel.app.raised; ink: devicePanel.app.ink
                        stroke: devicePanel.app.divider; focusColor: devicePanel.app.accent
                        onClicked: devicePanel.bridge.requestLock(connectionRow.modelData.device_id)
                    }
                }
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            visible: devicePanel.bridge.state === "offer" && devicePanel.bridge.requestedExtendedDisplay
            Basic.ComboBox {
                id: extendedDisplayPicker
                Layout.fillWidth: true
                model: devicePanel.bridge.extendedDisplays
                textRole: "label"
                valueRole: "token"
                Accessible.name: qsTr("Extended display to share")
                palette.text: devicePanel.app.ink
                palette.buttonText: devicePanel.app.ink
                palette.base: devicePanel.app.sidebar
                palette.button: devicePanel.app.raised
                palette.highlight: devicePanel.app.accent
                palette.highlightedText: devicePanel.app.accentInk
            }
            NLButton {
                text: qsTr("Share this display only")
                enabled: extendedDisplayPicker.currentIndex >= 0
                base: devicePanel.app.raised; ink: devicePanel.app.ink
                stroke: devicePanel.app.divider; focusColor: devicePanel.app.accent
                onClicked: devicePanel.bridge.approveExtendedDisplay(extendedDisplayPicker.currentValue)
            }
        }

        RowLayout {
            visible: devicePanel.bridge.state === "offer"
            NLButton {
                visible: !devicePanel.bridge.requestedExtendedDisplay && !devicePanel.bridge.requestedPointer && !devicePanel.bridge.requestedLock && !devicePanel.bridge.requestedWakeSetup && !devicePanel.bridge.requestedAudio && !devicePanel.bridge.requestedStorage
                text: qsTr("Share screen only")
                base: devicePanel.app.raised; ink: devicePanel.app.ink
                stroke: devicePanel.app.divider; focusColor: devicePanel.app.accent
                onClicked: devicePanel.bridge.approve(false)
            }
            NLButton {
                text: qsTr("Choose folder and allow read/write")
                visible: devicePanel.bridge.requestedStorage
                base: devicePanel.app.raised; ink: devicePanel.app.ink
                stroke: devicePanel.app.divider; focusColor: devicePanel.app.accent
                onClicked: {
                    devicePanel.bridge.approve(true)
                    if (devicePanel.bridge.state === "chooseStorageFolder") storageFolder.open()
                }
            }
            NLButton {
                text: qsTr("Share playback audio")
                visible: devicePanel.bridge.requestedAudio
                base: devicePanel.app.raised; ink: devicePanel.app.ink
                stroke: devicePanel.app.divider; focusColor: devicePanel.app.accent
                onClicked: devicePanel.bridge.approve(true)
            }
            NLButton {
                text: qsTr("Allow Wake-on-LAN setup")
                visible: Qt.platform.os === "windows" && devicePanel.bridge.requestedWakeSetup
                base: devicePanel.app.raised; ink: devicePanel.app.ink
                stroke: devicePanel.app.divider; focusColor: devicePanel.app.accent
                onClicked: devicePanel.bridge.approve(true)
            }
            NLButton {
                text: Qt.platform.os === "android" ? qsTr("Lock this phone now") : qsTr("Lock this PC now")
                visible: (Qt.platform.os === "windows" || Qt.platform.os === "android") && devicePanel.bridge.requestedLock
                base: devicePanel.app.raised; ink: devicePanel.app.ink
                stroke: devicePanel.app.divider; focusColor: devicePanel.app.accent
                onClicked: devicePanel.bridge.approve(true)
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
            text: qsTr("Review phone control request")
            base: devicePanel.app.raised; ink: devicePanel.app.ink
            stroke: devicePanel.app.divider; focusColor: devicePanel.app.accent
            onClicked: devicePanel.bridge.chooseAndroidInputApp()
        }
        Label {
            visible: devicePanel.bridge.controlling && devicePanel.bridge.androidTarget
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: qsTr("Tap or drag across the screen. Android can block input on protected screens or in unsupported text fields.")
            color: devicePanel.app.hint
        }

        LinkedStorageBrowser {
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: devicePanel.bridge.state === "storageBrowsing"
            app: devicePanel.app
            bridge: devicePanel.bridge
        }
        FolderDialog {
            id: storageFolder
            title: qsTr("Choose a private subfolder to share for this session")
            onAccepted: devicePanel.bridge.approveStorageFolder(selectedFolder)
            onRejected: devicePanel.bridge.stop()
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
            objectName: "linkedRemoteImage"
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: devicePanel.bridge.state === "viewing"
            fillMode: Image.PreserveAspectFit
            source: devicePanel.bridge.imageUrl
            cache: false
            asynchronous: true
            retainWhileLoading: true
            focus: devicePanel.bridge.controlling
            function normalized(point) {
                if (paintedWidth <= 0 || paintedHeight <= 0) return Qt.point(-1, -1)
                return Qt.point((point.x - (width - paintedWidth) / 2) / paintedWidth,
                                (point.y - (height - paintedHeight) / 2) / paintedHeight)
            }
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
                enabled: devicePanel.bridge.controlling && remoteImage.paintedWidth > 0
                onTapped: function(point) {
                    const position = remoteImage.normalized(point.position)
                    if (devicePanel.bridge.tap(position.x, position.y)) remoteImage.forceActiveFocus()
                }
            }
            DragHandler {
                id: remoteSwipe
                target: null
                enabled: devicePanel.bridge.controlling && devicePanel.bridge.androidTarget
                         && remoteImage.paintedWidth > 0
                property point swipeStart
                property point swipeEnd
                onActiveChanged: {
                    if (active) {
                        swipeStart = remoteImage.normalized(centroid.pressPosition)
                        swipeEnd = remoteImage.normalized(centroid.position)
                    }
                }
                onTranslationChanged: {
                    if (active) swipeEnd = remoteImage.normalized(centroid.position)
                }
                onGrabChanged: function(transition) {
                    if (transition === PointerDevice.UngrabExclusive && enabled)
                        devicePanel.bridge.androidSwipe(swipeStart.x, swipeStart.y, swipeEnd.x, swipeEnd.y)
                }
            }
        }
        RowLayout {
            visible: devicePanel.bridge.controlling && devicePanel.bridge.androidTarget
            NLButton {
                text: qsTr("Back")
                base: devicePanel.app.raised; ink: devicePanel.app.ink
                stroke: devicePanel.app.divider; focusColor: devicePanel.app.accent
                onClicked: devicePanel.bridge.androidNavigate(0)
            }
            NLButton {
                text: qsTr("Home")
                base: devicePanel.app.raised; ink: devicePanel.app.ink
                stroke: devicePanel.app.divider; focusColor: devicePanel.app.accent
                onClicked: devicePanel.bridge.androidNavigate(1)
            }
            NLButton {
                text: qsTr("Recents")
                objectName: "linkedPhoneRecents"
                base: devicePanel.app.raised; ink: devicePanel.app.ink
                stroke: devicePanel.app.divider; focusColor: devicePanel.app.accent
                onClicked: devicePanel.bridge.androidNavigate(2)
            }
        }
        RowLayout {
            visible: devicePanel.bridge.controlling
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
