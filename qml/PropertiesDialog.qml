// File properties. dialogData comes from library.fileInfo(): { title, rows: [{label, value}] }
import QtQuick

Column {
    id: dlg
    readonly property var d: root.dialogData || ({})
    width: parent ? parent.width : 520
    spacing: 16

    Text {
        width: parent.width
        wrapMode: Text.WordWrap
        text: dlg.d.title || "properties"
        color: theme.text
        font.pixelSize: 26
        font.weight: Font.Light
    }
    Column {
        width: parent.width
        spacing: 6
        Repeater {
            model: dlg.d.rows || []
            Row {
                required property var modelData
                width: dlg.width
                spacing: 14
                Text {
                    width: 110
                    text: modelData.label
                    color: theme.dim
                    font.pixelSize: 13
                }
                TextEdit {
                    width: dlg.width - 124
                    text: modelData.value
                    readOnly: true
                    selectByMouse: true
                    wrapMode: TextEdit.WrapAnywhere
                    color: theme.text
                    selectionColor: theme.accent
                    font.pixelSize: 13
                }
            }
        }
    }
    DialogButton {
        anchors.right: parent.right
        text: "close"
        primary: true
        onClicked: root.closeDialog()
    }
}
