pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Shapes

Item {
    id: icon
    required property string glyph
    required property color ink
    implicitWidth: 19
    implicitHeight: 19
    Accessible.ignored: true

    Shape {
        anchors.centerIn: parent
        width: 24
        height: 24
        scale: Math.min(icon.width, icon.height) / 24
        ShapePath {
            strokeColor: icon.ink
            strokeWidth: 1.8
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin
            fillColor: "transparent"
            PathSvg {
                path: ({
                    profile: "M16 8 a4 4 0 1 1 -8 0 a4 4 0 1 1 8 0 M4 21 v-1 a8 5 0 0 1 16 0 v1",
                    downloads: "M12 3 v12 m-4 -4 4 4 4 -4 M4 15 v5 a1 1 0 0 0 1 1 h14 a1 1 0 0 0 1 -1 v-5",
                    tools: "M4 4 h13 v11 h-13 z M7 19 h7 M10.5 15 v4 M18 9 h3 v12 h-5 v-4",
                    todo: "M9 5 H6 a1 1 0 0 0 -1 1 v14 a1 1 0 0 0 1 1 h12 a1 1 0 0 0 1 -1 V6 a1 1 0 0 0 -1 -1 h-3 M9 3 h6 v4 H9 z M8 14 l2.5 2.5 5.5 -6",
                    settings: "M4 6 h5 m4 0 h7 M4 12 h10 m4 0 h2 M4 18 h4 m4 0 h8 M9 4 v4 h4 V4 z M14 10 v4 h4 v-4 z M8 16 v4 h4 v-4 z",
                    help: "M22 12 a10 10 0 1 1 -20 0 a10 10 0 1 1 20 0 M9 8 a3.2 3.2 0 0 1 6 1.5 c0 1.6 -3 2.5 -3 4 M12 17 h.05"
                })[icon.glyph] || ""
            }
        }
    }
}
