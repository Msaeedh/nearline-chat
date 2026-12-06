pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id: audioControls
    required property var app
    required property var note
    required property string playbackId
    signal menuRequested()
    readonly property bool current: attachments.playbackKey === playbackId
    readonly property bool playing: current && attachments.playbackState === "playing"
    readonly property bool paused: current && attachments.playbackState === "paused"
    readonly property real elapsedMs: current ? attachments.playbackPosition : 0
    readonly property real durationMs: current && attachments.playbackDuration > 0
                                       ? attachments.playbackDuration : 1000 * (note ? note.duration || 0 : 0)
    spacing: 1
    component Action: NLButton {
        id: action
        required property string symbol
        base: audioControls.app.raised
        ink: audioControls.app.ink
        stroke: audioControls.app.divider
        focusColor: audioControls.app.accent
        Layout.preferredWidth: 44
        Layout.preferredHeight: 44
        padding: 0

        background: Item {
            Rectangle {
                anchors.centerIn: parent
                width: 30
                height: 30
                radius: 8
                color: action.down ? Qt.darker(action.base, 1.17) : action.base
                border.color: action.visualFocus ? action.focusColor : action.stroke
                border.width: action.visualFocus ? 2 : 1
                opacity: action.enabled ? 1 : 0.55
            }
        }
        // Draw monochrome symbols so they use the palette even on phones where
        // text symbols can be rendered as colorful emoji.
        contentItem: Item {
            Canvas {
                id: glyph
                anchors.centerIn: parent
                width: 18
                height: 18
                onPaint: {
                    const ctx = getContext("2d")
                    ctx.clearRect(0, 0, width, height)
                    ctx.fillStyle = action.ink
                    ctx.strokeStyle = action.ink
                    ctx.lineWidth = 2
                    ctx.lineCap = "round"
                    if (action.symbol === "pause") {
                        ctx.fillRect(4, 3, 3, 12)
                        ctx.fillRect(11, 3, 3, 12)
                    } else if (action.symbol === "stop") {
                        ctx.beginPath()
                        ctx.moveTo(5, 5); ctx.lineTo(13, 13)
                        ctx.moveTo(13, 5); ctx.lineTo(5, 13)
                        ctx.stroke()
                    } else if (action.symbol === "menu") {
                        for (let y = 4; y <= 14; y += 5) {
                            ctx.beginPath()
                            ctx.arc(9, y, 1.4, 0, 2 * Math.PI)
                            ctx.fill()
                        }
                    } else {
                        ctx.beginPath()
                        ctx.moveTo(5, 3); ctx.lineTo(15, 9); ctx.lineTo(5, 15)
                        ctx.closePath()
                        ctx.fill()
                    }
                }
                Connections {
                    target: action
                    function onInkChanged() { glyph.requestPaint() }
                    function onSymbolChanged() { glyph.requestPaint() }
                }
            }
        }
        ToolTip.visible: hovered
        ToolTip.text: Accessible.name
    }
    RowLayout {
        Layout.fillWidth: true
        spacing: 0
        Action {
            objectName: "playVoiceNoteButton"
            symbol: audioControls.playing ? "pause" : "play"
            Accessible.name: audioControls.playing ? qsTr("Pause voice note") : audioControls.paused ? qsTr("Resume voice note") : qsTr("Play voice note")
            onClicked: attachments.togglePlayback(audioControls.note, audioControls.playbackId)
        }
        Action {
            objectName: "stopVoiceNoteButton"
            symbol: "stop"
            enabled: audioControls.current && (audioControls.playing || audioControls.paused || audioControls.elapsedMs > 0)
            Accessible.name: qsTr("Stop and reset voice note")
            onClicked: attachments.stopPlayback()
        }
        Item { Layout.fillWidth: true }
        Action {
            objectName: "voiceNoteMessageMenu"
            symbol: "menu"
            Accessible.name: qsTr("Voice note actions")
            onClicked: audioControls.menuRequested()
        }
    }
    Slider {
        id: audioSeek
        Layout.fillWidth: true
        from: 0
        to: Math.max(1, audioControls.durationMs)
        enabled: audioControls.current && attachments.playbackSeekable && audioControls.durationMs > 0
        Accessible.name: qsTr("Voice note position")
        background: Rectangle {
            x: audioSeek.leftPadding
            y: audioSeek.topPadding + (audioSeek.availableHeight - height) / 2
            width: audioSeek.availableWidth
            height: 4
            radius: 2
            color: audioControls.app.divider
            Rectangle {
                width: parent.width * audioSeek.visualPosition
                height: parent.height
                radius: parent.radius
                color: audioControls.app.accent
            }
        }
        handle: Rectangle {
            x: audioSeek.leftPadding + (audioSeek.availableWidth - width) * audioSeek.visualPosition
            y: audioSeek.topPadding + (audioSeek.availableHeight - height) / 2
            width: 14
            height: 14
            radius: 7
            color: audioSeek.enabled ? audioControls.app.accent : audioControls.app.hint
            border.color: audioSeek.visualFocus ? audioControls.app.ink : "transparent"
            border.width: 2
        }
        onMoved: attachments.seekPlayback(Math.round(value))
        Binding {
            target: audioSeek
            property: "value"
            value: audioControls.elapsedMs
            when: !audioSeek.pressed
            restoreMode: Binding.RestoreNone
        }
    }
    Label {
        color: audioControls.app.hint
        font.pixelSize: 12
        text: audioControls.app.formattedDuration(Math.floor(audioSeek.value / 1000)) + " / "
              + (audioControls.durationMs > 0 ? audioControls.app.formattedDuration(Math.floor(audioControls.durationMs / 1000)) : "–:––")
        Layout.fillWidth: true
    }
}
