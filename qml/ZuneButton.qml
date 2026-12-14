// Round outlined transport button, like the Zune software's.
import QtQuick

Rectangle {
    id: button
    property int size: 36
    property string glyph: ""
    property int glyphSize: 12
    property color fg: theme.text
    signal clicked()

    width: size
    height: size
    radius: size / 2
    color: ma.pressed ? theme.faint : "transparent"
    border.width: 2
    border.color: ma.containsMouse ? theme.accent : button.fg

    Text {
        anchors.centerIn: parent
        text: button.glyph
        color: ma.containsMouse ? theme.accent : button.fg
        font.pixelSize: button.glyphSize
    }
    MouseArea {
        id: ma
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: button.clicked()
    }
}
