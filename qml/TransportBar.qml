// Previous / play-pause / next and the seek bar.
import QtQuick

Item {
    id: transport
    height: 70

    // an hour or longer (books, long episodes): hours, then minutes, then seconds
    function fmt(ms) {
        var s = Math.floor((ms || 0) / 1000)
        const sec = ("0" + (s % 60)).slice(-2)
        if (player.duration < 3600000) return Math.floor(s / 60) + ":" + sec
        return Math.floor(s / 3600) + ":" + ("0" + Math.floor(s / 60) % 60).slice(-2) + ":" + sec
    }

    Row {
        id: buttons
        anchors.horizontalCenter: parent.horizontalCenter
        spacing: 16
        ModeToggle {
            anchors.verticalCenter: playButton.verticalCenter
            text: "shuffle"
            on: library.shuffle
            onClicked: root.setShuffle(!library.shuffle)
        }
        ZuneButton {
            anchors.verticalCenter: playButton.verticalCenter
            size: 34
            glyph: "◀◀"
            glyphSize: 10
            onClicked: root.previous()
        }
        ZuneButton {
            id: playButton
            size: 44
            glyph: root.playing ? "❚❚" : "▶"
            glyphSize: 15
            onClicked: root.togglePlay()
        }
        ZuneButton {
            anchors.verticalCenter: playButton.verticalCenter
            size: 34
            glyph: "▶▶"
            glyphSize: 10
            onClicked: root.next()
        }
        ModeToggle {
            anchors.verticalCenter: playButton.verticalCenter
            text: "repeat"
            on: library.repeat
            onClicked: library.repeat = !library.repeat
        }
    }

    Item {
        anchors { left: parent.left; right: parent.right; top: buttons.bottom; topMargin: 8 }
        height: 14
        Text {
            id: posText
            anchors { left: parent.left; verticalCenter: parent.verticalCenter }
            text: transport.fmt(player.position)
            color: theme.dim
            font.pixelSize: 11
        }
        Text {
            id: durText
            anchors { right: parent.right; verticalCenter: parent.verticalCenter }
            text: transport.fmt(player.duration)
            color: theme.dim
            font.pixelSize: 11
        }
        Rectangle {
            id: track
            anchors {
                left: posText.right; right: durText.left; leftMargin: 10; rightMargin: 10
                verticalCenter: parent.verticalCenter
            }
            height: 3
            color: theme.faint
            Rectangle {
                height: parent.height
                width: player.duration > 0 ? parent.width * player.position / player.duration : 0
                color: theme.accent
            }
            MouseArea {
                anchors { fill: parent; topMargin: -6; bottomMargin: -6 }
                enabled: player.duration > 0
                cursorShape: Qt.PointingHandCursor
                onClicked: (mouse) => {
                    var r = Math.max(0, Math.min(1, mouse.x / width))
                    player.setPosition(Math.round(player.duration * r))
                }
            }
        }
    }
}
