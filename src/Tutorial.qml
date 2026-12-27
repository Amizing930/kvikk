import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Helps the user make a first macro. Every step is worked out from the macro itself, so taking
// something out goes back to the step that needs it.
Win {
    id: root
    property bool started: false
    property bool written: false
    property bool played: false
    property var before: []

    readonly property var macro: started ? backend.macros.find(macro => !before.includes(macro.id)) || null : null
    readonly property var chosen: macro && macro.blocks.find(block => block.type === "hotkey" && block.keys !== "") || null
    readonly property string keyProblem: chosen ? backend.hotkeyProblem(backend.macros.findIndex(other => other.id === macro.id), chosen.id, chosen.keys, chosen.app) : ""
    readonly property var hotkey: keyProblem === "" ? chosen : null
    readonly property var textBlock: macro && macro.blocks.find(block => block.type === "text") || null
    readonly property int step: !started ? 0
                                : played ? 6
                                : !macro ? 1
                                : !hotkey ? 2
                                : !textBlock ? 3
                                : !written || textBlock.text === "" ? 4
                                : 5
    // What to light up in the window.
    readonly property string hint: ["", "", "hotkey", "add text", "text", "", ""][step]
    // The start of the text, up to a line break or a number.
    readonly property string expected: textBlock ? textBlock.text.split(/[\n{]/)[0].trim() : ""

    function start() {
        before = backend.macros.map(macro => macro.id)
        written = false
        played = false
        practice.text = ""
        started = true
    }
    function stop() {
        started = false
        backend.tutorial = false
        win.leaveField()
    }

    title: qsTr("tutorial")
    lit: true
    implicitHeight: content.implicitHeight + 34

    onStepChanged: {
        practice.text = ""
        if (step === 5)
            practice.forceActiveFocus()
    }

    // Wait a moment, so the user sees the text appear.
    Timer {
        id: seen
        interval: 900
        onTriggered: if (root.step === 5) { root.played = true; win.leaveField() }
    }

    ColumnLayout {
        id: content
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: 14
        anchors.topMargin: 20
        spacing: 10

        RowLayout {
            Layout.fillWidth: true
            spacing: 12
            Label {
                visible: root.step >= 1 && root.step <= 5
                text: qsTr("%1 of 5").arg(root.step)
                color: win.c.grey
            }
            Label {
                objectName: "tutorialText"
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: win.c.fg
                text: {
                    switch (root.step) {
                    case 0: return qsTr("New to Kvikk? Make a macro that types for you. It takes a minute.")
                    case 1: return qsTr("Click New macro on the left.")
                    case 2: return root.keyProblem ? root.keyProblem + " " + qsTr("Click it and press another key.")
                                   : qsTr("Click Choose a hotkey, then press a key, like F6.")
                    case 3: return qsTr("Click text at the top. It's added after the hotkey.")
                    case 4: return qsTr("Click the text block and write something, like your name.")
                    case 5: return !backend.on || !root.macro.enabled ? qsTr("Your macro is off. Turn it on first.")
                                   : root.macro.problem ? root.macro.problem
                                   : qsTr("Press %1. Your macro types in the box below.").arg(root.hotkey.keys)
                    }
                    return qsTr("It works! Use it in any app, also when this window is closed. %1 stops every macro.").arg("Ctrl+Alt+Escape")
                }
            }
            PlainButton {
                objectName: "tutorialSkip"
                visible: root.step < 6
                text: qsTr("Skip")
                onClicked: root.stop()
            }
            PlainButton {
                objectName: "tutorialNext"
                // Keeps its place when it's not needed, or Skip would move under the pointer.
                readonly property bool needed: root.step === 0 || root.step === 4 || root.step === 6
                enabled: needed && (root.step !== 4 || root.textBlock.text !== "")
                opacity: !needed ? 0 : enabled ? 1 : 0.35
                filled: true
                text: root.step === 0 ? qsTr("Start") : root.step === 6 ? qsTr("Done") : qsTr("Next")
                onClicked: root.step === 0 ? root.start() : root.step === 4 ? root.written = true : root.stop()
            }
        }

        Rectangle {
            Layout.fillWidth: true
            visible: root.step === 5
            implicitHeight: 38
            color: win.c.bg
            border.width: 2
            border.color: practice.activeFocus ? win.c.fg : win.c.line
            TextInput {
                id: practice
                objectName: "practice"
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.margins: 12
                anchors.verticalCenter: parent.verticalCenter
                clip: true
                color: win.c.fg
                selectionColor: win.c.fg
                selectedTextColor: win.c.bg
                selectByMouse: true
                onTextChanged: if (text !== "" && text.includes(root.expected)) seen.restart()
                Keys.onEscapePressed: win.leaveField()
            }
            Label {
                anchors.left: parent.left
                anchors.leftMargin: 12
                anchors.verticalCenter: parent.verticalCenter
                visible: practice.text === ""
                text: practice.activeFocus ? "" : qsTr("Click here first")
                color: win.c.grey
            }
        }
    }
}
