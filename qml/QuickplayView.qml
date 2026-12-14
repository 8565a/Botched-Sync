// quickplay: shuffle all, Smart DJ mixes (songs grouped by how they sound),
// and the newest albums.
import QtQuick

Item {
    id: quick
    readonly property int rev: library.revision
    readonly property var mixes: (analyzer.revision >= 0 && rev >= 0) ? analyzer.mixes() : []

    Row {
        id: heading
        spacing: 40
        LinkText {
            text: "shuffle all"
            color: theme.accent
            font.pixelSize: 26
            font.weight: Font.Light
            onClicked: root.shuffleAll()
        }
        Text {
            text: "smart dj"
            font.pixelSize: 26
            font.weight: Font.Light
            color: theme.text
        }
    }

    Column {
        id: djSection
        anchors { top: heading.bottom; topMargin: 12; left: parent.left; right: parent.right }
        spacing: 10

        ColumnHeader {
            width: parent.width
            text: analyzer.running
                  ? "LISTENING TO YOUR MUSIC  ·  " + analyzer.done + " OF " + analyzer.total + "  ·  MIXES FILL IN AS IT GOES"
                  : "MIXES OF SONGS THAT SOUND ALIKE  ·  CLICK TO PLAY, RIGHT-CLICK TO SAVE"
        }
        Text {
            visible: quick.mixes.length === 0
            width: parent.width
            wrapMode: Text.WordWrap
            text: analyzer.running
                  ? "Smart DJ is listening to your songs to learn how they sound. Mixes appear here once it has heard enough."
                  : "No mixes yet. They appear once at least 40 songs have been analyzed."
            color: theme.dim
            font.pixelSize: 14
        }
        Flow {
            width: parent.width
            spacing: 12
            visible: quick.mixes.length > 0
            Repeater {
                model: quick.mixes
                MixTile {
                    required property var modelData
                    required property int index
                    mix: modelData
                    hue: index
                    onClicked: root.playMix(modelData)
                    onContextMenu: (x, y) => root.showMenu(root.mixMenu(modelData), x, y)
                }
            }
        }
    }

    AlbumGrid {
        anchors { top: djSection.bottom; topMargin: 22; left: parent.left; right: parent.right; bottom: parent.bottom }
        header: "NEW  ·  RECENTLY ADDED ALBUMS  ·  CLICK TO PLAY"
        tile: 140
        albums: quick.rev >= 0 ? library.recentAlbums(30) : []
        onPicked: (a) => root.playList(library.songs(a.artist, a.title), 0)
        onContextMenu: (a, x, y) => root.showMenu(root.albumMenu(a), x, y)
    }
}
