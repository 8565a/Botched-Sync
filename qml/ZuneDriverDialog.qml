// The Windows Zune driver walkthrough on its own (device badge "not showing up?",
// settings > zune). Same checked steps as first-time setup.
import QtQuick

Column {
    id: dlg
    width: parent ? parent.width : 520
    spacing: 16
    Text {
        width: parent.width
        wrapMode: Text.WordWrap
        text: "set up your zune on windows"
        color: theme.text
        font.pixelSize: 26
        font.weight: Font.Light
    }
    ZuneDriverSteps {
        id: walk
        width: parent.width
    }
    Row {
        anchors.right: parent.right
        spacing: 10
        DialogButton {
            text: walk.done ? "done" : "close"
            primary: walk.done
            onClicked: root.closeDialog()
        }
    }
}
