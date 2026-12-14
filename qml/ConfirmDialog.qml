// Question or message. dialogData: { title, message, confirmText, cancelText, onConfirm }
// cancelText "" hides the cancel button.
import QtQuick

Column {
    id: dlg
    readonly property var d: root.dialogData || ({})
    width: parent ? parent.width : 460
    spacing: 18

    Text {
        width: parent.width
        wrapMode: Text.WordWrap
        text: dlg.d.title || ""
        color: theme.text
        font.pixelSize: 26
        font.weight: Font.Light
    }
    Text {
        width: parent.width
        wrapMode: Text.WordWrap
        visible: text !== ""
        text: dlg.d.message || ""
        color: theme.text
        font.pixelSize: 14
        lineHeight: 1.25
    }
    Row {
        anchors.right: parent.right
        spacing: 10
        DialogButton {
            text: dlg.d.confirmText || "ok"
            primary: true
            onClicked: {
                var f = dlg.d.onConfirm
                root.closeDialog()
                if (f) f()
            }
        }
        DialogButton {
            visible: dlg.d.cancelText !== ""
            text: dlg.d.cancelText === undefined ? "cancel" : dlg.d.cancelText
            onClicked: root.closeDialog()
        }
    }
}
