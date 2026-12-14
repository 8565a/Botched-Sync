// Small lowercase on/off word for the playback bar ("shuffle", "repeat"):
// pink with a dot underneath when on, grey when off.
import QtQuick

Item {
    id: toggle
    property string text: ""
    property bool on: false
    signal clicked()

    width: label.implicitWidth
    height: label.implicitHeight + 8

    Text {
        id: label
        text: toggle.text
        color: toggle.on ? theme.accent : (area.containsMouse ? theme.text : theme.dim)
        font.pixelSize: 13
        font.weight: toggle.on ? Font.DemiBold : Font.Normal
    }
    Rectangle {
        visible: toggle.on
        anchors { horizontalCenter: label.horizontalCenter; top: label.bottom; topMargin: 3 }
        width: 4
        height: 4
        radius: 2
        color: theme.accent
    }
    MouseArea {
        id: area
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: toggle.clicked()
    }
}
