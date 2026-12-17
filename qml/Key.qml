import QtQuick
import QtQuick.Controls
import "."
Button {
    id: b
    property bool lit: false
    implicitHeight: 34
    implicitWidth: 100
    font.family: Theme.fontUi
    contentItem: Txt {
        text: b.text
        horizontalAlignment: Text.AlignHCenter
        font.pixelSize: 13
        font.weight: b.lit ? Font.DemiBold : Font.Normal
        color: b.enabled ? Theme.text : Theme.dim
    }
    background: Rectangle {
        radius: 10
        color: b.down ? Theme.a(Theme.accent, 0.34)
             : b.hovered ? Theme.a(Theme.accent, 0.16)
             : b.lit ? Theme.a(Theme.accent, 0.14)
             : Theme.a(Theme.text, Theme.dark ? 0.04 : 0.03)
        border.width: 1
        border.color: (b.visualFocus || b.lit) ? Theme.accent : Theme.line
    }
}
