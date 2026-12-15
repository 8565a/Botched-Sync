// collection > music: artists | albums | songs | genres | playlists
import QtQuick

Item {
    id: music
    property string mode: "artists"
    property string selArtist: ""
    property string selAlbum: ""
    property string selAlbumArtist: ""
    property string selGenre: ""
    property string selPlaylist: ""
    readonly property int rev: library.revision
    readonly property int plRev: library.playlistRevision

    onModeChanged: { selAlbum = ""; selAlbumArtist = "" }

    // "find in collection" from a right-click menu elsewhere
    readonly property var findRequest: root.findRequest
    onFindRequestChanged: applyFind()
    Component.onCompleted: applyFind()
    function applyFind() {
        var req = root.findRequest
        if (!req || mode !== "artists") return
        selArtist = req.artist
        selAlbumArtist = req.album !== "" ? req.artist : ""
        selAlbum = req.album
        Qt.callLater(function() { root.findRequest = null })
    }

    readonly property var artistNames: rev >= 0 && mode === "artists" ? library.artists() : []
    readonly property var genreNames: rev >= 0 && mode === "genres" ? library.genres() : []
    readonly property var playlistNames: plRev >= 0 && mode === "playlists" ? library.playlists() : []
    readonly property var albumList: {
        if (rev < 0) return []
        if (mode === "albums") return library.albums("")
        if (mode === "artists") return library.albums(selArtist)
        return []
    }
    readonly property var songList: {
        if (rev < 0 || plRev < 0) return []
        if (mode === "songs") return library.songs("", "")
        if (mode === "genres") return selGenre === "" ? [] : library.songsInGenre(selGenre)
        if (mode === "playlists") return selPlaylist === "" ? [] : library.playlistSongs(selPlaylist)
        if (selAlbum !== "") return library.songs(selAlbumArtist, selAlbum)
        if (mode === "albums") return []
        return library.songs(selArtist, "")
    }
    // Search: every song whose title, artist or album has all the words typed.
    readonly property bool searching: search.words.length > 0
    readonly property var found: {
        if (rev < 0 || !searching) return []
        return library.songs("", "").filter(function(t) {
            return search.matches(t.title + " " + t.artist + " " + (t.albumArtist || "") + " " + t.album)
        })
    }
    readonly property string emptyLibrary: library.songCount === 0
        ? (library.scanning ? "scanning your music..." : "no music found in " + library.musicFolder + ". pick your music folder in settings.")
        : "no songs"

    function pickAlbum(a) { selAlbumArtist = a.artist; selAlbum = a.title }
    function playAlbum(a) { root.playList(library.songs(a.artist, a.title), 0) }
    function songMenu(items, x, y) {
        root.showMenu(root.songMenu(items, mode === "playlists" ? { playlist: selPlaylist } : {}), x, y)
    }

    SearchBox {
        id: search
        anchors { right: parent.right; top: parent.top }
        placeholder: "search songs"
    }
    Text {
        anchors { left: parent.left; verticalCenter: search.verticalCenter }
        visible: music.searching
        text: music.found.length + (music.found.length === 1 ? " song" : " songs") + " matching \"" + search.text.trim() + "\""
        color: theme.dim
        font.pixelSize: 13
    }
    // search results (over the other views while searching)
    SongList {
        anchors { fill: parent; topMargin: 46 }
        visible: music.searching
        entries: music.searching ? music.found : []
        showArtist: true
        showAlbum: true
        emptyText: "no songs match \"" + search.text.trim() + "\""
        onActivated: (i) => root.playList(music.found, i)
        onContextMenu: (items, x, y) => root.showMenu(root.songMenu(items, {}), x, y)
        onDeletePressed: (items) => root.confirmDeleteFiles(items)
    }

    // artists: ARTIST | ALBUM | SONG
    Row {
        anchors { fill: parent; topMargin: 46 }
        spacing: 28
        visible: music.mode === "artists" && !music.searching
        NameList {
            id: artistCol
            width: 220
            height: parent.height
            label: "ARTIST"
            entries: music.artistNames
            current: music.selArtist
            allText: "all"
            onPicked: (name) => { music.selArtist = name; music.selAlbum = ""; music.selAlbumArtist = "" }
            onContextMenu: (name, x, y) => root.showMenu(root.artistMenu(name), x, y)
            onContextMenuMany: (names, x, y) => root.showMenu(root.artistsMenu(names), x, y)
        }
        AlbumGrid {
            id: artistAlbums
            width: Math.max(170, (parent.width - artistCol.width - 56) * 0.42)
            height: parent.height
            albums: music.albumList
            selectedArtist: music.selAlbumArtist
            selectedAlbum: music.selAlbum
            onPicked: (a) => music.pickAlbum(a)
            onActivated: (a) => music.playAlbum(a)
            onContextMenu: (a, x, y) => { music.pickAlbum(a); root.showMenu(root.albumMenu(a), x, y) }
            multiSelect: true
            onContextMenuMany: (list, x, y) => root.showMenu(root.albumsMenu(list), x, y)
        }
        SongList {
            width: parent.width - artistCol.width - artistAlbums.width - 56
            height: parent.height
            entries: music.mode === "artists" ? music.songList : []
            showArtist: false
            showAlbum: music.selAlbum === ""
            emptyText: music.emptyLibrary
            onActivated: (i) => root.playList(music.songList, i)
            onContextMenu: (items, x, y) => music.songMenu(items, x, y)
            onDeletePressed: (items) => root.confirmDeleteFiles(items)
        }
    }

    // albums: ALBUM grid | SONG
    Row {
        anchors { fill: parent; topMargin: 46 }
        spacing: 28
        visible: music.mode === "albums" && !music.searching
        AlbumGrid {
            id: allAlbums
            width: Math.round((parent.width - 28) * 0.6)
            height: parent.height
            albums: music.albumList
            selectedArtist: music.selAlbumArtist
            selectedAlbum: music.selAlbum
            onPicked: (a) => music.pickAlbum(a)
            onActivated: (a) => music.playAlbum(a)
            onContextMenu: (a, x, y) => { music.pickAlbum(a); root.showMenu(root.albumMenu(a), x, y) }
            multiSelect: true
            onContextMenuMany: (list, x, y) => root.showMenu(root.albumsMenu(list), x, y)
        }
        SongList {
            width: parent.width - allAlbums.width - 28
            height: parent.height
            entries: music.mode === "albums" ? music.songList : []
            showArtist: true
            emptyText: library.songCount === 0 ? music.emptyLibrary : "pick an album"
            onActivated: (i) => root.playList(music.songList, i)
            onContextMenu: (items, x, y) => music.songMenu(items, x, y)
            onDeletePressed: (items) => root.confirmDeleteFiles(items)
        }
    }

    // songs: everything
    SongList {
        anchors { fill: parent; topMargin: 46 }
        visible: music.mode === "songs" && !music.searching
        entries: music.mode === "songs" ? music.songList : []
        showArtist: true
        showAlbum: true
        emptyText: music.emptyLibrary
        onActivated: (i) => root.playList(music.songList, i)
        onContextMenu: (items, x, y) => music.songMenu(items, x, y)
        onDeletePressed: (items) => root.confirmDeleteFiles(items)
    }

    // genres: GENRE | SONG
    Row {
        anchors { fill: parent; topMargin: 46 }
        spacing: 28
        visible: music.mode === "genres" && !music.searching
        NameList {
            id: genreCol
            width: 220
            height: parent.height
            label: "GENRE"
            entries: music.genreNames
            current: music.selGenre
            onPicked: (name) => music.selGenre = name
            onContextMenu: (name, x, y) => root.showMenu([{ text: "Rename genre", action: function() { root.renameGenre(name) } },
                                                          { separator: true }].concat(root.songMenu(library.songsInGenre(name), {})), x, y)
        }
        SongList {
            width: parent.width - genreCol.width - 28
            height: parent.height
            entries: music.mode === "genres" ? music.songList : []
            showArtist: true
            showAlbum: true
            emptyText: library.songCount === 0 ? music.emptyLibrary : "pick a genre"
            onActivated: (i) => root.playList(music.songList, i)
            onContextMenu: (items, x, y) => music.songMenu(items, x, y)
            onDeletePressed: (items) => root.confirmDeleteFiles(items)
        }
    }

    // playlists: PLAYLIST | SONG
    Row {
        anchors { fill: parent; topMargin: 46 }
        spacing: 28
        visible: music.mode === "playlists" && !music.searching
        Item {
            id: playlistCol
            width: 220
            height: parent.height
            NameList {
                anchors { left: parent.left; right: parent.right; top: parent.top; bottom: newLink.top; bottomMargin: 8 }
                label: "PLAYLIST"
                entries: music.playlistNames
                current: music.selPlaylist
                onPicked: (name) => music.selPlaylist = name
                onContextMenu: (name, x, y) => root.showMenu(root.playlistMenu(name), x, y)
            }
            LinkText {
                id: newLink
                anchors { left: parent.left; bottom: parent.bottom }
                text: "+ new playlist"
                color: theme.accent
                onClicked: root.promptNewPlaylist([], function(name) { music.selPlaylist = name })
            }
        }
        SongList {
            width: parent.width - playlistCol.width - 28
            height: parent.height
            entries: music.mode === "playlists" ? music.songList : []
            showArtist: true
            showAlbum: true
            emptyText: music.playlistNames.length === 0
                ? "no playlists yet. click \"+ new playlist\", or right-click songs and choose add to playlist."
                : (music.selPlaylist === "" ? "pick a playlist" : "this playlist is empty")
            onActivated: (i) => root.playList(music.songList, i)
            onContextMenu: (items, x, y) => music.songMenu(items, x, y)
            onDeletePressed: (items) => library.removeFromPlaylist(music.selPlaylist, items.map(function(s) { return s.row }))
        }
    }
}
