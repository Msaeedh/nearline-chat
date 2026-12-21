pragma ComponentBehavior: Bound
import QtQuick

// A transient presentation of notice-center records, not another queue. No
// focus or pointer grab: the underlying composer stays fully usable.
Rectangle {
    id: toast
    objectName: "importantNoticeToast"
    required property var entries
    required property bool windowReady
    required property color ink
    required property color surface
    required property color accent
    property string inlineError: ""
    property string titleText: ""
    property string bodyText: ""
    property var knownIds: []
    property string lastSignature: ""
    property double lastPresentedAt: 0

    height: label.implicitHeight + 20
    radius: 11
    color: surface
    border.color: accent
    visible: windowReady && remaining.running && titleText.length > 0
    Accessible.role: Accessible.StaticText
    Accessible.name: label.text

    function matchesInlineError(title, body) {
        const error = inlineError.trim()
        return error.length > 0 && (String(title || "").trim() === error || String(body || "").trim() === error)
    }

    function identifyEntries() {
        const previous = knownIds
        knownIds = (entries || []).map(row => row.id)
        if (!windowReady) return
        const novel = (entries || []).find(row => !previous.includes(row.id) && !row.read
            && !matchesInlineError(row.title, row.body)
            && (row.important || row.kind === "connection" || row.kind === "call" || row.kind === "host-online" || row.kind === "tool-access"))
        if (!novel) return
        const signature = [novel.kind, novel.title, novel.body, novel.roomId].join("\u001f")
        const now = Date.now()
        if (signature === lastSignature && now - lastPresentedAt < 4200) return
        lastSignature = signature
        lastPresentedAt = now
        titleText = String(novel.title || "")
        bodyText = String(novel.body || "")
        remaining.restart()
    }
    Component.onCompleted: knownIds = (entries || []).map(row => row.id)
    onEntriesChanged: identifyEntries()
    onInlineErrorChanged: if (matchesInlineError(titleText, bodyText)) remaining.stop()
    onWindowReadyChanged: if (!windowReady) remaining.stop()
    onVisibleChanged: if (visible) Accessible.announce(label.text)

    Timer { id: remaining; interval: 4200 }
    Text {
        id: label
        x: 12
        y: 10
        width: Math.max(0, toast.width - 24)
        text: toast.titleText + (toast.bodyText ? " · " + toast.bodyText : "")
        textFormat: Text.PlainText
        maximumLineCount: 2
        wrapMode: Text.Wrap
        elide: Text.ElideRight
        horizontalAlignment: Text.AlignHCenter
        color: toast.ink
        font.pixelSize: 13
        Accessible.ignored: true
    }
}
