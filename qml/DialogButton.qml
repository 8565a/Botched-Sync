import QtQuick

Rectangle {
    id: button
    property string text: ""
    property bool primary: false
    signal clicked()

    width: Math.max(96, label.implicitWidth + 36)
    height: 34
    radius: 2
    color: primary ? (area.containsMouse ? Qt.lighter(theme.accent, 1.15) : theme.accent) : "transparent"
    border.width: primary ? 0 : 1
    border.color: area.containsMouse ? theme.accent : theme.dim

    Text {
        id: label
        anchors.centerIn: parent
        text: button.text
        color: button.primary ? "#FFFFFF" : (area.containsMouse ? theme.accent : theme.text)
        font.pixelSize: 14
    }
    MouseArea {
        id: area
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: button.clicked()
    }
}
