import QtQuick
import QtQuick.Controls

// An underlined text button, or a filled one when it's the main action.
Rectangle {
    id: root
    property string text: ""
    property bool filled: false
    signal clicked

    implicitWidth: words.implicitWidth + (filled ? 32 : 12)
    implicitHeight: 34
    color: !filled ? "transparent" : mouse.containsMouse ? win.c.text : win.c.fg
    opacity: enabled ? 1 : 0.35
    Label {
        id: words
        anchors.centerIn: parent
        width: Math.min(implicitWidth, parent.width - 8)
        text: root.text
        elide: Text.ElideRight
        color: root.filled ? win.c.bg : win.c.fg
        font.bold: root.filled
        font.underline: !root.filled && mouse.containsMouse
    }
    MouseArea { id: mouse; anchors.fill: parent; hoverEnabled: true; onClicked: root.clicked() }
}
