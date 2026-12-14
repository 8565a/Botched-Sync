// Labelled one-line text box for dialogs.
import QtQuick

Column {
    id: field
    property string label: ""
    property string placeholder: ""
    property string key: ""          // which tag this edits (EditDialog)
    property alias text: input.text
    property alias input: input
    signal submitted()

    spacing: 4

    Text {
        text: field.label
        color: theme.dim
        font.pixelSize: 12
    }
    Rectangle {
        width: field.width
        height: 32
        color: "transparent"
        border.width: 1
        border.color: input.activeFocus ? theme.accent : theme.faint

        TextInput {
            id: input
            anchors { fill: parent; leftMargin: 9; rightMargin: 9 }
            verticalAlignment: TextInput.AlignVCenter
            color: theme.text
            font.pixelSize: 14
            clip: true
            selectByMouse: true
            selectionColor: theme.accent
            onAccepted: field.submitted()
        }
        Text {
            anchors { fill: parent; leftMargin: 9 }
            verticalAlignment: Text.AlignVCenter
            visible: input.text.length === 0 && !input.activeFocus
            text: field.placeholder
            color: theme.dim
            font.pixelSize: 14
            font.italic: true
        }
    }
}
