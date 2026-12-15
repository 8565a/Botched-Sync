// Round search box: type to filter, ✕ or Esc to clear.
// matches(text) says whether something matches what's typed: every word has
// to appear (in any order), ignoring case and punctuation.
import QtQuick

Rectangle {
    id: box
    property string placeholder: "search"
    property alias text: input.text
    signal accepted()
    width: 260
    height: 32
    radius: 16
    color: "transparent"
    border.width: 1
    border.color: input.activeFocus ? theme.accent : theme.faint

    function simple(t) { return String(t || "").toLowerCase().replace(/[^a-z0-9À-ɏ]+/g, " ").trim() }
    readonly property var words: simple(input.text).split(" ").filter(function(w) { return w !== "" })
    function matches(hayText) {
        if (words.length === 0) return true
        const hay = " " + simple(hayText) + " "
        const squashed = hay.replace(/ /g, "")
        return words.every(function(w) { return hay.indexOf(w) >= 0 || squashed.indexOf(w) >= 0 })
    }
    function clear() { input.text = "" }

    Text {   // magnifier
        id: glass
        anchors { left: parent.left; leftMargin: 12; verticalCenter: parent.verticalCenter }
        text: "⌕"
        color: theme.dim
        font.pixelSize: 16
    }
    TextInput {
        id: input
        anchors { left: glass.right; leftMargin: 8; right: clearX.left; rightMargin: 6; verticalCenter: parent.verticalCenter }
        color: theme.text
        font.pixelSize: 14
        clip: true
        selectByMouse: true
        selectionColor: theme.accent
        Keys.onEscapePressed: { input.text = ""; input.focus = false }
        Keys.onReturnPressed: box.accepted()
        Keys.onEnterPressed: box.accepted()
        Text {   // placeholder
            anchors.verticalCenter: parent.verticalCenter
            visible: input.text === "" && !input.activeFocus
            text: box.placeholder
            color: theme.dim
            font.pixelSize: 14
        }
    }
    Text {
        id: clearX
        anchors { right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter }
        visible: input.text !== ""
        text: "✕"
        color: clearArea.containsMouse ? theme.accent : theme.dim
        font.pixelSize: 13
        MouseArea {
            id: clearArea
            anchors { fill: parent; margins: -6 }
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: input.text = ""
        }
    }
}
