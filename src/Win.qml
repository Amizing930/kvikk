import QtQuick
import QtQuick.Controls

// A square box with its title in the top border.
Rectangle {
    id: root
    property string title: ""
    property bool lit: false
    color: win.c.bg
    border.width: 2
    border.color: lit ? win.c.fg : win.c.dim
    Label {
        visible: root.title !== ""
        x: 12
        y: -height / 2 + 1
        z: 3
        leftPadding: 8
        rightPadding: 8
        text: root.title.toLowerCase()
        font.bold: true
        color: win.c.fg
        background: Rectangle { color: win.c.bg }
    }
}
