import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// One block on the canvas.
Win {
    id: root
    required property int blockId
    property var info: win.blockById(blockId)
    readonly property string type: info.type || ""
    readonly property bool start: type === "hotkey" || type === "typed"
    readonly property bool branches: info.branches === true
    readonly property bool selected: win.selected === blockId
    readonly property bool active: win.activeIds.indexOf(blockId) >= 0
    readonly property real portY: 26
    readonly property real otherY: height - 24
    readonly property bool dragging: mover.drag.active
    readonly property bool looks: type === "color" || type === "words"

    objectName: "block " + blockId
    title: win.typeLabel(type)
    lit: active || selected
    width: 240
    height: Math.max(52, body.implicitHeight + 38 + (branches ? 46 : 16))
    border.color: active || selected ? win.c.fg : start ? win.c.line : win.c.dim
    z: dragging ? 2 : selected ? 1 : 0

    function place() { if (!dragging && info.id) { x = info.x; y = info.y } }
    onInfoChanged: place()
    Component.onCompleted: place()
    function set(field, value) { backend.setValue(win.current, blockId, field, value) }

    // Drag the block anywhere outside its fields and buttons.
    MouseArea {
        id: mover
        anchors.fill: parent
        anchors.topMargin: -10
        cursorShape: Qt.SizeAllCursor
        preventStealing: true
        drag.target: root
        drag.threshold: 3
        onPressed: { win.leaveField(); win.selected = root.blockId }
        drag.onActiveChanged: if (!drag.active) {
            root.x = Math.round(root.x)
            root.y = Math.round(root.y)
            backend.moveBlock(win.current, root.blockId, root.x, root.y)
        }
    }

    // Bar at the top while the block plays.
    Rectangle { x: 2; y: 2; width: parent.width - 4; height: 6; color: win.c.fg; visible: root.active }

    Label {
        objectName: "remove " + root.blockId
        x: root.width - width - 8
        y: -height / 2 + 1
        z: 3
        width: 26
        text: "×"
        font.bold: true
        horizontalAlignment: Text.AlignHCenter
        color: removeMouse.containsMouse ? win.c.fg : win.c.grey
        background: Rectangle { color: win.c.bg }
        MouseArea { id: removeMouse; anchors.fill: parent; hoverEnabled: true; onClicked: backend.removeBlock(win.current, root.blockId) }
    }

    // Input
    Rectangle {
        visible: !root.start
        x: -6
        y: root.portY - 6
        width: 12
        height: 12
        color: win.c.bg
        border.width: 2
        border.color: win.c.grey
    }

    // Outputs. Drag one to another block to connect them.
    component OutPort: Rectangle {
        id: port
        property bool other: false
        x: root.width - 9
        width: 16
        height: 16
        color: (other ? root.info.other : root.info.next) ? win.c.fg : win.c.bg
        border.width: 2
        border.color: win.c.fg
        MouseArea {
            objectName: (port.other ? "other " : "out ") + root.blockId
            anchors.fill: parent
            anchors.margins: -7
            preventStealing: true
            cursorShape: Qt.CrossCursor
            onPressed: mouse => { win.leaveField(); win.startWire(root.blockId, port.other, mapToItem(root.parent, mouse.x, mouse.y)) }
            onPositionChanged: mouse => win.moveWire(mapToItem(root.parent, mouse.x, mouse.y))
            onReleased: mouse => win.endWire(mapToItem(root.parent, mouse.x, mouse.y))
            onCanceled: win.wireFrom = 0
        }
    }
    OutPort { y: root.portY - 8 }
    OutPort { visible: root.branches; other: true; y: root.otherY - 8 }
    Label {
        visible: root.branches
        anchors.right: parent.right
        anchors.rightMargin: 16
        y: root.portY - height / 2
        text: root.type === "switch" ? qsTr("first") : root.type === "if" ? qsTr("yes") : qsTr("found")
        font.pixelSize: 12
        color: win.c.grey
    }
    Label {
        visible: root.branches
        anchors.right: parent.right
        anchors.rightMargin: 16
        y: root.otherY - height / 2
        text: root.type === "switch" ? qsTr("next time") : root.type === "if" ? qsTr("no") : qsTr("not found")
        font.pixelSize: 12
        color: win.c.grey
    }

    ColumnLayout {
        id: body
        x: 16
        y: root.branches ? 44 : 20
        width: parent.width - 32
        spacing: 10

        // Records a key press for the hotkey and key blocks.
        Rectangle {
            id: recorder
            objectName: "record " + root.blockId
            property bool listening: activeFocus
            visible: root.type === "hotkey" || root.type === "key"
            Layout.fillWidth: true
            implicitHeight: 40
            color: listening ? win.c.fg : win.c.bg
            border.width: 2
            border.color: listening || (root.start && tutorial.hint === "hotkey") ? win.c.fg : win.c.line
            Label {
                anchors.fill: parent
                anchors.margins: 6
                text: recorder.listening ? qsTr("Press a key…")
                      : root.info.keys ? root.info.keys
                      : root.start ? qsTr("Choose a hotkey") : qsTr("Choose a key")
                font.bold: true
                color: recorder.listening ? win.c.bg : root.info.keys ? win.c.fg : win.c.grey
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
                elide: Text.ElideRight
            }
            MouseArea {
                anchors.fill: parent
                onClicked: { win.selected = root.blockId; recorder.forceActiveFocus() }
            }
            // Also catch keys that are shortcuts in this window.
            Keys.onShortcutOverride: event => event.accepted = listening
            Keys.onPressed: event => {
                event.accepted = true
                const keys = root.start ? backend.hotkeyFor(event.key, event.modifiers, event.nativeScanCode)
                                        : backend.keysFor(event.key, event.modifiers, event.nativeScanCode)
                if (keys === "")
                    return
                root.set("keys", keys)
                win.leaveField()
            }
        }

        // Typed word
        ValueField {
            visible: root.type === "typed"
            inputName: "word " + root.blockId
            label: qsTr("When I type")
            hint: ";mail"
            value: root.type === "typed" ? root.info.text : ""
            onEdited: text => root.set("text", text)
        }
        ChoiceRow {
            visible: root.type === "typed"
            options: [qsTr("Keep the word"), qsTr("Remove it")]
            current: root.info.erase === undefined ? 1 : root.info.erase
            onPicked: index => root.set("erase", index)
        }

        // Hotkey
        ChoiceRow {
            visible: root.type === "hotkey"
            stacked: true
            options: [qsTr("Play a number of times"), qsTr("Repeat until pressed again"), qsTr("Repeat while held")]
            current: root.info.mode || 0
            onPicked: index => root.set("mode", index)
        }
        ValueField {
            visible: root.type === "hotkey" && root.info.mode === 0
            inputName: "times " + root.blockId
            label: qsTr("Times")
            number: true
            value: root.info.times || 1
            onEdited: text => root.set("times", text)
        }

        Label {
            visible: root.type === "hotkey" && root.info.mode === 2 && (root.info.keys || "").includes("+")
            Layout.fillWidth: true
            text: qsTr("Keys you hold mix with what the macro presses. One key alone works best here.")
            font.pixelSize: 11
            wrapMode: Text.Wrap
            color: win.c.grey
        }

        // Works in
        ChoiceRow {
            id: where
            property bool choosing: false
            property var apps: []
            property bool asked: false
            // The extension just answered for the first time.
            readonly property bool known: backend.knowsApps
            onKnownChanged: if (known && choosing) apps = backend.openApps()
            visible: root.start && (backend.knowsApps || backend.canTurnOnApps || root.info.app !== "")
            label: qsTr("Works in")
            options: [qsTr("Every app"), root.info.app ? root.info.appName : qsTr("One app")]
            current: root.info.app || choosing ? 1 : 0
            onPicked: index => {
                choosing = index === 1 && !choosing
                if (index === 0)
                    backend.setApp(win.current, root.blockId, "", "")
                else
                    apps = backend.openApps()
            }
        }
        ChoiceRow {
            visible: where.visible && where.choosing && where.apps.length > 0
            label: qsTr("Pick one that is open now")
            stacked: true
            options: where.apps.map(app => app.name)
            current: where.apps.findIndex(app => app.app === root.info.app)
            onPicked: index => {
                where.choosing = false
                backend.setApp(win.current, root.blockId, where.apps[index].app, where.apps[index].name)
            }
        }
        Label {
            visible: where.visible && where.choosing && where.apps.length === 0 && backend.knowsApps
            Layout.fillWidth: true
            text: qsTr("Open the app first, then come back and choose again.")
            font.pixelSize: 11
            wrapMode: Text.Wrap
            color: win.c.grey
        }

        Label {
            visible: where.visible && where.choosing && backend.canTurnOnApps
            Layout.fillWidth: true
            text: where.asked ? qsTr("Log out and in again, then come back and choose the app.")
                              : qsTr("GNOME only tells its own extensions which app is open. Kvikk comes with one.")
            font.pixelSize: 11
            wrapMode: Text.Wrap
            color: win.c.grey
        }
        PlainButton {
            objectName: "turnOnApps"
            visible: where.visible && where.choosing && backend.canTurnOnApps && !where.asked
            filled: true
            text: qsTr("Turn on the extension")
            onClicked: {
                backend.turnOnApps()
                where.asked = true
            }
        }

        // Key. It can also be written, since some combinations never reach the window.
        ValueField {
            visible: root.type === "key"
            inputName: "keys " + root.blockId
            label: qsTr("Or write it")
            hint: "ctrl+c"
            value: root.type === "key" ? root.info.keys : ""
            onEdited: text => root.set("keys", text)
        }

        // Click
        ChoiceRow {
            readonly property var names: ["left", "middle", "right"]
            visible: root.type === "click"
            options: [qsTr("Left"), qsTr("Middle"), qsTr("Right")]
            current: Math.max(0, names.indexOf(root.info.button))
            onPicked: index => root.set("button", names[index])
        }
        ChoiceRow {
            visible: root.type === "click" || root.type === "key"
            options: root.type === "click" ? [qsTr("Click"), qsTr("Hold"), qsTr("Let go")] : [qsTr("Press"), qsTr("Hold"), qsTr("Let go")]
            current: root.info.action || 0
            onPicked: index => root.set("action", index)
        }
        RowLayout {
            visible: (root.type === "click" || root.type === "key") && root.info.action === 0
            Layout.fillWidth: true
            spacing: 8
            ValueField {
                Layout.preferredWidth: 1
                inputName: "repeat " + root.blockId
                label: qsTr("Times")
                number: true
                value: root.info.times || 1
                onEdited: text => root.set("times", text)
            }
            ValueField {
                Layout.preferredWidth: 1
                opacity: root.info.times > 1 ? 1 : 0.4
                label: qsTr("Pause between")
                number: true
                unit: "ms"
                value: root.info.gap === undefined ? "" : root.info.gap
                onEdited: text => root.set("gap", text)
            }
        }

        // Text
        ValueField {
            visible: root.type === "text"
            inputName: "text " + root.blockId
            lines: true
            hint: qsTr("Text to type")
            value: root.type === "text" ? root.info.text : ""
            onEdited: text => root.set("text", text)
        }

        // Move
        ChoiceRow {
            visible: root.type === "move"
            options: [qsTr("A spot"), qsTr("What was found")]
            current: root.info.found || 0
            onPicked: index => root.set("found", index)
        }

        // Find color and find text
        RowLayout {
            visible: root.type === "color"
            Layout.fillWidth: true
            spacing: 8
            Rectangle {
                Layout.alignment: Qt.AlignBottom
                implicitWidth: 34
                implicitHeight: 34
                color: root.info.color && !root.info.problem ? root.info.color : win.c.bg
                border.width: 2
                border.color: win.c.line
            }
            ValueField {
                Layout.preferredWidth: 1
                inputName: "color " + root.blockId
                label: qsTr("Color")
                hint: "#ff0000"
                value: root.info.color || ""
                onEdited: text => root.set("color", text)
            }
            ValueField {
                Layout.preferredWidth: 1
                label: qsTr("Tolerance")
                number: true
                value: root.info.tolerance === undefined ? "" : root.info.tolerance
                onEdited: text => root.set("tolerance", text)
            }
        }
        ValueField {
            visible: root.type === "words"
            inputName: "words " + root.blockId
            label: qsTr("Text to look for")
            value: root.type === "words" ? root.info.text : ""
            onEdited: text => root.set("text", text)
        }
        Label {
            visible: root.looks && root.info.w > 0
            Layout.fillWidth: true
            text: qsTr("Looks at %1 × %2, from %3, %4").arg(root.info.w || 0).arg(root.info.h || 0).arg(root.info.toX || 0).arg(root.info.toY || 0)
            font.pixelSize: 11
            wrapMode: Text.Wrap
            color: win.c.text
        }
        RowLayout {
            visible: root.type === "move" && root.info.found === 0
            Layout.fillWidth: true
            spacing: 8
            ValueField {
                Layout.preferredWidth: 1
                label: "X"
                number: true
                value: root.type === "move" ? root.info.toX : ""
                onEdited: text => root.set("x", text)
            }
            ValueField {
                Layout.preferredWidth: 1
                label: "Y"
                number: true
                value: root.type === "move" ? root.info.toY : ""
                onEdited: text => root.set("y", text)
            }
        }
        ChoiceRow {
            readonly property bool counting: backend.pickingBlock === root.blockId
            visible: root.looks || (root.type === "move" && root.info.found === 0)
            options: counting ? [qsTr("Go to the right window… %1").arg(backend.countdown)]
                     : root.type === "color" ? [qsTr("Pick color"), qsTr("Pick area")]
                     : root.type === "words" ? [qsTr("Pick area")] : [qsTr("Pick a spot on screen")]
            current: counting ? 0 : -1
            onPicked: index => backend.pick(win.current, root.blockId, root.type === "move" ? "pointer"
                                            : root.type === "color" && index === 0 ? "color" : "area")
        }
        ChoiceRow {
            objectName: "wait choice " + root.blockId
            visible: root.looks
            options: [qsTr("Wait for it"), qsTr("Check once")]
            current: root.info.wait || 0
            onPicked: index => root.set("wait", index)
        }

        // Recording
        ChoiceRow {
            readonly property bool on: backend.recordingBlock === root.blockId
            visible: root.type === "recording"
            options: [on ? qsTr("Stop recording") : qsTr("Record")]
            current: on ? 0 : -1
            onPicked: on ? backend.stopRecording() : backend.startRecording(win.current, root.blockId)
        }
        Label {
            visible: root.type === "recording"
            Layout.fillWidth: true
            text: backend.recordingBlock === root.blockId
                  ? qsTr("Everything you type is saved, so no passwords. %1 also stops.").arg("Ctrl+Alt+Escape")
                  : qsTr("%1 steps, %2 seconds").arg(root.info.count || 0).arg(((root.info.length || 0) / 1000).toLocaleString(Qt.locale(), "f", 1))
            font.pixelSize: 11
            wrapMode: Text.Wrap
            color: win.c.text
        }
        ValueField {
            visible: root.type === "recording" || root.type === "pattern"
            label: qsTr("Speed")
            number: true
            unit: "%"
            value: root.info.speed || 100
            onEdited: text => root.set("speed", text)
        }

        // Show twice
        ChoiceRow {
            readonly property bool on: root.type === "pattern" && backend.recordingBlock === root.blockId
            visible: root.type === "pattern"
            options: on ? [qsTr("Cancel")] : root.info.shown ? [qsTr("Show again"), qsTr("Start over")] : [qsTr("Show it twice")]
            current: on ? 0 : -1
            onPicked: index => on ? backend.stopRecording() : index === 1 ? backend.startOver() : backend.startShowing(win.current, root.blockId)
        }
        Label {
            objectName: "shown " + root.blockId
            visible: root.type === "pattern"
            Layout.fillWidth: true
            text: backend.recordingBlock === root.blockId
                  ? [qsTr("Go to your app and press %1."), qsTr("Do it once, then press %1."), qsTr("Do the next one, then press the macro's hotkey, or %1.")][Math.max(0, backend.showing - 1)].arg("Ctrl+Alt+Enter")
                    + " " + qsTr("Everything you type is saved, so no passwords.")
                  : root.info.preview ? qsTr("First up: %1").arg(root.info.preview)
                  : qsTr("Do something two times. Kvikk works out what changed and carries on.")
            font.pixelSize: 11
            wrapMode: Text.Wrap
            color: win.c.text
        }

        // Message
        ValueField {
            visible: root.type === "notify"
            inputName: "title " + root.blockId
            label: qsTr("Title")
            value: root.type === "notify" ? root.info.title : ""
            onEdited: text => root.set("title", text)
        }
        ValueField {
            visible: root.type === "notify"
            label: qsTr("Message")
            lines: true
            value: root.type === "notify" ? root.info.body : ""
            onEdited: text => root.set("body", text)
        }

        // Number
        ValueField {
            visible: root.type === "number"
            inputName: "name " + root.blockId
            label: qsTr("Name of the number")
            value: root.type === "number" ? root.info.name : ""
            onEdited: text => root.set("name", text)
        }
        ChoiceRow {
            visible: root.type === "number"
            options: ["=", "+", "−", "×", "÷", "?"]
            current: root.info.operation || 0
            onPicked: index => root.set("operation", index)
        }
        RowLayout {
            visible: root.type === "number" || root.type === "if"
            Layout.fillWidth: true
            spacing: 8
            ValueField {
                Layout.preferredWidth: 1
                inputName: "a " + root.blockId
                label: root.type === "if" ? qsTr("If this")
                       : [qsTr("Set to"), qsTr("Add"), qsTr("Subtract"), qsTr("Multiply by"), qsTr("Divide by"), qsTr("Random from")][root.info.operation || 0]
                value: root.info.a === undefined ? "" : root.info.a
                onEdited: text => root.set("a", text)
            }
            ValueField {
                visible: root.type === "number" && root.info.operation === 5
                Layout.preferredWidth: 1
                label: qsTr("to")
                value: root.info.b === undefined ? "" : root.info.b
                onEdited: text => root.set("b", text)
            }
        }
        ChoiceRow {
            visible: root.type === "if"
            options: ["=", ">", "<"]
            current: root.info.compare || 0
            onPicked: index => root.set("compare", index)
        }
        ValueField {
            visible: root.type === "if"
            inputName: "b " + root.blockId
            label: qsTr("this")
            value: root.type === "if" ? root.info.b : ""
            onEdited: text => root.set("b", text)
        }
        Label {
            visible: text !== ""
            Layout.fillWidth: true
            text: root.type === "number" ? qsTr("Write {%1} in a text or message to show it").arg(root.info.name || "n")
                  : root.type === "if" ? qsTr("A number, or the name of one")
                  : root.type === "switch" ? qsTr("Takes the two ways out in turn") : ""
            font.pixelSize: 11
            wrapMode: Text.Wrap
            color: win.c.grey
        }

        // Scroll
        ChoiceRow {
            visible: root.type === "scroll"
            options: [qsTr("Up"), qsTr("Down")]
            current: root.info.direction === "up" ? 0 : 1
            onPicked: index => root.set("direction", index === 0 ? "up" : "down")
        }
        ValueField {
            visible: root.type === "scroll"
            label: qsTr("Steps")
            number: true
            value: root.info.amount || 1
            onEdited: text => root.set("amount", text)
        }

        // Wait
        ValueField {
            visible: root.type === "wait"
            inputName: "wait " + root.blockId
            number: true
            unit: "ms"
            value: root.info.ms || 1
            onEdited: text => root.set("ms", text)
        }
        ValueField {
            visible: root.type === "wait"
            label: qsTr("Plus a random time, up to")
            number: true
            unit: "ms"
            value: root.info.random || 0
            onEdited: text => root.set("random", text)
        }

        Label {
            objectName: "problem " + root.blockId
            Layout.fillWidth: true
            visible: text !== ""
            text: root.info.problem || ""
            font.pixelSize: 11
            wrapMode: Text.Wrap
            color: win.c.grey
        }
    }
}
