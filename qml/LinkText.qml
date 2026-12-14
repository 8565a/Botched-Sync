import QtQuick

Text {
    id: link
    property bool active: false
    signal clicked()

    color: active ? theme.text : (ma.containsMouse ? theme.accent : theme.dim)
    font.pixelSize: 14

    MouseArea {
        id: ma
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: link.clicked()
    }
}
