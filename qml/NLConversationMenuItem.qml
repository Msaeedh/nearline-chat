pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic as Basic

Basic.MenuItem {
    id: action
    required property var theme
    hoverEnabled: true
    implicitHeight: 36
    leftPadding: 11
    rightPadding: 11
    background: Rectangle {
        radius: 7
        color: action.down || action.highlighted || action.hovered ? action.theme.raised : action.theme.sidebar
        border.color: action.visualFocus ? action.theme.accent : action.theme.divider
        border.width: action.visualFocus ? 2 : 1
        opacity: action.enabled ? 1 : 0.6
    }
    contentItem: Text {
        text: action.text
        font: action.font
        textFormat: Text.PlainText
        color: action.enabled ? action.theme.ink : action.theme.hint
        elide: Text.ElideRight
        verticalAlignment: Text.AlignVCenter
        horizontalAlignment: action.theme.rtl ? Text.AlignRight : Text.AlignLeft
    }
}
