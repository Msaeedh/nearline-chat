pragma ComponentBehavior: Bound
import QtQuick
import "ThemePresets.js" as Themes

Item {
    id: wallpaper
    required property var preferences
    readonly property string theme: preferences.themeMode
    readonly property bool custom: String(preferences.chatWallpaper).length > 0
    readonly property var preset: Themes.presets[theme] || null
    readonly property color base: preset ? preset.wallpaper : theme === "light" ? "#f5f2e8" : theme === "hacker" ? "#020902" : "#131d18"
    readonly property alias defaultSource: defaultImage.source
    readonly property bool customReady: customImage.status === Image.Ready
    clip: true
    Accessible.ignored: true

    Rectangle {
        anchors.fill: parent
        color: wallpaper.base
    }
    Image {
        id: defaultImage
        anchors.fill: parent
        source: "wallpapers/" + wallpaper.theme + ".png"
        fillMode: Image.Tile
        smooth: false
    }
    Image {
        id: customImage
        anchors.fill: parent
        source: wallpaper.preferences.chatWallpaper
        visible: status === Image.Ready
        fillMode: Image.PreserveAspectCrop
        asynchronous: true
        cache: false
        // Keep text placed over the wallpaper legible (timestamps/empty state).
        opacity: wallpaper.theme === "light" || wallpaper.theme === "peach" ? 0.09 : wallpaper.theme === "hacker" ? 0.22 : 0.18
    }
}
