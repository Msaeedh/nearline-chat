pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Flow {
    id: view
    required property var app
    required property var message
    property string peerName: ""
    property var removeOwnReaction: null
    readonly property var reactionRows: {
        const items = message.reactions || []
        if (items.length) return items
        let grouped = []
        const mine = message.myReaction || ""
        const peer = message.peerReaction || ""
        if (mine) grouped.push({emoji: mine, count: peer === mine ? 2 : 1, reactedByMe: true,
                               names: peer === mine ? [qsTr("You"), peerName] : [qsTr("You")]})
        if (peer && peer !== mine) grouped.push({emoji: peer, count: 1, reactedByMe: false, names: [peerName]})
        return grouped
    }
    spacing: 4
    visible: reactionRows.length > 0

    Repeater {
        model: view.reactionRows
        Rectangle {
            id: badge
            required property var modelData
            width: badgeText.implicitWidth + 14
            height: 24
            radius: 8
            color: modelData.reactedByMe ? view.app.tone : view.app.raised
            border.color: badge.activeFocus ? view.app.accent : view.app.divider
            readonly property bool removable: !!modelData.reactedByMe && !!view.removeOwnReaction
            objectName: "reactionBadge_" + modelData.emoji
            activeFocusOnTab: removable
            Accessible.role: removable ? Accessible.Button : Accessible.StaticText
            Accessible.name: removable ? qsTr("Remove your reaction: ") + modelData.emoji : modelData.emoji + ", " + modelData.count + " reactions"
            Accessible.onPressAction: if (removable) view.removeOwnReaction()
            Keys.onReturnPressed: if (removable) view.removeOwnReaction()
            Keys.onSpacePressed: if (removable) view.removeOwnReaction()
            TapHandler {
                enabled: badge.removable
                gesturePolicy: TapHandler.DragThreshold
                acceptedButtons: Qt.LeftButton
                onTapped: if (badge.removable) view.removeOwnReaction()
            }
            ToolTip.visible: hover.hovered && !!ToolTip.text
            ToolTip.text: (modelData.names || []).filter(Boolean).join(", ")
            HoverHandler { id: hover }
            Label {
                id: badgeText
                anchors.centerIn: parent
                text: badge.modelData.emoji + " " + badge.modelData.count
                color: view.app.ink
                font.pixelSize: 12
            }
        }
    }
}
