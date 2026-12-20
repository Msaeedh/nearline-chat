.pragma library

// Semantic colors keep chat, dialogs and Settings consistent. Explicitly
// chosen palettes can change the accent without replacing a preset's surfaces.
function isLight(theme) {
    return theme === "light" || theme === "daylight" || theme === "peach"
}

var presets = ({
    daylight: {
        canvas: "#eef5fa", sidebar: "#f8fbff", raised: "#ffffff",
        divider: "#aebfd0", ink: "#18304a", hint: "#425e78",
        accent: "#1d5e91", accentInk: "#ffffff", tone: "#d9eaf7",
        settings: "#edf4fa", wallpaper: "#ebf3f9"
    },
    violet: {
        canvas: "#151221", sidebar: "#1d172d", raised: "#282037",
        divider: "#514365", ink: "#f7f2ff", hint: "#c5b8d7",
        accent: "#c5a0ff", accentInk: "#261342", tone: "#392852",
        settings: "#110e19", wallpaper: "#171224"
    },
    chrome: {
        canvas: "#101a2b", sidebar: "#16233a", raised: "#1f3050",
        divider: "#465975", ink: "#f1f7ff", hint: "#bbcce2",
        accent: "#9cc9fa", accentInk: "#142744", tone: "#203f63",
        settings: "#0c1423", wallpaper: "#111e34"
    },
    peach: {
        canvas: "#fcf4e8", sidebar: "#fffbf5", raised: "#ffffff",
        divider: "#d8c6b8", ink: "#182036", hint: "#565166",
        accent: "#88462f", accentInk: "#fffaff", tone: "#ffe2d1",
        settings: "#f4e9dc", wallpaper: "#f9eee2"
    }
})

function accent(preset, palette, dark) {
    if (palette === "ember") return dark ? "#ffc298" : "#8c431f"
    if (palette === "iris") return dark ? "#d6c1ff" : "#62439e"
    return preset.accent
}

function accentInk(preset, palette, dark) {
    if (palette === "ember") return dark ? "#382016" : "#fffaff"
    if (palette === "iris") return dark ? "#261a39" : "#fffaff"
    return preset.accentInk
}
