pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id: audioControls
    required property var app
    required property var note
    required property string playbackId
    readonly property bool current: attachments.playbackKey === playbackId
    readonly property bool playing: current && attachments.playbackState === "playing"
    readonly property bool paused: current && attachments.playbackState === "paused"
    readonly property real elapsedMs: current ? attachments.playbackPosition : 0
    readonly property real durationMs: current && attachments.playbackDuration > 0
                                       ? attachments.playbackDuration : 1000 * (note ? note.duration || 0 : 0)
    spacing: 3
    component Action: NLButton {
        base: audioControls.app.raised
        ink: audioControls.app.ink
        stroke: audioControls.app.divider
        focusColor: audioControls.app.accent
    }
    RowLayout {
        Layout.fillWidth: true
        Action {
            objectName: "playVoiceNoteButton"
            text: audioControls.playing ? "Pause" : audioControls.paused ? "Resume" : "Play"
            Accessible.name: text + " voice note"
            onClicked: attachments.togglePlayback(audioControls.note, audioControls.playbackId)
        }
        Action {
            text: "Stop"
            enabled: audioControls.current && (audioControls.playing || audioControls.paused || audioControls.elapsedMs > 0)
            Accessible.name: "Stop voice note"
            onClicked: attachments.stopPlayback()
        }
        Item { Layout.fillWidth: true }
    }
    Slider {
        id: audioSeek
        Layout.fillWidth: true
        from: 0
        to: Math.max(1, audioControls.durationMs)
        enabled: audioControls.current && attachments.playbackSeekable && audioControls.durationMs > 0
        Accessible.name: "Voice note position"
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
