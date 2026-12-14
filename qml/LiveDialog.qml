// Live recordings: review the live songs in the collection, then move them to the trash.
// dialogData: { songs: library.findLive() } — each song has "why" (what gave it away).
// Everything found starts ticked; untick a song (or a whole album) to keep it.
import QtQuick

Column {
    id: dlg
    readonly property var d: root.dialogData || ({})
    readonly property var songs: d.songs || []
    // Songs grouped by album: [{ album, artist, songs: [{ song, index }] }]
    readonly property var albums: {
        var out = [], at = {}
        for (var i = 0; i < songs.length; i++) {
            const s = songs[i]
            const artist = s.albumArtist || s.artist || "unknown artist"
            const key = artist + "␟" + (s.album || "")
            if (at[key] === undefined) { at[key] = out.length; out.push({ album: s.album || "(no album)", artist: artist, songs: [] }) }
            out[at[key]].songs.push({ song: s, index: i })
        }
        return out
    }
    property var kept: ({})            // song index -> true when unticked (kept)
    onSongsChanged: kept = ({})
    readonly property var toRemove: songs.filter(function(s, i) { return !kept[i] })

    function toggle(indexes, keep) {
        var k = Object.assign({}, kept)
        for (var i = 0; i < indexes.length; i++) {
            if (keep) k[indexes[i]] = true
            else delete k[indexes[i]]
        }
        kept = k
    }

    width: parent ? parent.width : 460
    spacing: 12

    Text {
        width: parent.width
        wrapMode: Text.WordWrap
        text: dlg.songs.length === 0 ? "no live recordings"
            : dlg.songs.length + (dlg.songs.length === 1 ? " live recording" : " live recordings")
              + " on " + dlg.albums.length + (dlg.albums.length === 1 ? " album" : " albums")
        color: theme.text
        font.pixelSize: 26
        font.weight: Font.Light
    }
    Text {
        width: parent.width
        wrapMode: Text.WordWrap
        text: dlg.songs.length === 0
            ? "Nothing in your collection is marked live: no \"(Live)\", \"Live at …\", Unplugged or In Concert in a song or album name."
            : "Found by \"(Live)\", \"- Live\", \"Live at …\", Unplugged or In Concert in the song or album name. "
              + "Ticked songs go to your trash (you can get them back) and come off your Zune the next time it connects. "
              + "Untick anything you want to keep; click an album name to untick or tick the whole album."
        color: theme.dim
        font.pixelSize: 13
        lineHeight: 1.2
    }

    ListView {
        id: list
        visible: dlg.songs.length > 0
        width: parent.width
        height: Math.min(contentHeight, 440)
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        spacing: 14
        model: dlg.albums
        delegate: Column {
            id: alb
            required property var modelData
            readonly property var indexes: modelData.songs.map(function(x) { return x.index })
            readonly property bool allKept: indexes.every(function(i) { return dlg.kept[i] })
            width: list.width
            spacing: 3

            Item {
                width: parent.width
                height: albTitle.implicitHeight
                Text {
                    id: albTitle
                    anchors { left: parent.left; right: albLink.left; rightMargin: 12 }
                    elide: Text.ElideRight
                    text: alb.modelData.album + "  ·  " + alb.modelData.artist
                    color: alb.allKept ? theme.dim : theme.text
                    font.pixelSize: 14
                    font.bold: true
                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: dlg.toggle(alb.indexes, !alb.allKept)
                    }
                }
                LinkText {
                    id: albLink
                    anchors.right: parent.right
                    text: alb.allKept ? "remove album" : "keep album"
                    font.pixelSize: 12
                    onClicked: dlg.toggle(alb.indexes, !alb.allKept)
                }
            }

            Repeater {
                model: alb.modelData.songs
                delegate: Item {
                    id: row
                    required property var modelData
                    readonly property bool keep: !!dlg.kept[modelData.index]
                    width: alb.width
                    height: 22
                    Text {
                        id: box
                        anchors.verticalCenter: parent.verticalCenter
                        width: 22
                        text: row.keep ? "☐" : "☑"
                        color: row.keep ? theme.dim : theme.accent
                        font.pixelSize: 15
                    }
                    Text {
                        id: songTitle
                        anchors { left: box.right; verticalCenter: parent.verticalCenter }
                        width: Math.min(implicitWidth, parent.width * 0.55)
                        elide: Text.ElideRight
                        text: row.modelData.song.title + (row.modelData.song.length ? "  " + row.modelData.song.length : "")
                        color: row.keep ? theme.dim : theme.text
                        font.pixelSize: 13
                        font.strikeout: !row.keep
                    }
                    Text {
                        anchors { left: songTitle.right; leftMargin: 12; right: parent.right; verticalCenter: parent.verticalCenter }
                        elide: Text.ElideRight
                        text: row.keep ? "keeping" : row.modelData.song.why
                        color: theme.dim
                        font.pixelSize: 11
                    }
                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: dlg.toggle([row.modelData.index], !row.keep)
                    }
                }
            }
        }
    }

    Row {
        anchors.right: parent.right
        spacing: 10
        DialogButton {
            visible: dlg.toRemove.length > 0
            text: "move " + dlg.toRemove.length + " to trash"
            primary: true
            onClicked: {
                const list = dlg.toRemove
                root.closeDialog()
                const r = library.deleteFiles(root.pathsOf(list))
                if (device.connected && !device.busy) {   // Zune plugged in: take them off now
                    root.removalsCheckedThisConnection = false
                    Qt.callLater(root.zuneConnected)
                }
                if (r.failed.length > 0)
                    root.showMessage("some files weren't moved", "These couldn't be moved to the trash: " + r.failed.join(", "))
            }
        }
        DialogButton {
            text: dlg.songs.length > 0 ? "cancel" : "ok"
            onClicked: root.closeDialog()
        }
    }
}
