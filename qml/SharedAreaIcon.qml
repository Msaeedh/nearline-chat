pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Shapes

Item {
    id: icon
    property color ink: "#a8e7c1"
    implicitWidth: 24
    implicitHeight: 24
    Accessible.ignored: true

    // A folder containing three linked points: files shared directly with peers.
    Shape {
        anchors.centerIn: parent
        width: 24
        height: 24
        scale: Math.min(icon.width, icon.height) / 24
        ShapePath {
            strokeColor: icon.ink
            strokeWidth: 1.65
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin
            fillColor: "transparent"
            PathSvg { path: "M3 7 Q3 5.5 4.5 5.5 H9 L11.3 8 H19.5 Q21 8 21 9.5 V17.5 Q21 19 19.5 19 H4.5 Q3 19 3 17.5 Z" }
        }
        ShapePath {
            strokeColor: icon.ink
            strokeWidth: 1.35
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin
            fillColor: "transparent"
            PathSvg { path: "M10 13.75 L14.5 11.6 M10 13.75 L14.5 15.9" }
        }
        ShapePath {
            strokeColor: "transparent"
            fillColor: icon.ink
            PathSvg { path: "M10.8 13.75 a1.45 1.45 0 1 1 -2.9 0 a1.45 1.45 0 1 1 2.9 0 M16.3 11.6 a1.45 1.45 0 1 1 -2.9 0 a1.45 1.45 0 1 1 2.9 0 M16.3 15.9 a1.45 1.45 0 1 1 -2.9 0 a1.45 1.45 0 1 1 2.9 0" }
        }
    }
}
