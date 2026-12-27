import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// A row or column of choices with one selected.
ColumnLayout {
    id: root
    property string label: ""
    property var options: []
    property int current: 0
    property bool stacked: false
    signal picked(int index)

    spacing: 4
    Layout.fillWidth: true

    Label {
        visible: root.label !== ""
        text: root.label
        font.pixelSize: 11
        color: win.c.grey
    }
    GridLayout {
        Layout.fillWidth: true
        columns: root.stacked ? 1 : root.options.length
        columnSpacing: 4
        rowSpacing: 4
        Repeater {
            model: root.options
            delegate: Rectangle {
                id: option
                required property int index
                required property string modelData
                readonly property bool chosen: index === root.current
                objectName: "choice " + modelData
                Layout.fillWidth: true
                Layout.preferredWidth: 1 // all the same width
                implicitHeight: 28
                border.width: 2
                color: chosen ? win.c.fg : win.c.bg
                border.color: chosen ? win.c.fg : win.c.dim
                Label {
                    anchors.fill: parent
                    anchors.margins: 4
                    text: option.modelData
                    font.pixelSize: 11
                    font.bold: option.chosen
                    color: option.chosen ? win.c.bg : win.c.text
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    elide: Text.ElideRight
                }
                MouseArea {
                    anchors.fill: parent
                    onClicked: root.picked(option.index)
                }
            }
        }
    }
}
