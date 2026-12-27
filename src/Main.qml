import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import QtQuick.Shapes

ApplicationWindow {
    id: win
    width: 1180
    height: 740
    minimumWidth: 720
    minimumHeight: 520
    visible: !startHidden
    title: "Kvikk"
    onClosing: backend.windowClosed()
    color: c.bg

    // Same colors as aava9.com.
    readonly property var looks: ({
        dark: { bg: "#000000", fg: "#ffffff", text: "#c1c1c1", grey: "#888888", line: "#666666", dim: "#333333" },
        light: { bg: "#ffffff", fg: "#000000", text: "#333333", grey: "#707070", line: "#888888", dim: "#cccccc" },
        green: { bg: "#010a04", fg: "#8dffa8", text: "#55d978", grey: "#3f9f5a", line: "#2f7d45", dim: "#16401f" },
        amber: { bg: "#0b0600", fg: "#ffc658", text: "#e3a033", grey: "#ad7722", line: "#8a5f1c", dim: "#47300c" },
        blue: { bg: "#00060f", fg: "#d6eaff", text: "#93c0f2", grey: "#6593ca", line: "#456e9c", dim: "#1c3350" },
        pink: { bg: "#0d0208", fg: "#ffd6e9", text: "#f297c2", grey: "#c56c97", line: "#94506f", dim: "#4a1c34" }
    })
    readonly property var c: looks[backend.look] || looks.dark

    Material.theme: backend.look === "light" ? Material.Light : Material.Dark
    Material.accent: c.fg
    Material.background: c.bg
    Material.foreground: c.fg

    property int current: backend.macros.length > 0 ? 0 : -1
    readonly property var macro: backend.macros[current] || null
    readonly property var blocks: macro ? macro.blocks : []
    // Only updated when blocks are added or removed, so editing a value doesn't rebuild the blocks
    // and lose the cursor.
    property var ids: []
    property int selected: 0
    property var activeIds: []

    readonly property var groups: [
        { label: qsTr("start"), types: ["hotkey", "typed"] },
        { label: qsTr("do"), types: ["key", "text", "click", "move", "scroll", "recording", "pattern", "notify"] },
        { label: qsTr("look"), types: ["color", "words"] },
        { label: qsTr("steer"), types: ["wait", "number", "if", "switch"] }
    ]
    readonly property var types: ["hotkey", "key", "text", "click", "move", "scroll", "wait", "recording", "color"]
    function typeLabel(type) {
        switch (type) {
        case "hotkey": return qsTr("Hotkey")
        case "typed": return qsTr("Typed word")
        case "key": return qsTr("Key")
        case "text": return qsTr("Text")
        case "click": return qsTr("Click")
        case "move": return qsTr("Move mouse")
        case "scroll": return qsTr("Scroll")
        case "wait": return qsTr("Wait")
        case "recording": return qsTr("Recording")
        case "pattern": return qsTr("Show twice")
        case "color": return qsTr("Find color")
        case "words": return qsTr("Find text")
        case "notify": return qsTr("Message")
        case "number": return qsTr("Number")
        case "if": return qsTr("If")
        case "switch": return qsTr("Switch")
        }
        return ""
    }
    function blockById(id) {
        for (const block of blocks)
            if (block.id === id)
                return block
        return ({})
    }
    onBlocksChanged: {
        const now = blocks.map(block => block.id)
        if (now.join() !== ids.join())
            ids = now
        if (now.indexOf(selected) < 0)
            selected = 0
    }

    // Set here and not bound, because a binding would move the cursor on every keystroke.
    function pick(index) {
        leaveField()
        ids = []
        current = Math.min(index, backend.macros.length - 1)
        ids = blocks.map(block => block.id)
        nameField.text = macro ? macro.name : ""
        selected = blocks.length > 0 ? blocks[blocks.length - 1].id : 0
        fit()
    }
    function add() { pick(backend.add()) }
    function leaveField() { canvas.forceActiveFocus() }
    // After the selected block, or else the last one.
    function addBlock(type) {
        if (!macro)
            return
        const after = selected || (ids.length > 0 ? ids[ids.length - 1] : 0)
        selected = backend.insertBlock(current, type, after)
        reveal(blockById(selected))
    }

    // Zooms around a point on the canvas.
    function zoomAt(x, y, factor) {
        const scale = Math.max(0.3, Math.min(1.5, world.scale * factor))
        world.x = x - (x - world.x) * scale / world.scale
        world.y = y - (y - world.y) * scale / world.scale
        world.scale = scale
    }
    function fit() {
        if (blocks.length === 0)
            return
        let left = Infinity, top = Infinity, right = -Infinity, bottom = -Infinity
        for (const block of blocks) {
            const item = items[block.id]
            left = Math.min(left, block.x)
            top = Math.min(top, block.y - 10)
            for (const next of [blockById(block.next), blockById(block.other)])
                if (next.id && next.x < block.x + 240)
                    top = Math.min(top, block.y - 100)
            right = Math.max(right, block.x + 240)
            bottom = Math.max(bottom, block.y + (item ? item.height : 260))
        }
        world.scale = Math.max(0.3, Math.min(1, (canvas.width - 80) / (right - left), (canvas.height - 80) / (bottom - top)))
        world.x = Math.max(40, (canvas.width - (right - left) * world.scale) / 2) - left * world.scale
        world.y = 40 - top * world.scale
    }
    function reveal(block) {
        const right = world.x + (block.x + 260) * world.scale, bottom = world.y + (block.y + 300) * world.scale
        if (right > canvas.width || bottom > canvas.height || world.x + block.x * world.scale < 0)
            fit()
    }

    // Block items by id, for the wires.
    property var items: ({})
    // The wire being dragged, in canvas coordinates.
    property int wireFrom: 0
    property bool wireOther: false
    property point wireTo
    property point wireStart
    property point dropAt
    function startWire(from, other, at) { wireFrom = from; wireOther = other; wireStart = at; wireTo = at }
    function moveWire(at) { wireTo = at }
    function endWire(at) {
        const from = wireFrom
        wireFrom = 0
        if (Math.abs(at.x - wireStart.x) + Math.abs(at.y - wireStart.y) < 12)
            return
        for (const id of ids) {
            const item = items[id]
            if (item && at.x > item.x - 24 && at.x < item.x + item.width && at.y > item.y - 12 && at.y < item.y + item.height) {
                backend.connectBlocks(current, from, id, wireOther)
                // Leave room for wires that loop back above the blocks.
                if (item.x < items[from].x + items[from].width && world.y + (Math.min(item.y, items[from].y) - 100) * world.scale < 0)
                    fit()
                return
            }
        }
        // Dropped on empty canvas: ask which block to add.
        dropAt = at
        addMenu.from = from
        addMenu.popup(canvas, world.x + at.x * world.scale, world.y + at.y * world.scale)
    }

    Component.onCompleted: pick(current)

    Shortcut { sequence: "F1"; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "Ctrl+N"; onActivated: win.add() }
    Shortcut { sequence: "Ctrl+D"; enabled: win.macro !== null; onActivated: removeDialog.open() }
    Shortcut { sequence: "Ctrl+M"; onActivated: backend.on = !backend.on }
    Shortcut { sequence: "Ctrl+Up"; enabled: win.current > 0; onActivated: win.pick(win.current - 1) }
    Shortcut { sequence: "Ctrl+Down"; enabled: win.current < backend.macros.length - 1; onActivated: win.pick(win.current + 1) }
    Shortcut { sequence: "Ctrl+Z"; onActivated: backend.undo(win.current) }
    Shortcut { sequence: "Ctrl+Shift+Z"; onActivated: backend.redo(win.current) }
    Shortcut { sequence: "Ctrl+0"; onActivated: win.fit() }
    Shortcut { sequence: "Ctrl+Q"; onActivated: Qt.quit() }
    Shortcut { sequence: "Ctrl+W"; onActivated: win.close() }

    // Highlights the playing blocks. Only runs while something plays.
    FrameAnimation {
        running: backend.playing && win.visible
        onTriggered: {
            const now = backend.activeBlocks(win.current)
            if (now.join() !== win.activeIds.join())
                win.activeIds = now
        }
        onRunningChanged: if (!running) win.activeIds = []
    }

    // One wire for each output.
    component BlockWire: Wire {
        id: wire
        required property int blockId
        property bool other: false
        readonly property var info: win.blockById(blockId)
        readonly property var source: win.items[blockId] || null
        readonly property int next: (other ? info.branches && info.other : info.next) || 0
        readonly property var target: win.items[next] || null
        visible: source !== null && target !== null
        fromX: source ? source.x + source.width : 0
        fromY: source ? source.y + (other ? source.otherY : source.portY) : 0
        toX: target ? target.x : 0
        toY: target ? target.y + target.portY : 0

        // Removes the wire.
        Rectangle {
            x: (wire.fromX + wire.toX) / 2 - 8
            y: (wire.fromY + wire.toY) / 2 + wire.rise * 0.75 - 8
            width: 16
            height: 16
            color: win.c.bg
            border.width: 2
            border.color: cut.containsMouse ? win.c.fg : win.c.dim
            Label { anchors.centerIn: parent; text: "×"; font.pixelSize: 11; color: win.c.grey }
            MouseArea {
                id: cut
                objectName: (wire.other ? "cut other " : "cut ") + wire.blockId
                anchors.fill: parent
                anchors.margins: -4
                hoverEnabled: true
                onClicked: backend.connectBlocks(win.current, wire.blockId, 0, wire.other)
            }
        }
    }

    Item {
        anchors.fill: parent
        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            RowLayout {
                Layout.fillWidth: true
                Layout.preferredHeight: 44
                Layout.leftMargin: 20
                Layout.rightMargin: 20
                spacing: 10
                Logo { implicitWidth: 20; implicitHeight: 20 }
                Label { text: "kvikk"; font.bold: true; color: win.c.fg }
                Item { Layout.fillWidth: true }
                PlainButton { text: qsTr("undo"); enabled: win.macro ? win.macro.canUndo : false; onClicked: backend.undo(win.current) }
                PlainButton { text: qsTr("redo"); enabled: win.macro ? win.macro.canRedo : false; onClicked: backend.redo(win.current) }
                PlainButton { text: qsTr("show all"); enabled: win.macro !== null; onClicked: win.fit() }
                PlainButton { text: qsTr("help"); onClicked: help.open() }
            }

            Label {
                objectName: "problem"
                Layout.fillWidth: true
                Layout.leftMargin: 12
                Layout.rightMargin: 12
                Layout.bottomMargin: 18
                visible: text !== ""
                text: backend.problem
                wrapMode: Text.Wrap
                padding: 10
                color: win.c.bg
                background: Rectangle { color: win.c.fg }
            }
            PlainButton {
                objectName: "allowKeyboard"
                Layout.leftMargin: 12
                Layout.bottomMargin: 18
                visible: backend.needsPermission || backend.needsScreen
                filled: true
                text: qsTr("Allow")
                onClicked: backend.needsPermission ? backend.allowKeyboard() : backend.allowScreen()
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.margins: 12
                Layout.topMargin: 10
                spacing: 12

                Win {
                    title: qsTr("macros")
                    Layout.preferredWidth: 236
                    Layout.fillHeight: true

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 14
                        anchors.topMargin: 20
                        spacing: 10

                        RowLayout {
                            Layout.fillWidth: true
                            Label {
                                Layout.fillWidth: true
                                text: qsTr("All macros")
                                color: win.c.text
                                elide: Text.ElideRight
                            }
                            OnOff { objectName: "onSwitch"; on: backend.on; onToggled: on => backend.on = on }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            Label {
                                Layout.fillWidth: true
                                text: qsTr("Start at login")
                                color: win.c.text
                                elide: Text.ElideRight
                            }
                            OnOff { objectName: "loginSwitch"; on: autostart.on; onToggled: on => autostart.on = on }
                        }
                        Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: win.c.dim }

                        ListView {
                            id: list
                            objectName: "list"
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            clip: true
                            // A number as model, so typing a name doesn't rebuild the list.
                            model: backend.macros.length
                            currentIndex: win.current
                            delegate: Rectangle {
                                id: row
                                required property int index
                                readonly property var entry: backend.macros[index] || ({})
                                readonly property bool here: index === win.current
                                width: ListView.view.width
                                height: 54
                                color: here ? win.c.fg : "transparent"
                                opacity: entry.enabled && backend.on ? 1 : 0.5
                                Column {
                                    anchors.verticalCenter: parent.verticalCenter
                                    x: 10
                                    width: parent.width - 20
                                    Label {
                                        width: parent.width
                                        text: row.entry.name || ""
                                        font.bold: true
                                        color: row.here ? win.c.bg : win.c.fg
                                        elide: Text.ElideRight
                                    }
                                    Label {
                                        width: parent.width
                                        text: row.entry.playing ? qsTr("Playing") : (row.entry.keys || qsTr("No hotkey"))
                                        font.pixelSize: 12
                                        color: row.here ? win.c.bg : win.c.grey
                                        elide: Text.ElideRight
                                    }
                                }
                                MouseArea { anchors.fill: parent; onClicked: win.pick(row.index) }
                            }
                        }

                        PlainButton {
                            objectName: "stopButton"
                            Layout.fillWidth: true
                            visible: backend.playing
                            text: qsTr("Stop everything")
                            onClicked: backend.stopAll()
                        }
                        PlainButton {
                            objectName: "addButton"
                            Layout.fillWidth: true
                            filled: true
                            text: qsTr("New macro")
                            onClicked: win.add()
                        }
                        // Color themes
                        Row {
                            Layout.alignment: Qt.AlignHCenter
                            spacing: 8
                            Repeater {
                                model: Object.keys(win.looks)
                                delegate: Rectangle {
                                    required property string modelData
                                    objectName: "look " + modelData
                                    width: 22
                                    height: 22
                                    color: win.looks[modelData].bg
                                    border.width: 2
                                    border.color: backend.look === modelData ? win.c.fg : win.c.dim
                                    Rectangle { anchors.centerIn: parent; width: 8; height: 8; color: win.looks[parent.modelData].fg }
                                    MouseArea { anchors.fill: parent; onClicked: backend.look = parent.modelData }
                                }
                            }
                        }
                    }
                }

                Win {
                    title: qsTr("blocks")
                    Layout.fillWidth: true
                    Layout.fillHeight: true

                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 2
                    anchors.topMargin: 18
                    spacing: 0

                    RowLayout {
                        Layout.fillWidth: true
                        Layout.leftMargin: 14
                        Layout.rightMargin: 14
                        spacing: 12
                        visible: win.macro !== null
                        Rectangle {
                            Layout.fillWidth: true
                            implicitHeight: 38
                            color: win.c.bg
                            border.width: 2
                            border.color: nameField.activeFocus ? win.c.fg : win.c.line
                            TextInput {
                                id: nameField
                                objectName: "nameField"
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.margins: 12
                                anchors.verticalCenter: parent.verticalCenter
                                clip: true
                                font.bold: true
                                color: win.c.fg
                                selectionColor: win.c.fg
                                selectedTextColor: win.c.bg
                                selectByMouse: true
                                onTextEdited: backend.rename(win.current, text)
                                onAccepted: win.leaveField()
                                Keys.onEscapePressed: win.leaveField()
                            }
                        }
                        PlainButton {
                            objectName: "tryButton"
                            readonly property int trying: win.macro ? win.macro.trying : 0
                            text: trying === 2 ? qsTr("Stop") : trying === 1 ? qsTr("Cancel") : qsTr("Try it")
                            enabled: trying > 0 || (win.macro !== null && win.macro.canTry)
                            onClicked: {
                                win.leaveField()
                                trying > 0 ? backend.stopTrying() : backend.tryIt(win.current)
                            }
                        }
                        PlainButton { text: qsTr("Delete"); onClicked: removeDialog.open() }
                        OnOff {
                            objectName: "enabledSwitch"
                            on: win.macro ? win.macro.enabled : false
                            onToggled: on => backend.enable(win.current, on)
                        }
                    }

                    // All block types. A click adds one after the selected block.
                    Flow {
                        Layout.fillWidth: true
                        Layout.margins: 14
                        Layout.topMargin: 12
                        Layout.bottomMargin: 10
                        spacing: 14
                        visible: win.macro !== null
                        Repeater {
                            model: win.groups
                            delegate: Flow {
                                id: group
                                required property var modelData
                                // As wide as one row, or wrapped in a narrow window.
                                width: {
                                    let row = groupLabel.width
                                    for (let i = 0; i < chips.count; ++i)
                                        row += spacing + (chips.itemAt(i)?.width ?? 0)
                                    return Math.min(row, parent.width)
                                }
                                spacing: 4
                                Label {
                                    id: groupLabel
                                    height: 28
                                    rightPadding: 4
                                    verticalAlignment: Text.AlignVCenter
                                    text: group.modelData.label
                                    font.pixelSize: 12
                                    color: win.c.grey
                                }
                                Repeater {
                                    id: chips
                                    model: group.modelData.types
                                    delegate: Rectangle {
                                        id: chip
                                        required property string modelData
                                        objectName: "add " + modelData
                                        width: chipLabel.implicitWidth + 16
                                        height: 28
                                        color: chipMouse.containsMouse ? win.c.fg : win.c.bg
                                        border.width: 2
                                        border.color: chipMouse.containsMouse || tutorial.hint === "add " + chip.modelData ? win.c.fg : win.c.dim
                                        Label {
                                            id: chipLabel
                                            anchors.centerIn: parent
                                            text: win.typeLabel(chip.modelData).toLowerCase()
                                            font.pixelSize: 12
                                            color: chipMouse.containsMouse ? win.c.bg : win.c.fg
                                        }
                                        MouseArea { id: chipMouse; anchors.fill: parent; hoverEnabled: true; onClicked: { win.leaveField(); win.addBlock(chip.modelData) } }
                                    }
                                }
                            }
                        }
                    }
                    Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: win.c.dim }

                    Item {
                        id: canvas
                        objectName: "canvas"
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        Keys.onDeletePressed: if (win.selected) backend.removeBlock(win.current, win.selected)
                        Keys.onPressed: event => {
                            const index = event.key - Qt.Key_1
                            if (event.modifiers === Qt.NoModifier && index >= 0 && index < win.types.length) {
                                event.accepted = true
                                win.addBlock(win.types[index])
                            }
                        }
                        // The first size is wrong, so keep fitting until the user moves something.
                        property bool touched: false
                        onWidthChanged: if (!touched) win.fit()
                        onHeightChanged: if (!touched) win.fit()

                        MouseArea {
                            anchors.fill: parent
                            property point last
                            cursorShape: pressed ? Qt.ClosedHandCursor : Qt.ArrowCursor
                            onPressed: mouse => { win.leaveField(); canvas.touched = true; last = Qt.point(mouse.x, mouse.y); win.selected = 0 }
                            onPositionChanged: mouse => {
                                world.x += mouse.x - last.x
                                world.y += mouse.y - last.y
                                last = Qt.point(mouse.x, mouse.y)
                            }
                            onWheel: wheel => {
                                canvas.touched = true
                                // Touchpad scrolling pans, a mouse wheel zooms.
                                const pad = wheel.pixelDelta.x !== 0 || wheel.pixelDelta.y !== 0
                                if (pad && !(wheel.modifiers & Qt.ControlModifier)) {
                                    world.x += wheel.pixelDelta.x
                                    world.y += wheel.pixelDelta.y
                                } else {
                                    win.zoomAt(wheel.x, wheel.y, Math.pow(1.0015, wheel.angleDelta.y))
                                }
                            }
                        }

                        Item {
                            id: world
                            transformOrigin: Item.TopLeft

                            Repeater {
                                model: win.ids
                                delegate: BlockWire { required property int modelData; blockId: modelData }
                            }
                            Repeater {
                                model: win.ids
                                delegate: BlockWire { required property int modelData; blockId: modelData; other: true }
                            }
                            Repeater {
                                model: win.ids
                                delegate: MacroBlock {
                                    required property int modelData
                                    blockId: modelData
                                }
                                onItemAdded: (index, item) => { win.items[item.blockId] = item; win.items = Object.assign({}, win.items) }
                                onItemRemoved: (index, item) => {
                                    // New blocks can be created before the old ones are gone.
                                    if (win.items[item.blockId] === item) {
                                        delete win.items[item.blockId]
                                        win.items = Object.assign({}, win.items)
                                    }
                                }
                            }
                            Wire {
                                readonly property var source: win.items[win.wireFrom] || null
                                visible: source !== null
                                fromX: source ? source.x + source.width : 0
                                fromY: source ? source.y + (win.wireOther ? source.otherY : source.portY) : 0
                                toX: win.wireTo.x
                                toY: win.wireTo.y
                                z: 5
                            }
                        }

                        Image {
                            anchors.horizontalCenter: parent.horizontalCenter
                            y: parent.height / 2 - 220
                            width: 180
                            height: 180
                            source: backend.logo(win.c.fg)
                            sourceSize: Qt.size(360, 360)
                            visible: win.macro === null
                        }
                        Label {
                            anchors.centerIn: parent
                            width: parent.width - 64
                            visible: win.macro === null && !backend.tutorial
                            text: qsTr("Press Ctrl+N to make your first macro")
                            horizontalAlignment: Text.AlignHCenter
                            wrapMode: Text.Wrap
                            color: win.c.grey
                        }
                    }

                    Label {
                        objectName: "status"
                        Layout.fillWidth: true
                        visible: win.macro !== null
                        padding: 10
                        leftPadding: 14
                        text: win.macro && win.macro.trying === 1 ? qsTr("Go to your app. It plays once, 3 seconds after you leave this window.")
                              : win.macro && win.macro.problem ? win.macro.problem
                              : qsTr("Ready. %1 stops every macro.").arg("Ctrl+Alt+Escape")
                        elide: Text.ElideRight
                        color: win.c.grey
                    }
                }
                }
            }

            Tutorial {
                id: tutorial
                Layout.fillWidth: true
                Layout.margins: 12
                Layout.topMargin: 6
                visible: backend.tutorial
            }
        }
    }

    Menu {
        id: addMenu
        objectName: "addMenu"
        property int from: 0
        background: Rectangle { implicitWidth: 190; color: win.c.bg; border.width: 2; border.color: win.c.fg }
        Repeater {
            model: win.groups[1].types.concat(win.groups[2].types, win.groups[3].types)
            delegate: MenuItem {
                id: choice
                required property string modelData
                height: 32
                text: win.typeLabel(modelData).toLowerCase()
                contentItem: Label { text: choice.text; color: choice.highlighted ? win.c.bg : win.c.fg; verticalAlignment: Text.AlignVCenter }
                background: Rectangle { x: 2; width: choice.width - 4; color: choice.highlighted ? win.c.fg : "transparent" }
                onTriggered: win.selected = backend.dropBlock(win.current, modelData, win.dropAt.x, win.dropAt.y - 26, addMenu.from, win.wireOther)
            }
        }
    }

    Dialog {
        id: removeDialog
        objectName: "removeDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        background: Rectangle {
            color: win.c.bg
            border.width: 2
            border.color: win.c.fg
        }
        footer: DialogButtonBox {
            standardButtons: DialogButtonBox.Yes | DialogButtonBox.Cancel
            background: Item {}
        }
        onAccepted: { backend.remove(win.current); win.pick(Math.min(win.current, backend.macros.length - 1)) }
        Item {
            implicitWidth: 320
            implicitHeight: question.implicitHeight
            Label {
                id: question
                anchors.left: parent.left
                anchors.right: parent.right
                text: qsTr("Delete \"%1\"?").arg(win.macro ? win.macro.name : "")
                wrapMode: Text.Wrap
            }
        }
    }

    Popup {
        id: help
        objectName: "help"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        padding: 24
        background: Rectangle {
            color: win.c.bg
            border.width: 2
            border.color: win.c.fg
        }

        ColumnLayout {
            spacing: 8

            Repeater {
                model: [
                    { keys: qsTr("Drag a square end"), action: qsTr("Connect to a block, or back to loop") },
                    { keys: qsTr("Drag the background"), action: qsTr("Look around") },
                    { keys: qsTr("Mouse wheel"), action: qsTr("Zoom") },
                    { keys: "1 – 9", action: qsTr("Add a block after the picked one") },
                    { keys: "Delete", action: qsTr("Take out the picked block") },
                    { keys: "Ctrl+Z / Ctrl+Shift+Z", action: qsTr("Undo and redo") },
                    { keys: "Ctrl+0", action: qsTr("Show all blocks") },
                    { keys: "", action: "" },
                    { keys: "Ctrl+N", action: qsTr("New macro") },
                    { keys: "Ctrl+D", action: qsTr("Delete the macro") },
                    { keys: "Ctrl+Up / Down", action: qsTr("Go to another macro") },
                    { keys: "Ctrl+M", action: qsTr("Turn all macros on or off") },
                    { keys: "Ctrl+Alt+Escape", action: qsTr("Stop every macro, from anywhere") },
                    { keys: "F1", action: qsTr("Show or hide this help") },
                    { keys: "Ctrl+W", action: qsTr("Close the window, macros keep working") },
                    { keys: "Ctrl+Q", action: qsTr("Quit, and stop every macro") }
                ]
                delegate: RowLayout {
                    required property var modelData
                    spacing: 24
                    Label {
                        Layout.preferredWidth: 190
                        text: modelData.keys
                        color: win.c.fg
                        font.bold: true
                    }
                    Label { text: modelData.action }
                }
            }
            PlainButton {
                objectName: "tutorialAgain"
                Layout.topMargin: 8
                Layout.leftMargin: -6
                text: qsTr("Show the tutorial")
                onClicked: { help.close(); backend.tutorial = true; tutorial.start() }
            }
        }
    }
}
