// collection > videos: movies | tv shows | other videos
// Movies and TV shows are poster grids like the Jellyfin tab; click a show for
// its page (season tabs, episodes with a picture from each). Right-click to
// delete a movie, an episode or a whole show; files go to the trash.
import QtQuick
import QtQuick.Dialogs

Item {
    id: vl
    property string mode: "movies"          // movies | tv shows | other videos
    property string selShow: ""
    property int selSeason: -1
    readonly property int rev: library.revision

    readonly property bool hasTvKey: library.tvdbKey !== "" || library.tmdbKey !== ""
    readonly property bool hasMovieKey: library.tmdbKey !== ""

    readonly property var shows: rev >= 0 && mode === "tv shows" ? library.videoShows() : []
    readonly property var seasons: rev >= 0 && selShow !== "" ? library.videoSeasons(selShow) : []
    readonly property var episodes: rev >= 0 && selShow !== "" ? library.videoEpisodes(selShow, selSeason) : []
    readonly property var grid: rev >= 0 && mode !== "tv shows"
                                ? library.videosOfKind(mode === "movies" ? "movie" : "other") : []

    // Back to the grid if the open show is gone (deleted, renamed by a lookup).
    onShowsChanged: if (selShow !== "" && shows.indexOf(selShow) < 0) selShow = ""
    onModeChanged: selShow = ""
    onSeasonsChanged: {
        for (var i = 0; i < seasons.length; i++) if (seasons[i].season === selSeason) return
        selSeason = seasons.length > 0 ? seasons[0].season : -1
    }
    function pickShow(name) {
        selShow = name
        const s = library.videoSeasons(name)
        selSeason = s.length > 0 ? s[0].season : -1
    }
    // Show tiles: poster (or a frame from the first episode) and episode count.
    readonly property var showTiles: shows.map(function(name) {
        var eps = library.videoEpisodes(name, -1)
        var poster = library.posterFor("tv", name)
        return { title: name, artist: eps.length + (eps.length === 1 ? " episode" : " episodes"),
                 art: poster !== "" ? poster : (eps.length > 0 ? eps[0].art : ""), name: name }
    })
    function showMenu(name, x, y) {
        var items = [
            { text: "Open", action: function() { vl.pickShow(name) } },
            { text: "Play", action: function() { var e = library.videoEpisodes(name, -1); if (e.length > 0) root.playVideo(e[0], e) } },
            { separator: true }
        ].concat(vl.coverMenu("tv", name)).concat([
            { separator: true },
            { text: "Send show to Zune", action: function() { root.sendVideosToZune(library.videoEpisodes(name, -1)) } },
            { text: "Delete show...", action: function() { root.confirmDeleteFiles(library.videoEpisodes(name, -1)) } }
        ])
        root.showMenu(items, x, y)
    }

    // Covers chosen by hand
    property string coverKind: ""
    property string coverName: ""
    FileDialog {
        id: coverDialog
        title: "choose a cover image"
        nameFilters: ["Images (*.jpg *.jpeg *.png *.webp *.bmp)"]
        onAccepted: {
            if (!library.setPosterFromFile(vl.coverKind, vl.coverName, selectedFile))
                root.showMessage("couldn't use that image", "The app couldn't read that file as a picture.")
        }
    }
    function chooseCover(kind, name) {
        coverKind = kind
        coverName = name
        coverDialog.open()
    }
    function coverMenu(kind, name) {
        return [
            { text: "Look up cover again", enabled: kind === "tv" ? vl.hasTvKey : vl.hasMovieKey,
              action: function() { artFinder.findPoster(kind, name) } },
            { text: "Choose cover image...", action: function() { vl.chooseCover(kind, name) } }
        ]
    }

    // Hint shown until a key is entered in settings.
    Rectangle {
        id: hint
        width: parent.width
        height: visible ? hintText.implicitHeight + 20 : 0
        visible: (vl.mode === "movies" && !vl.hasMovieKey) || (vl.mode === "tv shows" && !vl.hasTvKey)
        color: theme.hover
        border.color: theme.faint
        Text {
            id: hintText
            anchors { left: parent.left; right: settingsLink.left; verticalCenter: parent.verticalCenter; leftMargin: 14; rightMargin: 14 }
            wrapMode: Text.WordWrap
            text: vl.mode === "movies"
                  ? "Botched Sync can fill in real movie posters if you add a free API key from The Movie Database (TMDB) in settings."
                  : "Botched Sync can fill in TV show covers if you add a free API key from TheTVDB or The Movie Database (TMDB) in settings."
            color: theme.text
            font.pixelSize: 13
        }
        LinkText {
            id: settingsLink
            anchors { right: parent.right; rightMargin: 14; verticalCenter: parent.verticalCenter }
            text: "open settings"
            color: theme.accent
            onClicked: root.openSettings("videos")
        }
    }

    Item {
        anchors { top: hint.bottom; topMargin: hint.visible ? 14 : 0; left: parent.left; right: parent.right; bottom: parent.bottom }

        // movies / other videos: a grid of covers. Double-click plays.
        AlbumGrid {
            anchors.fill: parent
            visible: vl.mode !== "tv shows"
            header: vl.mode === "movies" ? "MOVIE" : "VIDEO"
            emptyText: library.scanning ? "scanning..."
                     : vl.mode === "movies" ? "no movies found. movies are videos in a Movies folder or 40 minutes and longer."
                     : "no other videos"
            tile: vl.mode === "movies" ? 150 : 200
            aspect: vl.mode === "movies" ? 1.5 : 0.5625   // posters, or 16:9 frames
            albums: vl.grid
            onActivated: (v) => root.playVideo(v, [])
            onContextMenu: (v, x, y) => {
                var items = root.mediaMenu([v], "videos")
                if (vl.mode === "movies") items = items.concat([{ separator: true }]).concat(vl.coverMenu("movie", v.title))
                root.showMenu(items, x, y)
            }
        }

        // tv shows, step 1: a grid of show posters
        AlbumGrid {
            anchors.fill: parent
            visible: vl.mode === "tv shows" && vl.selShow === ""
            header: "SHOW  ·  CLICK TO OPEN"
            tile: 150
            aspect: 1.5
            albums: vl.showTiles
            emptyText: library.scanning ? "scanning..."
                     : "no TV shows found. name episodes like Show.S01E05.mp4, or put them in Show/Season 1/ folders."
            onPicked: (t) => vl.pickShow(t.name)
            onActivated: (t) => vl.pickShow(t.name)
            onContextMenu: (t, x, y) => vl.showMenu(t.name, x, y)
        }

        // tv shows, step 2: the show's page
        Item {
            anchors.fill: parent
            visible: vl.mode === "tv shows" && vl.selShow !== ""

            LinkText {
                id: backLink
                text: "‹ all shows"
                font.pixelSize: 15
                onClicked: vl.selShow = ""
            }
            AlbumArt {
                id: poster
                anchors { top: backLink.bottom; topMargin: 14 }
                width: 180
                height: 270
                source: vl.rev >= 0 && vl.selShow !== "" ? (library.posterFor("tv", vl.selShow)
                        || (vl.episodes.length > 0 ? vl.episodes[0].art : "")) : ""
                title: vl.selShow
                MouseArea {
                    anchors.fill: parent
                    acceptedButtons: Qt.RightButton
                    onClicked: (mouse) => {
                        var p = poster.mapToItem(null, mouse.x, mouse.y)
                        vl.showMenu(vl.selShow, p.x, p.y)
                    }
                }
            }
            Column {
                id: showInfo
                anchors { left: poster.right; leftMargin: 28; right: parent.right; top: poster.top }
                spacing: 10
                Text {
                    width: parent.width
                    elide: Text.ElideRight
                    text: vl.selShow.toLowerCase()
                    color: theme.text
                    font.pixelSize: 36
                    font.weight: Font.Light
                }
                Pivot {   // season tabs
                    items: vl.seasons.map(function(s) { return s.label })
                    current: {
                        for (var i = 0; i < vl.seasons.length; i++)
                            if (vl.seasons[i].season === vl.selSeason) return vl.seasons[i].label
                        return ""
                    }
                    size: 18
                    weight: Font.Normal
                    onPicked: (label) => {
                        for (var i = 0; i < vl.seasons.length; i++)
                            if (vl.seasons[i].label === label) vl.selSeason = vl.seasons[i].season
                    }
                }
                Row {
                    spacing: 24
                    LinkText {
                        visible: vl.episodes.length > 0
                        text: "play season"
                        color: theme.accent
                        onClicked: root.playVideo(vl.episodes[0], vl.episodes)
                    }
                    LinkText {
                        visible: vl.episodes.length > 0
                        text: "send season to zune"
                        onClicked: root.sendVideosToZune(vl.episodes)
                    }
                    LinkText {
                        visible: vl.episodes.length > 0
                        text: "delete season..."
                        onClicked: root.confirmDeleteFiles(vl.episodes)
                    }
                }
            }

            // episodes, with a frame from each
            ListView {
                id: episodeList
                anchors { left: showInfo.left; right: parent.right; top: showInfo.bottom; topMargin: 16; bottom: parent.bottom }
                clip: true
                spacing: 6
                boundsBehavior: Flickable.StopAtBounds
                model: vl.episodes
                delegate: Rectangle {
                    id: ep
                    required property var modelData
                    required property int index
                    width: episodeList.width
                    height: 96
                    color: epArea.containsMouse ? theme.hover : "transparent"
                    AlbumArt {
                        id: still
                        x: 4
                        anchors.verticalCenter: parent.verticalCenter
                        width: 152
                        height: 86
                        source: ep.modelData.art
                        title: ""
                    }
                    Column {
                        anchors { left: still.right; leftMargin: 16; right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter }
                        spacing: 4
                        Text {
                            width: parent.width
                            elide: Text.ElideRight
                            text: (ep.modelData.episode > 0 ? ep.modelData.episode + ".  " : "") + ep.modelData.title
                            color: root.videoItem && root.videoItem.path === ep.modelData.path ? theme.accent : theme.text
                            font.pixelSize: 16
                        }
                        Text {
                            text: ep.modelData.length
                            color: theme.dim
                            font.pixelSize: 13
                        }
                    }
                    MouseArea {
                        id: epArea
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        acceptedButtons: Qt.LeftButton | Qt.RightButton
                        onClicked: (mouse) => {
                            if (mouse.button === Qt.RightButton) {
                                var p = ep.mapToItem(null, mouse.x, mouse.y)
                                root.showMenu(root.mediaMenu([ep.modelData], "videos"), p.x, p.y)
                            } else {
                                root.playVideo(ep.modelData, vl.episodes)
                            }
                        }
                    }
                }
                Text {
                    anchors.centerIn: parent
                    visible: episodeList.count === 0
                    text: "no episodes"
                    color: theme.dim
                    font.pixelSize: 15
                }
            }
        }
    }
}
