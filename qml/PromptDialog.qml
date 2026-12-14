// Ask for one line of text. dialogData: { title, label, text, confirmText, onAccept(text) }
import QtQuick

Column {
    id: dlg
    readonly property var d: root.dialogData || ({})
    width: parent ? parent.width : 460
    spacing: 18

    function accept() {
        var value = field.text.trim()
        if (value === "") return
        var f = dlg.d.onAccept
        root.closeDialog()
        if (f) f(value)
    }

    Text {
        width: parent.width
        wrapMode: Text.WordWrap
        text: dlg.d.title || ""
        color: theme.text
        font.pixelSize: 26
        font.weight: Font.Light
    }
    EditField {
        id: field
        width: parent.width
        label: dlg.d.label || ""
        text: dlg.d.text || ""
        onSubmitted: dlg.accept()
        Component.onCompleted: input.forceActiveFocus()
    }
    Row {
        anchors.right: parent.right
        spacing: 10
        DialogButton { text: dlg.d.confirmText || "ok"; primary: true; onClicked: dlg.accept() }
        DialogButton { text: "cancel"; onClicked: root.closeDialog() }
    }
}
