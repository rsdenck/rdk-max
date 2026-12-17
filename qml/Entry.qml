import QtQuick
import QtQuick.Controls
import "."
TextField {
    color: Theme.text
    placeholderTextColor: Theme.dim
    font.pixelSize: 14
    font.family: Theme.fontUi
    leftPadding: 12
    rightPadding: 12
    selectByMouse: true
    selectionColor: Theme.a(Theme.accent, 0.35)
    selectedTextColor: Theme.text
    background: Rectangle {
        radius: 10
        color: Theme.a(Theme.bg0, Theme.dark ? 0.72 : 0.05)
        border.width: 1
        border.color: parent.activeFocus ? Theme.accent : Theme.line
    }
}
