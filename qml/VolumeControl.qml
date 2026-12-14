// Volume: speaker (click to mute) and a slider. Drag, click, or use the
// mouse wheel over it.
import QtQuick

Item {
    id: vol
    height: 24
    property color fg: theme.text
    readonly property real level: player.muted ? 0 : player.volume / 100

    function setFrom(x) {
        player.volume = Math.round(Math.max(0, Math.min(1, x / track.width)) * 100)
        if (player.muted) player.muted = false
    }

    Text {
        id: speaker
        anchors { left: parent.left; verticalCenter: parent.verticalCenter }
        text: player.muted || player.volume === 0 ? "🔇" : (player.volume < 50 ? "🔉" : "🔊")
        color: speakerArea.containsMouse ? theme.accent : vol.fg
        font.pixelSize: 14
        MouseArea {
            id: speakerArea
            anchors { fill: parent; margins: -4 }
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: player.muted = !player.muted
        }
    }
    Item {
        id: track
        anchors { left: speaker.right; leftMargin: 8; right: parent.right; rightMargin: 5; verticalCenter: parent.verticalCenter }
        height: 3
        Rectangle { anchors.fill: parent; color: theme.faint }
        Rectangle {
            width: parent.width * vol.level
            height: parent.height
            color: theme.accent
        }
        Rectangle {   // knob
            x: parent.width * vol.level - width / 2
            anchors.verticalCenter: parent.verticalCenter
            width: area.containsMouse || area.pressed ? 11 : 9
            height: width
            radius: width / 2
            color: area.pressed ? theme.accent : vol.fg
        }
        MouseArea {
            id: area
            anchors { fill: parent; topMargin: -9; bottomMargin: -9; leftMargin: -5; rightMargin: -5 }
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onPressed: (mouse) => vol.setFrom(mouse.x - 5)
            onPositionChanged: (mouse) => { if (pressed) vol.setFrom(mouse.x - 5) }
            onWheel: (wheel) => {
                player.volume = Math.max(0, Math.min(100, player.volume + (wheel.angleDelta.y > 0 ? 5 : -5)))
                if (player.muted) player.muted = false
            }
        }
    }
}
