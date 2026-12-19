pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic as Basic

Basic.ComboBox {
    id: control
    property var theme
    readonly property color ink: theme?.ink ?? "#eaf5ee"
    readonly property color surface: theme?.raised ?? "#26382f"
    readonly property color popupSurface: theme?.sidebar ?? "#17241e"
    readonly property color stroke: theme?.divider ?? "#40564a"
    readonly property color accent: theme?.accent ?? "#94d7b4"
    readonly property color accentInk: theme?.accentInk ?? "#14241b"
    palette.base: surface
    palette.button: surface
    palette.window: popupSurface
    palette.text: ink
    palette.buttonText: ink
    palette.windowText: ink
    palette.highlight: accent
    palette.highlightedText: accentInk
    font.pixelSize: 13
    hoverEnabled: true
    implicitHeight: 44
    leftPadding: mirrored ? 32 : 12
    rightPadding: mirrored ? 12 : 32
    contentItem: Text {
        text: control.displayText
        font: control.font
        color: control.palette.text
        opacity: control.enabled ? 1 : 0.6
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
        textFormat: Text.PlainText
    }
    indicator: Text {
        x: control.mirrored ? 12 : control.width - width - 12
        y: Math.round((control.height - height) / 2)
        text: control.popup.visible ? "▴" : "▾"
        color: control.palette.text
        opacity: control.enabled ? 1 : 0.6
    }
    background: Rectangle {
        implicitWidth: 130
        implicitHeight: 44
        radius: 9
        color: control.down ? Qt.darker(control.palette.button, 1.14)
              : control.hovered ? Qt.tint(control.palette.button, Qt.alpha(control.palette.highlight, 0.08))
              : control.palette.button
        border.color: control.visualFocus || control.popup.visible ? control.palette.highlight : control.stroke
        border.width: control.visualFocus ? 2 : 1
        opacity: control.enabled ? 1 : 0.7
    }
    popup: Basic.Popup {
        y: control.height + 2
        width: control.width
        padding: 4
        margins: 8
        implicitHeight: Math.min(rows.contentHeight + 8, 320)
        background: Rectangle {
            radius: 9
            color: control.palette.window
            border.color: control.stroke
        }
        contentItem: ListView {
            id: rows
            clip: true
            model: control.popup.visible ? control.delegateModel : null
            currentIndex: control.highlightedIndex
            boundsBehavior: Flickable.StopAtBounds
            Basic.ScrollBar.vertical: Basic.ScrollBar { LayoutMirroring.enabled: false; anchors.right: parent.right }
        }
    }
    delegate: Basic.ItemDelegate {
        id: option
        required property int index
        text: control.textAt(index)
        width: Math.max(0, ListView.view?.width ?? control.width - 8)
        implicitHeight: 44
        hoverEnabled: true
        highlighted: control.highlightedIndex === index
        font: control.font
        contentItem: Text {
            text: option.text
            color: option.highlighted ? control.palette.highlightedText : control.palette.windowText
            font: option.font
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
            textFormat: Text.PlainText
        }
        background: Rectangle {
            radius: 6
            color: option.highlighted ? control.palette.highlight
                : option.hovered ? Qt.tint(control.palette.window, Qt.alpha(control.palette.highlight, 0.10))
                : control.palette.window
            border.color: option.index === control.currentIndex ? control.palette.highlight : "transparent"
        }
    }
}
