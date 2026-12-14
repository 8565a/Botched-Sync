// Bottom-right: what's playing, with its cover.
import QtQuick

Item {
    id: now
    height: 64
    readonly property var song: root.nowPlaying

    AlbumArt {
        id: cover
        anchors { right: parent.right; verticalCenter: parent.verticalCenter }
        width: 56
        height: 56
        visible: now.song !== null
        source: root.nowChapter && root.nowChapter.img ? root.nowChapter.img
              : now.song ? (now.song.art || "") : ""
        title: ""
    }
    Column {
        anchors { left: parent.left; right: cover.left; rightMargin: 12; verticalCenter: parent.verticalCenter }
        spacing: 2
        Text {
            width: parent.width
            horizontalAlignment: Text.AlignRight
            elide: Text.ElideRight
            text: now.song ? now.song.title : ""
            color: theme.text
            font.pixelSize: 15
        }
        Text {
            width: parent.width
            horizontalAlignment: Text.AlignRight
            elide: Text.ElideRight
            // Podcasts with chapters: the chapter playing now.
            text: root.nowChapter && root.nowChapter.title ? root.nowChapter.title
                  : now.song ? (now.song.podcast ? now.song.show : now.song.artist) : ""
            color: root.nowChapter ? theme.accent : theme.dim
            font.pixelSize: 13
        }
    }
    // Click a podcast episode to open its page (chapters, transcript, notes).
    MouseArea {
        anchors.fill: parent
        enabled: now.song !== null && now.song.podcast === true
        cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
        onClicked: root.openEpisode(now.song)
    }
}
