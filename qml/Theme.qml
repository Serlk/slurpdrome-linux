pragma Singleton
import QtQuick

// One look and one motion language for the whole app — the same ones as on Android:
// warm graphite surfaces with a phosphor-orange accent, Material's "emphasized" curves and
// quick springs. Consistent timing is what makes an interface feel expensive rather than busy.
QtObject {
    property int mode: 0                // 0 follow the system, 1 light, 2 dark
    property color accentSeed: "#ff6b35"
    property bool reduceMotion: false
    property bool pureBlack: false
    property bool desktop: false        // a mouse and a big screen: tighter rows

    readonly property bool dark: mode === 2 || (mode === 0 && Qt.styleHints.colorScheme !== Qt.Light)

    // ---- colour roles ----
    readonly property color bg: dark ? (pureBlack ? "#000000" : "#121010") : "#fbf8f6"
    readonly property color surfaceLow: dark ? (pureBlack ? "#0a0909" : "#1a1716") : "#f6f1ee"
    readonly property color surface: dark ? "#1f1b1a" : "#f0eae6"
    readonly property color surfaceHigh: dark ? "#292524" : "#eae3df"
    readonly property color surfaceHighest: dark ? "#34302e" : "#e4dcd8"
    readonly property color text: dark ? "#ede0da" : "#1e1b19"
    readonly property color textDim: dark ? "#a89a92" : "#6a5f59"
    readonly property color divider: dark ? "#2f2a28" : "#e0d6d0"
    readonly property color outline: dark ? "#4f4540" : "#d3c4bc"
    // the accent is lifted on dark surfaces and deepened on light ones, like a tonal palette
    readonly property color accent: dark ? Qt.hsla(accentSeed.hslHue, Math.min(1, accentSeed.hslSaturation * 1.05), Math.max(0.64, accentSeed.hslLightness), 1)
                                         : Qt.hsla(accentSeed.hslHue, accentSeed.hslSaturation, Math.min(0.40, accentSeed.hslLightness), 1)
    readonly property color accentInk: dark ? Qt.hsla(accentSeed.hslHue, 0.9, 0.12, 1) : "#ffffff"
    readonly property color accentSoft: Qt.rgba(accent.r, accent.g, accent.b, dark ? 0.16 : 0.12)
    readonly property color favourite: "#e5484d"
    readonly property color danger: dark ? "#ffb4ab" : "#ba1a1a"
    readonly property color scrim: "#000000"

    // ---- shape and size ----
    readonly property int radiusXs: 6
    readonly property int radius: 10
    readonly property int radiusM: 14
    readonly property int radiusL: 20
    readonly property int row: desktop ? 54 : 60
    readonly property int pad: 16
    readonly property int gap: 10

    // ---- type ----
    readonly property int small: 12
    readonly property int body: 15
    readonly property int title: 20
    readonly property int headline: 26
    readonly property int big: 26
    readonly property string mono: "monospace"

    // ---- motion ----
    readonly property int quick: reduceMotion ? 0 : 150
    readonly property int medium: reduceMotion ? 0 : 300
    readonly property int slow: reduceMotion ? 0 : 450
    readonly property var decelerate: [0.05, 0.7, 0.1, 1.0, 1.0, 1.0]     // things arriving
    readonly property var accelerate: [0.3, 0.0, 0.8, 0.15, 1.0, 1.0]     // things leaving
    readonly property var standard: [0.2, 0.0, 0.0, 1.0, 1.0, 1.0]        // things that follow a value
    // spring for small affordances: snappy with a hint of life
    readonly property real popSpring: reduceMotion ? 100 : 5.5
    readonly property real popDamping: reduceMotion ? 1 : 0.42

    function time(ms) {
        var s = Math.max(0, Math.floor(ms / 1000))
        var h = Math.floor(s / 3600), m = Math.floor(s / 60) % 60, sec = s % 60
        var mm = h > 0 && m < 10 ? "0" + m : "" + m
        return (h > 0 ? h + ":" : "") + mm + ":" + (sec < 10 ? "0" + sec : sec)
    }
    // mixes get one of these gradients each, by position
    readonly property var mixGradients: [
        ["#ff6b35", "#b3125a"], ["#3d8bff", "#5b2bd6"], ["#22b8cf", "#1f6b5a"], ["#b46cff", "#d6336c"],
        ["#2fbf71", "#12727a"], ["#ffc233", "#e8590c"], ["#6e6bff", "#22b8cf"], ["#e5484d", "#7048e8"]
    ]
}
