pragma Singleton
import QtQuick

QtObject {
    id: t
    property int mode: 0
    property color accent: "#19E28C"
    property color accent2: "#7CFFB2"
    property color accentDeep: "#0A7A4A"
    readonly property bool dark: mode === 0

    readonly property color bg0: dark ? "#050A08" : "#F2F6F3"
    readonly property color bg1: dark ? "#0A1210" : "#FBFDFB"
    readonly property color surface: dark ? "#101816" : "#FFFFFF"
    readonly property color text: dark ? "#EEF7F2" : "#0B1210"
    readonly property color muted: dark ? "#8FA39A" : "#4E5F58"
    readonly property color dim: dark ? "#5B6E66" : "#8A9993"
    readonly property color line: dark ? Qt.rgba(1, 1, 1, 0.10) : Qt.rgba(0, 0, 0, 0.10)
    readonly property color ok: "#46D6A0"
    readonly property color warn: "#FFC24B"
    readonly property color err: "#FF6B6B"

    readonly property string fontUi: "Inter"
    readonly property string fontMono: "JetBrains Mono"

    function a(c, alpha) { return Qt.rgba(c.r, c.g, c.b, alpha) }
}
