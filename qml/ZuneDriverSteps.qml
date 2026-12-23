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
    property string installNote: ""
    property bool installOk: false
    Connections {
        target: zuneDriver
        function onInstallFinished(ok, message) { steps.installOk = ok; steps.installNote = message; steps.refresh() }
    }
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

    Step { n: 2; title: "install the zune driver" }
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
            text: zuneDriver.canInstall
                  ? "Windows gave your " + (steps.st.model || "zune") + " its own media driver; Botched Sync needs WinUSB "
                    + "instead (once per computer). Press the button and say yes when Windows asks to allow changes. "
                    + "When it's done, unplug the Zune and plug it back in. This page checks by itself.\n\n"
                    + "(Afterwards Microsoft's old Zune software won't see the Zune on this computer.)"
                  : "Windows gave your " + (steps.st.model || "zune") + " its own media driver; Botched Sync needs WinUSB. "
                    + "Use Zadig (below): Options > List All Devices, pick the Zune, WinUSB, Replace Driver, then replug."
        }
        Row {
            spacing: 18
            DialogButton {
                visible: zuneDriver.canInstall
                text: zuneDriver.installing ? "installing..." : "install the zune driver"
                primary: true
                enabled: !zuneDriver.installing
                onClicked: { steps.installNote = ""; zuneDriver.installDriver() }
            }
            Text {
                visible: zuneDriver.installing
                anchors.verticalCenter: parent.verticalCenter
                text: "say yes when Windows asks"
                color: theme.dim
                font.pixelSize: 13
            }
        }
        Text {
            visible: steps.installNote !== ""
            width: parent.width
            wrapMode: Text.WordWrap
            color: steps.installOk ? theme.accent : theme.text
            font.pixelSize: 13
            text: steps.installNote
        }
        LinkText {
            text: zuneDriver.canInstall ? "or do it by hand with Zadig" :
                  (library.bundledTool("zadig.exe") !== "" ? "open Zadig" : "download Zadig (zadig.akeo.ie)")
            color: zuneDriver.canInstall ? theme.dim : theme.accent
            font.pixelSize: zuneDriver.canInstall ? 13 : 17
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
            text: "In Zadig: Options > tick \"List All Devices\" (the list is empty without it), pick the Zune, make the box "
                  + "right of the green arrow say WinUSB, press Replace Driver, then unplug and replug the Zune."
                  + (steps.st.detail ? " (now: " + steps.st.detail + ")" : "")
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
