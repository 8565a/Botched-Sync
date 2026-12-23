// Bottom-left device tile: little player outline, name, storage bar.
import QtQuick

Item {
    id: badge
    signal clicked()
    height: 64
    readonly property var info: device.info

    Rectangle {
        id: shape
        width: 34
        height: 56
        radius: 5
        anchors.verticalCenter: parent.verticalCenter
        color: device.connected ? theme.text : "transparent"
        border.color: device.connected ? theme.text : theme.dim
        border.width: 2
        Rectangle {
            x: 5; y: 6
            width: parent.width - 10
            height: 24
            radius: 1
            color: device.connected ? theme.accent : theme.faint
        }
        Rectangle {
            width: 14; height: 14; radius: 7
            anchors.horizontalCenter: parent.horizontalCenter
            y: 36
            color: "transparent"
            border.color: device.connected ? theme.bg : theme.dim
            border.width: 2
        }
    }
    Column {
        anchors { left: shape.right; leftMargin: 14; right: parent.right; verticalCenter: parent.verticalCenter }
        spacing: 5
        Text {
            width: parent.width
            elide: Text.ElideRight
            text: device.connected ? String(badge.info.name || "zune").toLowerCase() : "no zune connected"
            color: device.connected ? theme.text : theme.dim
            font.pixelSize: 16
        }
        StorageBar {
            visible: device.connected
            width: parent.width
            height: 6
            info: badge.info
        }
        Text {
            width: parent.width
            elide: Text.ElideRight
            text: device.connected ? library.formatSize(badge.info.free || 0) + " free"
                  : Qt.platform.os === "windows" ? "not showing up? click to set it up" : device.status
            color: theme.dim
            font.pixelSize: 12
        }
    }
    MouseArea {
        anchors.fill: parent
        cursorShape: device.connected || Qt.platform.os === "windows" ? Qt.PointingHandCursor : Qt.ArrowCursor
        onClicked: {
            if (!device.connected && Qt.platform.os === "windows") root.openZuneDriver()   // the driver walkthrough
            else badge.clicked()
        }
    }
}
