pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import "../qml" as Nearline

ApplicationWindow {
    id: win
    width: 360
    height: 640
    visible: true
    property bool darkMode: true
    property string savedTitle
    property color ink: darkMode ? "#eff4f1" : "#182923"
    property color hint: darkMode ? "#a4b9ad" : "#476357"
    property color sidebar: darkMode ? "#202924" : "#edf5f1"
    property color raised: darkMode ? "#29352e" : "#ffffff"
    property color divider: darkMode ? "#43564c" : "#a8beb2"
    property color accent: "#6da98b"
    property color accentInk: "#0a160f"
    Nearline.PrivateTasks {
        id: tasks
        appWindow: win
        taskStore: QtObject {
            property var tasks: []
            property string message: ""
            function parseReminder(stamp) { return 10000 }
            function saveWithReminder(id, title, due, reminder, originalTitle, originalDue, originalReminder) {
                win.savedTitle = title
                return true
            }
        }
        onOpened: edit(null)
    }
    Component.onCompleted: tasks.open()
}
