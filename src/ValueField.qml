import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// A label with one text field.
ColumnLayout {
    id: root
    property string label: ""
    property string value: ""
    property string unit: ""
    property bool number: false
    property bool lines: false
    property string hint: ""
    property string inputName: ""
    signal edited(string text)

    spacing: 4
    Layout.fillWidth: true

    Label {
        visible: root.label !== ""
        text: root.label
        font.pixelSize: 11
        color: win.c.grey
    }
    Rectangle {
        Layout.fillWidth: true
        implicitHeight: Math.max(32, (root.lines ? area.implicitHeight : input.implicitHeight) + 14)
        radius: 0
        border.width: 2
        color: win.c.bg
        border.color: input.activeFocus || area.activeFocus ? win.c.fg : win.c.dim

        TextInput {
            id: input
            objectName: root.lines ? "" : root.inputName
            visible: !root.lines
            anchors.left: parent.left
            anchors.right: unitLabel.left
            anchors.verticalCenter: parent.verticalCenter
            anchors.margins: 8
            text: root.lines ? "" : root.value
            color: win.c.fg
            selectionColor: win.c.fg
            selectedTextColor: win.c.bg
            selectByMouse: true
            clip: true
            inputMethodHints: root.number ? Qt.ImhFormattedNumbersOnly : Qt.ImhNone
            validator: root.number ? numbers : null
            // Ignore empty or unfinished numbers. Leaving the field restores the old one.
            onTextEdited: if (!root.number || acceptableInput) root.edited(text)
            onEditingFinished: text = Qt.binding(() => root.value)
            onActiveFocusChanged: if (activeFocus) selectAll(); else text = Qt.binding(() => root.value)
            Keys.onEscapePressed: win.leaveField()
            Keys.onReturnPressed: win.leaveField()
        }
        IntValidator { id: numbers }
        TextEdit {
            id: area
            objectName: root.lines ? root.inputName : ""
            visible: root.lines
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            anchors.margins: 8
            color: win.c.fg
            selectionColor: win.c.fg
            selectedTextColor: win.c.bg
            selectByMouse: true
            wrapMode: TextEdit.Wrap
            textFormat: TextEdit.PlainText
            readonly property string wanted: root.lines ? root.value : ""
            // Not a binding, because that would move the cursor.
            onWantedChanged: if (text !== wanted) text = wanted
            onTextChanged: if (root.lines && text !== root.value) root.edited(text)
            Component.onCompleted: text = wanted
            Keys.onEscapePressed: win.leaveField()
        }
        Label {
            anchors.left: root.lines ? area.left : input.left
            anchors.verticalCenter: parent.verticalCenter
            visible: (root.lines ? area.text : input.text) === ""
            text: root.hint
            color: win.c.grey
            opacity: 0.7
        }
        Label {
            id: unitLabel
            anchors.right: parent.right
            anchors.rightMargin: root.unit === "" ? 0 : 8
            anchors.verticalCenter: parent.verticalCenter
            text: root.unit
            font.pixelSize: 12
            color: win.c.grey
        }
    }
}
