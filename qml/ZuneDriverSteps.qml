// Windows Zune driver walkthrough: one step at a time, each checked before the
// next opens. Used in first-time setup and from the device page ("set up the
// Zune driver") when a Zune isn't showing up.
//   1. plug in the Zune            (checked: it's on USB)
//   2. switch it to WinUSB (Zadig) (checked: Botched Sync can open it)
//   3. it connects                 (checked: the Zune signs in)
// done goes true when all three pass.
import QtQuick

Column {
    id: steps
    spacing: 14
    property bool active: visible       // checks every 2 s while shown
    property var st: ({})               // zuneDriver.check()
    property bool zadigOpened: false
    readonly property bool plugged: st.plugged === true
    readonly property bool driverOk: st.driverOk === true || device.connected
    readonly property bool connectedOk: device.connected && device.info.authOk === true
    readonly property int stage: !plugged && !device.connected ? 1 : !driverOk ? 2 : !connectedOk ? 3 : 4
    readonly property bool done: stage === 4

    function refresh() { st = zuneDriver.check() }
    Timer {
        interval: 2000
        repeat: true
        running: steps.active && !steps.done
        triggeredOnStart: true
        onTriggered: steps.refresh()
    }

    component Step: Row {
        id: row
        property int n: 1
        property string title
        readonly property bool isDone: steps.stage > n
        readonly property bool isNow: steps.stage === n
        spacing: 12
        Text {
            width: 26
            text: row.isDone ? "✓" : String(row.n)
            color: row.isDone ? theme.accent : row.isNow ? theme.text : theme.faint
            font.pixelSize: 20
            font.bold: row.isDone
        }
        Text {
            text: row.title
            color: row.isNow ? theme.text : row.isDone ? theme.dim : theme.faint
            font.pixelSize: 18
        }
    }

    Step { n: 1; title: "plug in your zune" }
    Text {
        visible: steps.stage === 1
        x: 38
        width: steps.width - 38
        wrapMode: Text.WordWrap
        color: theme.dim
        font.pixelSize: 14
        text: "Connect the Zune to this computer with its USB cable and wait for its screen to show it's connected. "
              + "This page notices by itself. If nothing happens, try another USB port or cable."
    }

    Step { n: 2; title: "give it the WinUSB driver" }
    Column {
        visible: steps.stage === 2
        x: 38
        width: steps.width - 38
        spacing: 10
        Text {
            width: parent.width
            wrapMode: Text.WordWrap
            color: theme.dim
            font.pixelSize: 14
            text: "Windows gave your " + (steps.st.model || "zune") + " its own media driver, and Botched Sync needs WinUSB "
                  + "instead. A free tool called Zadig swaps it (once per computer):\n\n"
                  + "a. Open Zadig (below) and say yes when Windows asks.\n"
                  + "b. Open its Options menu and tick \"List All Devices\". Without it the list is empty.\n"
                  + "c. Pick your Zune in the drop-down (\"Zune\" or its name).\n"
                  + "d. The box right of the green arrow must say WinUSB. Press \"Replace Driver\" and wait for \"successfully\".\n"
                  + "e. Unplug the Zune and plug it back in.\n\n"
                  + "This page checks by itself and moves on when it's done. (Microsoft's old Zune software won't see "
                  + "the Zune on this computer afterwards.)"
        }
        LinkText {
            text: library.bundledTool("zadig.exe") !== "" ? "open Zadig" : "download Zadig (zadig.akeo.ie)"
            color: theme.accent
            font.pixelSize: 17
            onClicked: {
                steps.zadigOpened = true
                Qt.openUrlExternally(library.bundledTool("zadig.exe") !== "" ? library.bundledTool("zadig.exe")
                                                                             : "https://zadig.akeo.ie/")
            }
        }
        Text {
            visible: steps.zadigOpened
            width: parent.width
            wrapMode: Text.WordWrap
            color: theme.faint
            font.pixelSize: 12
            text: "Still waiting: the Zune isn't on WinUSB yet" + (steps.st.detail ? " (" + steps.st.detail + ")" : "")
                  + ". Did you tick Options > List All Devices, pick the Zune, and unplug and replug it after?"
        }
    }

    Step { n: 3; title: "connect" }
    Text {
        visible: steps.stage === 3
        x: 38
        width: steps.width - 38
        wrapMode: Text.WordWrap
        color: theme.dim
        font.pixelSize: 14
        text: steps.st.keyOk === false
              ? "The driver is right. Botched Sync still needs the Zune sign-in key; it downloads it by itself when it's online. "
                + "Check the internet connection, then unplug the Zune and plug it back in."
              : device.connected && device.info.authOk === false
                ? "The Zune is talking but didn't accept the sign-in: unplug it and plug it back in."
                : "The driver is right. Connecting to the Zune... (unplug it and plug it back in if this takes more than a minute)"
    }

    Step { n: 4; title: device.connected ? (device.info.name || "your zune") + " is connected" : "done" }
    Text {
        visible: steps.done
        x: 38
        width: steps.width - 38
        wrapMode: Text.WordWrap
        color: theme.accent
        font.pixelSize: 14
        text: "All set. You won't need to do this again on this computer."
    }
}
