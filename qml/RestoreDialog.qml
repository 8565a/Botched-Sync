// Restore your Zune: install firmware on a Zune 30 or Zune 4/8/16, like the Zune software's
// restore, plus other versions, the recovery program, the bootloader, and
// your own firmware (custom firmware). What may go together and what to warn
// about comes from firmware.plan() (firmwareplan.h); files from firmware.prepare().
import QtQuick

Column {
    id: dlg
    width: parent ? parent.width : 520
    spacing: 14

    readonly property var info: device.info || ({})
    readonly property bool plugged: device.connected
    readonly property bool recovery: plugged && info.recovery === true
    // Which firmware list: "keel" (Zune 30) or "scorpius" (Zune 4/8/16). In
    // recovery mode the Zune can't say, so the user picks.
    property string chosenModel: ""
    readonly property string model: !plugged ? "" : recovery ? chosenModel : (info.firmwareModel || "")
    readonly property bool rightZune: plugged && (model !== "" || recovery)

    // choices
    property string version: firmware.latest
    property bool showTests: false
    property string nkMode: "catalog"          // catalog | custom
    property bool withRecovery: false
    property bool withEboot: false
    property bool advanced: false
    property bool understood: false            // ticked the warnings
    property string customError: ""

    // phase: choose -> getting (download) -> confirm -> restoring -> result
    property string phase: "choose"
    property var result: null

    readonly property var request: ({ version: dlg.version, nk: dlg.nkMode, recovery: dlg.withRecovery, eboot: dlg.withEboot })
    readonly property var plan: (firmware.customPath, firmware.plan(request, dlg.info))
    readonly property var confirmations: plan.confirmations || []
    readonly property bool canGo: plugged && rightZune && info.canRestore === true && !device.busy
                                  && plan.ok === true && (confirmations.length === 0 || understood)
                                  && dlg.model !== ""

    onRequestChanged: { understood = false; if (phase === "confirm") phase = "choose" }
    onModelChanged: {
        if (model === "") return
        firmware.model = model
        version = firmware.latest
        nkMode = "catalog"
        showTests = false
        withEboot = false
        withRecovery = false
    }
    Component.onCompleted: if (model !== "") firmware.model = model

    Connections {
        target: device
        function onRestoreFinished(ok, title, message) {
            dlg.result = { ok: ok, title: title, message: message }
            dlg.phase = "result"
        }
    }
    Connections {
        target: firmware
        function onPrepared() { if (dlg.phase === "getting") dlg.phase = "confirm" }
        function onChanged() { if (dlg.phase === "getting" && firmware.state === "error") dlg.phase = "choose" }
    }

    component Tick: Row {
        id: tick
        property bool checked: false
        property string text: ""
        property color textColor: theme.text
        property real textWidth: 440
        signal toggled()
        spacing: 10
        Rectangle {
            width: 16
            height: 16
            anchors.top: parent.top
            anchors.topMargin: 2
            color: tick.checked ? theme.accent : "transparent"
            border.color: tick.checked ? theme.accent : theme.dim
            border.width: 1
            Text { anchors.centerIn: parent; text: "✓"; visible: tick.checked; color: "#FFFFFF"; font.pixelSize: 12 }
            MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: tick.toggled() }
        }
        Text {
            width: tick.textWidth
            wrapMode: Text.WordWrap
            text: tick.text
            color: tick.textColor
            font.pixelSize: 14
            MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: tick.toggled() }
        }
    }

    Text {
        width: parent.width
        text: dlg.result ? dlg.result.title : "restore your zune"
        color: theme.text
        font.pixelSize: 26
        font.weight: Font.Light
        wrapMode: Text.WordWrap
    }

    // ---- finished ----
    Text {
        visible: dlg.phase === "result"
        width: parent.width
        wrapMode: Text.WordWrap
        text: dlg.result ? dlg.result.message : ""
        color: dlg.result && !dlg.result.ok ? theme.accent : theme.text
        font.pixelSize: 14
        lineHeight: 1.25
    }

    // ---- restoring ----
    Column {
        visible: device.restoring
        width: parent.width
        spacing: 10
        Text {
            width: parent.width
            wrapMode: Text.WordWrap
            text: device.status
            color: theme.accent
            font.pixelSize: 15
        }
        Text {
            width: parent.width
            wrapMode: Text.WordWrap
            text: "Don't unplug the Zune or close Botched Sync. Sending takes under a minute, then the Zune "
                  + "installs and restarts on its own, which can take a few minutes."
            color: theme.dim
            font.pixelSize: 13
        }
    }

    // ---- getting the files ----
    Column {
        visible: dlg.phase === "getting" && !device.restoring
        width: parent.width
        spacing: 10
        Text { width: parent.width; wrapMode: Text.WordWrap; text: firmware.message; color: theme.text; font.pixelSize: 14 }
        Rectangle {
            width: parent.width
            height: 6
            color: theme.faint
            Rectangle {
                width: parent.width * Math.max(0, Math.min(1, firmware.progress))
                height: parent.height
                color: theme.accent
            }
        }
    }

    // ---- last check ----
    Column {
        visible: dlg.phase === "confirm" && !device.restoring
        width: parent.width
        spacing: 10
        Text {
            width: parent.width
            wrapMode: Text.WordWrap
            text: "Ready: " + (dlg.plan.label || "") + ". Restore now? The Zune restarts during the restore. "
                  + "Keep it plugged in until it's back."
            color: theme.accent
            font.pixelSize: 15
        }
    }

    // ---- choosing ----
    Column {
        visible: dlg.phase === "choose" && !device.restoring
        width: parent.width
        spacing: 14

        Text {
            width: parent.width
            wrapMode: Text.WordWrap
            text: "Reinstalls the Zune's own software (its firmware), like the restore in the original Zune software. "
                  + "Use it when the Zune freezes, won't start, or acts up after a drive swap. Firmware comes from "
                  + "a checked list of Microsoft's releases for your Zune and is downloaded the first time it's needed."
            color: theme.text
            font.pixelSize: 14
            lineHeight: 1.25
        }

        ColumnHeader { text: "FIRMWARE" }
        Text {
            width: parent.width
            wrapMode: Text.WordWrap
            text: dlg.nkMode === "custom"
                  ? "your own nk.bin: " + (firmware.customPath !== "" ? firmware.customPath : "none chosen yet")
                  : (dlg.model !== "" ? firmware.modelName + " firmware " : "version ") + dlg.version
                    + (dlg.version === firmware.latest ? " (the latest)" : "")
            color: theme.text
            font.pixelSize: 15
        }
        Flow {   // versions
            visible: dlg.nkMode === "catalog" || dlg.withRecovery || dlg.withEboot
            width: parent.width
            spacing: 14
            Repeater {
                model: firmware.versions
                delegate: LinkText {
                    required property var modelData
                    visible: modelData.retail || dlg.showTests
                    text: modelData.label
                    color: modelData.version === dlg.version ? theme.accent : theme.dim
                    font.pixelSize: 14
                    onClicked: dlg.version = modelData.version
                }
            }
        }
        Text {
            visible: firmware.state === "error"
            width: parent.width
            wrapMode: Text.WordWrap
            text: firmware.message
            color: theme.accent
            font.pixelSize: 13
        }

        LinkText {
            text: dlg.advanced ? "fewer options" : "more options (recovery program, bootloader, custom firmware)..."
            color: theme.dim
            font.pixelSize: 14
            onClicked: dlg.advanced = !dlg.advanced
        }
        Column {
            visible: dlg.advanced
            width: parent.width
            spacing: 12
            Tick {
                textWidth: dlg.width - 30
                checked: dlg.withRecovery
                text: "also reinstall the recovery program (recovery.bin)"
                onToggled: dlg.withRecovery = !dlg.withRecovery
            }
            Tick {
                textWidth: dlg.width - 30
                checked: dlg.withEboot
                text: "also replace the bootloader (eboot.bin). The riskiest part: if it's interrupted, the Zune may "
                      + "not start at all. Only from the list, never your own file."
                textColor: dlg.withEboot ? theme.accent : theme.text
                onToggled: dlg.withEboot = !dlg.withEboot
            }
            Tick {
                visible: firmware.hasTestBuilds
                textWidth: dlg.width - 30
                checked: dlg.showTests
                text: "show Microsoft's test builds (they come with a TEST bootloader, which custom firmware needs)"
                onToggled: {
                    dlg.showTests = !dlg.showTests
                    if (!dlg.showTests && dlg.version.indexOf("test") >= 0) dlg.version = firmware.latest
                }
            }
            Tick {
                visible: firmware.hasTestBuilds
                textWidth: dlg.width - 30
                checked: dlg.nkMode === "custom"
                text: "custom firmware: install my own nk.bin instead (for example a future Rockbox port)"
                onToggled: dlg.nkMode = dlg.nkMode === "custom" ? "catalog" : "custom"
            }
            Row {
                visible: dlg.nkMode === "custom"
                spacing: 18
                LinkText {
                    text: firmware.customPath === "" ? "choose nk.bin..." : "choose a different file..."
                    color: theme.accent
                    font.pixelSize: 14
                    onClicked: {
                        const path = background.pickFile("choose your nk.bin", "Zune firmware (*.bin);;All files (*)")
                        if (path !== "") dlg.customError = firmware.useCustom(path)
                    }
                }
            }
            Text {
                visible: dlg.customError !== ""
                width: parent.width
                wrapMode: Text.WordWrap
                text: dlg.customError
                color: theme.accent
                font.pixelSize: 13
            }
            Text {
                visible: dlg.nkMode === "custom" || dlg.showTests
                width: parent.width
                wrapMode: Text.WordWrap
                text: "A Zune with Microsoft's retail bootloader only starts Microsoft's own firmware. To run custom "
                      + "firmware, first restore a test build with \"replace the bootloader\" and \"recovery program\" "
                      + "ticked; after that your own nk.bin will start. You can go back to retail the same way."
                color: theme.dim
                font.pixelSize: 13
                lineHeight: 1.2
            }
        }

        ColumnHeader { text: "YOUR ZUNE" }
        Text {
            width: parent.width
            wrapMode: Text.WordWrap
            color: (dlg.plugged && (!dlg.rightZune || dlg.info.canRestore !== true)) ? theme.accent : theme.text
            font.pixelSize: 14
            text: !dlg.plugged ? "Plug in your Zune."
                : dlg.recovery ? "A Zune in recovery mode, ready for a restore."
                : !dlg.rightZune ? "This is a " + (dlg.info.model || "Zune") + ". Restore is for the Zune 30 and the Zune 4, 8 and 16 so far."
                : dlg.info.canRestore !== true ? "This Zune doesn't offer firmware installs over USB."
                : String(dlg.info.name || "zune") + "  ·  " + (dlg.info.model || "") + "  ·  firmware " + (dlg.info.firmware || "?")
                  + ((dlg.info.battery || 0) > 0 ? "  ·  battery " + dlg.info.battery + "%" : "")
        }
        Text {
            visible: !dlg.plugged || dlg.recovery
            width: parent.width
            wrapMode: Text.WordWrap
            text: "Zune won't start? Reset it (hold Back and Up until it restarts), then plug it in. If it shows a "
                  + "maintenance menu, choose USB recovery mode, never format or initialize. It shows up here when ready."
            color: theme.dim
            font.pixelSize: 13
            lineHeight: 1.2
        }
        Text {
            visible: dlg.recovery
            width: parent.width
            wrapMode: Text.WordWrap
            text: "In recovery mode the Zune can't say which model it is. Which one is it?"
            color: theme.text
            font.pixelSize: 14
        }
        Tick {
            textWidth: dlg.width - 30
            visible: dlg.recovery
            checked: dlg.chosenModel === "keel"
            text: "zune 30 (the original, with a hard drive)"
            onToggled: dlg.chosenModel = dlg.chosenModel === "keel" ? "" : "keel"
        }
        Tick {
            textWidth: dlg.width - 30
            visible: dlg.recovery
            checked: dlg.chosenModel === "scorpius"
            text: "zune 4, 8 or 16 (the small flash ones)"
            onToggled: dlg.chosenModel = dlg.chosenModel === "scorpius" ? "" : "scorpius"
        }

        // what will happen
        ColumnHeader { text: "WHAT HAPPENS"; visible: dlg.plugged }
        Text {
            visible: dlg.plugged && (dlg.plan.send || []).length > 0 && dlg.plan.ok === true
            width: parent.width
            wrapMode: Text.WordWrap
            text: "Installs " + dlg.plan.label + "."
                  + ((dlg.plan.send || []).indexOf("eboot.bin") < 0
                     ? " The bootloader isn't touched, so if something goes wrong you can always restore again." : "")
                  + " Songs and videos on the Zune should stay put, and everything is in your collection here anyway."
            color: theme.dim
            font.pixelSize: 13
            lineHeight: 1.2
        }
        Repeater {
            model: dlg.plugged ? (dlg.plan.notes || []) : []
            delegate: Text {
                required property string modelData
                width: dlg.width
                wrapMode: Text.WordWrap
                text: modelData
                color: theme.dim
                font.pixelSize: 13
            }
        }
        Repeater {
            model: dlg.plugged ? (dlg.plan.refusals || []) : []
            delegate: Text {
                required property string modelData
                width: dlg.width
                wrapMode: Text.WordWrap
                text: modelData
                color: theme.accent
                font.pixelSize: 14
            }
        }
        Repeater {
            model: dlg.plugged && dlg.plan.ok === true ? dlg.confirmations : []
            delegate: Text {
                required property string modelData
                width: dlg.width
                wrapMode: Text.WordWrap
                text: "•  " + modelData
                color: theme.text
                font.pixelSize: 14
                lineHeight: 1.2
            }
        }
        Tick {
            textWidth: dlg.width - 30
            visible: dlg.plugged && dlg.plan.ok === true && dlg.confirmations.length > 0
            checked: dlg.understood
            text: "I've read this and want to go ahead"
            onToggled: dlg.understood = !dlg.understood
        }
    }

    Row {
        anchors.right: parent.right
        spacing: 10
        DialogButton {
            visible: (dlg.phase === "choose" || dlg.phase === "confirm") && !device.restoring
            opacity: dlg.canGo ? 1 : 0.4
            text: dlg.phase === "confirm" ? "yes, restore" : "restore"
            primary: true
            onClicked: {
                if (!dlg.canGo) return
                if (dlg.phase === "choose") {
                    dlg.phase = "getting"
                    firmware.prepare(dlg.request, dlg.plan.send)
                    return
                }
                device.restoreFirmware(firmware.files, dlg.plan.expectNk || "", dlg.plan.expectBuild || 0)
            }
        }
        DialogButton {
            visible: !device.restoring
            text: dlg.phase === "result" ? "done" : dlg.phase === "choose" ? "close" : "not now"
            onClicked: {
                if (dlg.phase === "getting") { firmware.cancel(); dlg.phase = "choose"; return }
                if (dlg.phase === "confirm") { dlg.phase = "choose"; return }
                root.closeDialog()
            }
        }
    }
}
