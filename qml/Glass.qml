import QtQuick
import "."
Rectangle {
    id: g
    property real glow: 0
    property bool strong: false
    radius: 16
    color: "transparent"
    border.width: 1
    border.color: Theme.a(Theme.accent, 0.14 + g.glow * 0.30)
    gradient: Gradient {
        GradientStop { position: 0; color: Theme.a(Theme.surface, Theme.dark ? (g.strong ? 0.94 : 0.82) : 0.97) }
        GradientStop { position: 1; color: Theme.a(Theme.bg0, Theme.dark ? (g.strong ? 0.94 : 0.88) : 0.95) }
    }
    Rectangle {
        x: parent.radius; y: 0
        width: Math.max(0, parent.width - 2*x); height: 1
        color: Theme.a("#FFFFFF", Theme.dark ? 0.16 : 0.65)
    }
}
