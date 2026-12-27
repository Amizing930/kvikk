import QtQuick
import QtQuick.Controls

// A switch with a label.
Rectangle {
    id: root
    property bool on: false
    signal toggled(bool on)

    implicitWidth: 52
    implicitHeight: 28
    color: on ? win.c.fg : win.c.bg
    border.width: 2
    border.color: on ? win.c.fg : win.c.line
    Label {
        anchors.centerIn: parent
        text: root.on ? qsTr("on") : qsTr("off")
        font.pixelSize: 12
        font.bold: true
        color: root.on ? win.c.bg : win.c.grey
    }
    MouseArea { anchors.fill: parent; onClicked: root.toggled(!root.on) }
}
