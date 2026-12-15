// device page: name, storage breakdown and what's on the Zune.
import QtQuick

Item {
    id: dv
    readonly property var info: device.info
    // Which part of the Zune the list on the right shows: click a row under the storage bar.
    property string section: "music"
    readonly property var otherItems: section === "videos" ? device.videos
                                    : section === "photos" ? device.photos
                                    : section === "podcasts" ? device.podcasts
                                    : section === "audiobooks" ? device.audiobooks : []
    // Columns start in this order; drag a header (or right-click it) to move them.
    // "album" holds the size here, "artist" the kind/album/show/book.
    readonly property var sectionInfo: ({
        "videos":     { header: "VIDEO", artist: "KIND", noun: "videos", empty: "no videos on this zune",
                        columns: [{ key: "title", label: "VIDEO", share: 3 }, { key: "artist", label: "KIND", share: 1 },
                                  { key: "album", label: "SIZE", px: 84, align: "right" }] },
        "photos":     { header: "PHOTO", artist: "ALBUM", noun: "photos", empty: "no photos on this zune",
                        columns: [{ key: "title", label: "PHOTO", share: 3 }, { key: "artist", label: "ALBUM", share: 2 },
                                  { key: "album", label: "SIZE", px: 84, align: "right" }] },
        "podcasts":   { header: "EPISODE", artist: "SHOW", noun: "podcast episodes", empty: "no podcasts on this zune",
                        columns: [{ key: "artist", label: "SHOW", share: 2 }, { key: "title", label: "EPISODE", share: 3 },
                                  { key: "length", label: "LENGTH", px: 72, align: "right" },
                                  { key: "album", label: "SIZE", px: 84, align: "right" }] },
        "audiobooks": { header: "PART", artist: "BOOK", noun: "audiobook parts", empty: "no audiobooks on this zune",
                        columns: [{ key: "artist", label: "BOOK", share: 2 }, { key: "title", label: "PART", share: 3 },
                                  { key: "length", label: "LENGTH", px: 72, align: "right" },
                                  { key: "album", label: "SIZE", px: 84, align: "right" }] }
    })

    Column {
        id: summary
        width: 340
        spacing: 10

        Text {
            width: parent.width
            elide: Text.ElideRight
            text: String(dv.info.name || "zune").toLowerCase()
            font.pixelSize: 40
            font.weight: Font.Light
            color: theme.text
        }
        Text {
            text: (dv.info.model || "zune") + "   ·   battery " + (dv.info.battery || 0) + "%"
            color: theme.dim
            font.pixelSize: 14
        }
        Item { width: 1; height: 8 }
        StorageBar {
            id: storage
            width: parent.width
            height: 14
            info: dv.info
        }
        Text {
            text: library.formatSize(dv.info.free || 0) + " free of " + library.formatSize(dv.info.capacity || 0)
            color: theme.dim
            font.pixelSize: 13
        }
        Item { width: 1; height: 4 }
        Repeater {
            model: storage.segments
            Item {
                id: segRow
                required property var modelData
                readonly property bool pickable: modelData.label !== "other"
                readonly property bool current: dv.section === modelData.label
                width: segLine.width
                height: segLine.height
            Row {
                id: segLine
                spacing: 10
                Rectangle {
                    width: 12
                    height: 12
                    anchors.verticalCenter: parent.verticalCenter
                    color: segRow.modelData.color
                }
                Text {
                    width: 110
                    text: segRow.modelData.label
                    color: segRow.current ? theme.accent : segArea.containsMouse && segRow.pickable ? theme.accent : theme.text
                    font.pixelSize: 14
                    font.bold: segRow.current
                }
                Text { text: library.formatSize(segRow.modelData.bytes); color: theme.dim; font.pixelSize: 14 }
            }
                MouseArea {
                    id: segArea
                    anchors.fill: parent
                    enabled: segRow.pickable
                    hoverEnabled: true
                    cursorShape: segRow.pickable ? Qt.PointingHandCursor : Qt.ArrowCursor
                    onClicked: dv.section = segRow.modelData.label
                }
            }
        }
        // Clean out a whole section in one go.
        LinkText {
            visible: dv.section !== "music" && dv.otherItems.length > 0 && !device.busy
            text: "delete all " + dv.otherItems.length + " " + dv.sectionInfo[dv.section].noun + " from the zune"
            color: theme.accent
            font.pixelSize: 14
            onClicked: root.confirmDeleteMediaFromZune(dv.otherItems, dv.section)
        }
        Item { width: 1; height: 10 }
        Text {
            width: parent.width
            wrapMode: Text.WordWrap
            visible: dv.info.recovery === true
            text: "your zune is in recovery mode. restore its firmware to get it going again."
            color: theme.accent
            font.pixelSize: 14
        }
        Text {
            width: parent.width
            wrapMode: Text.WordWrap
            visible: dv.info.authOk === false && dv.info.recovery !== true
            text: "connected, but the zune didn't accept the sign-in. check the key file at ~/.mtpz-data."
            color: theme.accent
            font.pixelSize: 14
        }
        Text {
            width: parent.width
            wrapMode: Text.WordWrap
            visible: dv.info.authOk === true
            text: (dv.info.songCount || 0) + " songs  ·  " + (dv.info.albumCount || 0) + " albums  ·  "
                  + (dv.info.videoCount || 0) + " videos\n"
                  + (dv.info.podcastCount || 0) + " podcast episodes  ·  "
                  + (dv.info.audiobookCount || 0) + " audiobook parts"
            color: theme.text
            font.pixelSize: 14
            lineHeight: 1.3
        }
        Text {
            width: parent.width
            wrapMode: Text.WordWrap
            visible: device.busy
            text: device.status
            color: theme.accent
            font.pixelSize: 14
        }
        LinkText {
            visible: device.busy
            text: "cancel"
            onClicked: root.stopZuneSync()
        }
        LinkText {
            visible: !device.busy && dv.info.authOk === true
            readonly property int missing: (library.revision >= 0 && !library.scanning)
                                           ? library.missingFrom(device.songs).length : 0
            text: library.scanning ? "checking your collection..."
                : missing > 0 ? "copy " + missing + " songs that aren't on this computer"
                : "every song here is in your collection"
            color: missing > 0 ? theme.accent : theme.dim
            font.pixelSize: 15
            onClicked: if (missing > 0) root.importMissing(false)
        }
        LinkText {
            visible: !device.busy && dv.info.authOk === true && dv.section === "music"
            text: library.musicSync === "all" ? "sync all music now"
                : library.musicSync === "picked" ? "sync picked music now" : "send all my music to the zune"
            color: theme.accent
            font.pixelSize: 15
            onClicked: {
                if (library.musicSync === "off") root.sendSongsToZune(library.songs("", ""))
                else root.syncMusicNow(false)
            }
        }
        LinkText {
            visible: !device.busy && dv.info.authOk === true && dv.section === "music"
            readonly property int dupes: library.duplicatesIn(device.songs).reduce(function(n, g) { return n + g.extra.length }, 0)
            text: dupes > 0 ? "remove " + dupes + " duplicate songs from the zune" : "no duplicate songs on the zune"
            color: dupes > 0 ? theme.accent : theme.dim
            font.pixelSize: 15
            onClicked: if (dupes > 0) root.findDuplicates("zune")
        }
        LinkText {
            visible: !device.busy && dv.info.authOk === true && dv.section === "music" && device.songs.length > 0
            text: "delete all music on the zune"
            color: theme.dim
            font.pixelSize: 15
            onClicked: root.confirmDeleteAllMusicFromZune()
        }
        LinkText {
            visible: !device.busy && ((dv.info.firmwareModel || "") !== "" || dv.info.recovery === true)
            text: dv.info.recovery === true ? "restore firmware..." : "restore firmware"
                  + (dv.info.firmware ? " (now " + dv.info.firmware + ")" : "") + "..."
            color: dv.info.recovery === true ? theme.accent : theme.dim
            font.pixelSize: 14
            onClicked: root.openRestore()
        }
        Text {
            width: parent.width
            wrapMode: Text.WordWrap
            text: "click music, videos, podcasts, audiobooks or photos above to see what's there. right-click "
                  + "(or select and press delete) to remove things from the zune; songs can also be copied to your collection."
            color: theme.dim
            font.pixelSize: 13
        }
    }

    // Search what's on the Zune (the section you're looking at): title, artist or album.
    SearchBox {
        id: zuneSearch
        anchors { right: parent.right; top: parent.top }
        placeholder: "search the zune's " + (dv.section === "music" ? "songs" : dv.section)
    }
    Text {
        anchors { left: summary.right; leftMargin: 40; right: zuneSearch.left; rightMargin: 16; verticalCenter: zuneSearch.verticalCenter }
        visible: zuneSearch.words.length > 0
        elide: Text.ElideRight
        text: dv.shown(dv.section === "music" ? device.songs : dv.otherItems).length + " matching \"" + zuneSearch.text.trim() + "\""
        color: theme.dim
        font.pixelSize: 13
    }
    onSectionChanged: zuneSearch.clear()
    function shown(list) {
        if (zuneSearch.words.length === 0) return list
        return list.filter(function(s) {
            return zuneSearch.matches([s.title, s.artist, s.album, s.show, s.albumArtist].filter(function(x) { return x }).join(" "))
        })
    }

    SongList {
        visible: dv.section !== "music"
        anchors { left: summary.right; leftMargin: 40; right: parent.right; top: zuneSearch.bottom; topMargin: 14; bottom: parent.bottom }
        header: dv.section === "music" ? "" : dv.sectionInfo[dv.section].header
        artistHeader: dv.section === "music" ? "" : dv.sectionInfo[dv.section].artist
        albumHeader: "SIZE"
        columns: dv.section === "music" ? [] : dv.sectionInfo[dv.section].columns
        columnsKey: dv.section === "music" ? "" : "zune-" + dv.section
        entries: dv.shown(dv.otherItems)
        showArtist: true
        showAlbum: true
        showRating: false
        emptyText: dv.section === "music" ? "" : zuneSearch.words.length > 0 ? "nothing matches" : dv.sectionInfo[dv.section].empty
        onContextMenu: (picked, x, y) => root.showMenu([
            { text: picked.length === 1 ? "delete from zune" : "delete " + picked.length + " from zune",
              action: function() { root.confirmDeleteMediaFromZune(picked, dv.section) } }
        ], x, y)
        onDeletePressed: (picked) => root.confirmDeleteMediaFromZune(picked, dv.section)
    }

    SongList {
        visible: dv.section === "music"
        anchors { left: summary.right; leftMargin: 40; right: parent.right; top: zuneSearch.bottom; topMargin: 14; bottom: parent.bottom }
        header: "ON YOUR ZUNE"
        entries: dv.shown(device.songs)
        showArtist: true
        showAlbum: true
        showRating: false
        emptyText: zuneSearch.words.length > 0 ? "no songs on the zune match \"" + zuneSearch.text.trim() + "\"" : "no songs on this zune"
        onContextMenu: (picked, x, y) => root.showMenu(root.deviceSongMenu(picked), x, y)
        onDeletePressed: (picked) => root.confirmDeleteFromZune(picked)
    }
}
