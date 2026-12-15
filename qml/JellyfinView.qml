// collection > jellyfin: movies and TV shows from your Jellyfin server.
// Double-click streams it; right-click to download into your videos folder.
// Like a Jellyfin app: continue watching at the top, picks up where you left
// off, and marks things watched (all kept on the server, so it matches your
// other Jellyfin apps).
import QtQuick

Item {
    id: jf
    property string mode: "movies"     // movies | tv shows
    property var selShow: null
    property var selSeason: null

    // Search: one box per tab, so movies and TV shows each keep their own search.
    property string movieQuery: ""
    property string showQuery: ""
    readonly property string query: mode === "movies" ? movieQuery : showQuery
    function simple(t) { return String(t || "").toLowerCase().replace(/[^a-z0-9\u00c0-\u024f]+/g, " ").trim() }
    // Every word typed has to appear in the title (or the year), in any order.
    function matches(item, q) {
        var words = jf.simple(q).split(" ").filter(function(w) { return w !== "" })
        if (words.length === 0) return true
        var hay = " " + jf.simple(item.title) + " " + (item.year || "") + " "
        var squashed = hay.replace(/ /g, "")
        return words.every(function(w) { return hay.indexOf(w) >= 0 || squashed.indexOf(w) >= 0 })
    }
    readonly property var foundMovies: movieQuery === "" ? jellyfin.movies
        : jellyfin.movies.filter(function(m) { return jf.matches(m, jf.movieQuery) })
    readonly property var foundShows: showQuery === "" ? jellyfin.shows
        : jellyfin.shows.filter(function(m) { return jf.matches(m, jf.showQuery) })

    function focusGrid() {
        if (mode === "movies") movieGrid.takeFocus()
        else if (selShow === null) showGrid.takeFocus()
    }
    onModeChanged: Qt.callLater(focusGrid)
    function reload() { jellyfin.loadMovies(); jellyfin.loadShows(); jellyfin.loadHome() }
    Component.onCompleted: if (jellyfin.signedIn) reload()

    // ---- continue watching ----
    readonly property var continueMovies: jellyfin.resume.filter(function(i) { return i.type === "Movie" })
    // Episodes you're partway through, then the next episode of each show you're watching.
    readonly property var continueTv: {
        var out = [], seen = {}
        jellyfin.resume.forEach(function(i) {
            if (i.type === "Episode" && !seen[i.seriesId]) { seen[i.seriesId] = true; out.push(i) }
        })
        jellyfin.nextUp.forEach(function(i) {
            if (!seen[i.seriesId]) { seen[i.seriesId] = true; out.push(i) }
        })
        return out
    }
    readonly property bool continueWanted: mode === "movies"
        ? movieQuery === "" && continueMovies.length > 0
        : showQuery === "" && selShow === null && continueTv.length > 0
    readonly property var continueItems: mode === "movies" ? continueMovies : continueTv
    function minutesLeft(item) {
        var left = Math.round(((item.runtimeMs || 0) - (item.positionMs || 0)) / 60000)
        return left >= 60 ? Math.floor(left / 60) + " h " + (left % 60) + " min left" : left + " min left"
    }
    function episodeLabel(item) {
        return "s" + item.season + " · e" + item.episode + "  " + item.title
    }

    function pickShow(show) {
        selShow = show
        selSeason = null
        jellyfin.loadSeasons(show.id)
    }
    Connections {
        target: jellyfin
        function onSeasonsChanged() {
            if (jf.selShow && jellyfin.seasons.length > 0 && !jf.selSeason) {
                jf.selSeason = jellyfin.seasons[0]
                jellyfin.loadEpisodes(jf.selShow.id, jf.selSeason.id)
            }
        }
        function onShowsChanged() { }
        // A whole show or season was marked watched/unwatched: show the new checks.
        function onPlayedChanged(itemId) {
            if (jf.selShow && jf.selSeason && (itemId === jf.selShow.id || itemId === jf.selSeason.id))
                jellyfin.loadEpisodes(jf.selShow.id, jf.selSeason.id)
        }
        function onAccountChanged() { if (jellyfin.signedIn) jf.reload() }
    }

    // Download, put it on the Zune, delete the download. Nothing stays on this computer.
    function sendToZune(list) {
        if (!device.connected) {
            root.showMessage("connect your zune", "Plug in your Zune, then try again.")
            return
        }
        // Each one downloads, gets converted for the Zune, is sent, and the download is deleted.
        jellyfin.sendToZune(list)
    }

    function menuFor(list) {
        if (!list || list.length === 0) return []
        const one = list[0]
        const queue = one.kind === "tv" ? jellyfin.episodes : []
        var items = []
        if (!one.played && one.positionMs > 60000) {
            items.push({ text: "Resume from " + videoView.fmt(one.positionMs), action: function() { root.playVideo(one, queue) } })
            items.push({ text: "Play from the beginning", action: function() { root.playVideo(one, queue, true) } })
        } else {
            items.push({ text: "Play", action: function() { root.playVideo(one, queue, true) } })
        }
        if (!watchParty.active)
            items.push({ text: "Watch with friends", action: function() {
                watchParty.host()
                if (watchParty.hosting) root.playVideo(one, queue, one.played || one.positionMs <= 60000)
                else root.showMessage("watch party", watchParty.status)
            } })
        items.push(one.played
            ? { text: "Mark unwatched", action: function() { list.forEach(function(i) { jellyfin.markPlayed(i.id, false) }) } }
            : { text: "Mark watched", action: function() { list.forEach(function(i) { jellyfin.markPlayed(i.id, true) }) } })
        items.push({ text: "Download to my collection", action: function() { jellyfin.download(list) } })
        items.push({ text: "Send to Zune", action: function() { jf.sendToZune(list) } })
        return items
    }
    // Right-click a show poster or season tab: mark the whole thing.
    function showMenuFor(show, what) {
        return [
            { text: "Open", action: function() { jf.pickShow(show) } },
            { text: "Mark " + what + " watched", action: function() { jellyfin.markPlayed(show.id, true) } },
            { text: "Mark " + what + " unwatched", action: function() { jellyfin.markPlayed(show.id, false) } }
        ]
    }


    // Not signed in yet: point to settings.
    Column {
        visible: !jellyfin.signedIn
        width: Math.min(parent.width, 560)
        spacing: 14
        Text {
            text: "jellyfin"
            font.pixelSize: 26
            font.weight: Font.Light
            color: theme.text
        }
        Text {
            width: parent.width
            wrapMode: Text.WordWrap
            text: "Sign in to your Jellyfin server in settings to browse its movies and TV shows here, stream them, "
                  + "and download them to your collection so they can go on your Zune."
            color: theme.text
            font.pixelSize: 14
        }
        LinkText {
            text: "open settings"
            color: theme.accent
            font.pixelSize: 16
            onClicked: root.openSettings("jellyfin")
        }
    }

    Item {
        anchors.fill: parent
        visible: jellyfin.signedIn

        Row {
            id: top
            spacing: 36
            Pivot {
                items: ["movies", "tv shows"]
                current: jf.mode
                size: 13
                weight: Font.DemiBold
                onPicked: (name) => jf.mode = name
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: jellyfin.status !== "" ? jellyfin.status
                    : jellyfin.loading ? "loading from " + jellyfin.server + "..."
                    : jellyfin.user + " on " + jellyfin.server
                color: theme.dim
                font.pixelSize: 12
            }
            LinkText {
                anchors.verticalCenter: parent.verticalCenter
                visible: jellyfin.status.indexOf("downloading") === 0
                text: "cancel downloads"
                font.pixelSize: 12
                onClicked: jellyfin.cancelDownloads()
            }
            LinkText {
                anchors.verticalCenter: parent.verticalCenter
                text: "refresh"
                font.pixelSize: 12
                onClicked: jf.reload()
            }
        }

        Rectangle {
            id: searchBox
            anchors { right: parent.right; verticalCenter: top.verticalCenter }
            visible: jf.mode === "movies" || jf.selShow === null
            width: 260
            height: 32
            radius: 16
            color: "transparent"
            border.width: 1
            border.color: searchInput.activeFocus ? theme.accent : theme.faint
            Text {   // magnifier
                id: glass
                anchors { left: parent.left; leftMargin: 12; verticalCenter: parent.verticalCenter }
                text: "\u2315"
                color: theme.dim
                font.pixelSize: 16
            }
            TextInput {
                id: searchInput
                anchors { left: glass.right; leftMargin: 8; right: clearSearch.left; rightMargin: 6; verticalCenter: parent.verticalCenter }
                text: jf.query
                color: theme.text
                font.pixelSize: 14
                clip: true
                selectByMouse: true
                selectionColor: theme.accent
                onTextEdited: {
                    if (jf.mode === "movies") jf.movieQuery = text
                    else jf.showQuery = text
                }
                // Show the right tab's search when switching between movies and TV shows.
                Connections {
                    target: jf
                    function onQueryChanged() { if (searchInput.text !== jf.query) searchInput.text = jf.query }
                }
                Keys.onEscapePressed: {
                    if (jf.mode === "movies") jf.movieQuery = ""
                    else jf.showQuery = ""
                    jf.focusGrid()
                }
                // Down arrow or Enter: from the search box into the results.
                Keys.onDownPressed: jf.focusGrid()
                Keys.onReturnPressed: jf.focusGrid()
                Keys.onEnterPressed: jf.focusGrid()
                Text {   // placeholder
                    anchors.verticalCenter: parent.verticalCenter
                    visible: searchInput.text === "" && !searchInput.activeFocus
                    text: jf.mode === "movies" ? "search movies" : "search tv shows"
                    color: theme.dim
                    font.pixelSize: 14
                }
            }
            Text {
                id: clearSearch
                anchors { right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter }
                visible: jf.query !== ""
                text: "\u2715"
                color: clearArea.containsMouse ? theme.accent : theme.dim
                font.pixelSize: 13
                MouseArea {
                    id: clearArea
                    anchors { fill: parent; margins: -6 }
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: {
                        if (jf.mode === "movies") jf.movieQuery = ""
                        else jf.showQuery = ""
                    }
                }
            }
        }

        // continue watching: a strip of wide pictures to jump back in. Click plays.
        // It sits above the movie / show posters and scrolls away with them.
        Component {
            id: continueStrip
            Column {
                id: continueRow
                spacing: 8
                ColumnHeader { width: continueRow.width; text: "CONTINUE WATCHING" }
                ListView {
                    id: strip
                    width: continueRow.width
                    height: 112 + 46
                    orientation: ListView.Horizontal
                    spacing: 16
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    // The wheel scrolls the page (so the strip scrolls away);
                    // sideways scrolling or shift + wheel moves along the strip.
                    interactive: false
                    MouseArea {
                        parent: strip      // over the strip itself, not its moving contents
                        anchors.fill: parent
                        z: 10
                        acceptedButtons: Qt.NoButton
                        onWheel: (wheel) => {
                            var dx = wheel.angleDelta.x
                            if (wheel.modifiers & Qt.ShiftModifier) dx = wheel.angleDelta.y
                            if (Math.abs(dx) > Math.abs(wheel.angleDelta.y) || (wheel.modifiers & Qt.ShiftModifier)) {
                                var maxX = Math.max(0, strip.contentWidth - strip.width)
                                strip.contentX = Math.max(0, Math.min(maxX, strip.contentX - dx))
                            } else {
                                wheel.accepted = false
                            }
                        }
                    }
                    model: jf.continueItems
                    delegate: Item {
                        id: tile
                        required property var modelData
                        width: 200
                        height: strip.height
                        readonly property bool isEpisode: modelData.type === "Episode"
                        readonly property bool partway: !modelData.played && (modelData.positionMs || 0) > 60000
                        AlbumArt {
                            id: pic
                            width: 200
                            height: 112
                            source: tile.modelData.wideArt
                            title: tile.isEpisode ? tile.modelData.show : tile.modelData.title
                            selected: tileArea.containsMouse
                        }
                        Rectangle {   // how far in
                            anchors { left: pic.left; right: pic.right; bottom: pic.bottom }
                            visible: tile.partway
                            height: 4
                            color: "#99000000"
                            Rectangle { height: parent.height; width: parent.width * (tile.modelData.progress || 0); color: theme.accent }
                        }
                        Text {
                            anchors { top: pic.bottom; topMargin: 6 }
                            width: 200
                            elide: Text.ElideRight
                            text: tile.isEpisode ? tile.modelData.show : tile.modelData.title
                            color: theme.text
                            font.pixelSize: 13
                        }
                        Text {
                            anchors { top: pic.bottom; topMargin: 24 }
                            width: 200
                            elide: Text.ElideRight
                            text: tile.isEpisode
                                  ? (tile.partway ? "" : "next up · ") + jf.episodeLabel(tile.modelData)
                                  : jf.minutesLeft(tile.modelData)
                            color: theme.dim
                            font.pixelSize: 12
                        }
                        MouseArea {
                            id: tileArea
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            acceptedButtons: Qt.LeftButton | Qt.RightButton
                            onClicked: (mouse) => {
                                if (mouse.button === Qt.RightButton) {
                                    var p = tile.mapToItem(null, mouse.x, mouse.y)
                                    root.showMenu(jf.menuFor([tile.modelData]), p.x, p.y)
                                } else {
                                    root.playVideo(tile.modelData, [])
                                }
                            }
                        }
                    }
                }
            }
        }

        // Watch parties: ones friends are hosting (join), or the one you're in.
        Column {
            id: partyBar
            anchors { top: top.bottom; topMargin: visible ? 14 : 0; left: parent.left; right: parent.right }
            visible: watchParty.active || watchParty.parties.length > 0
            height: visible ? implicitHeight : 0
            spacing: 6
            Repeater {
                model: watchParty.active ? [] : watchParty.parties
                delegate: Row {
                    required property var modelData
                    spacing: 18
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: modelData.name + " is hosting a watch party" + (modelData.title ? ": " + modelData.title : "")
                        color: theme.text
                        font.pixelSize: 15
                    }
                    LinkText {
                        anchors.verticalCenter: parent.verticalCenter
                        text: "join"
                        color: theme.accent
                        font.pixelSize: 15
                        onClicked: watchParty.join(modelData.id)
                    }
                }
            }
            Row {
                visible: watchParty.active
                spacing: 18
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: (watchParty.hosting ? "your watch party" : watchParty.hostName + "'s watch party")
                          + (watchParty.title ? ": " + watchParty.title : "") + "  ·  " + watchParty.status
                    color: theme.text
                    font.pixelSize: 15
                }
                LinkText {
                    anchors.verticalCenter: parent.verticalCenter
                    text: watchParty.hosting ? "end it" : "leave"
                    font.pixelSize: 15
                    onClicked: watchParty.leave()
                }
            }
        }

        Item {
            anchors { top: partyBar.bottom; topMargin: 14; left: parent.left; right: parent.right; bottom: parent.bottom }

            AlbumGrid {
                id: movieGrid
                anchors.fill: parent
                visible: jf.mode === "movies"
                header: "MOVIE  ·  DOUBLE-CLICK TO WATCH, RIGHT-CLICK TO DOWNLOAD"
                emptyText: jellyfin.loading ? "loading..."
                         : jf.movieQuery !== "" ? "no movies match \"" + jf.movieQuery + "\""
                         : "no movies on this server"
                tile: 150
                aspect: 1.5
                albums: jf.foundMovies
                topStrip: jf.mode === "movies" && jf.continueWanted ? continueStrip : null
                onActivated: (m) => root.playVideo(m, [])
                onContextMenu: (m, x, y) => root.showMenu(jf.menuFor([m]), x, y)
            }

            // tv shows, step 1: a grid of show posters
            AlbumGrid {
                id: showGrid
                anchors.fill: parent
                visible: jf.mode === "tv shows" && jf.selShow === null
                header: "SHOW  ·  CLICK TO OPEN"
                emptyText: jellyfin.loading ? "loading..."
                         : jf.showQuery !== "" ? "no TV shows match \"" + jf.showQuery + "\""
                         : "no TV shows on this server"
                tile: 150
                aspect: 1.5
                albums: jf.foundShows
                topStrip: jf.mode === "tv shows" && jf.continueWanted ? continueStrip : null
                onPicked: (show) => jf.pickShow(show)
                onActivated: (show) => jf.pickShow(show)
                onContextMenu: (show, x, y) => root.showMenu(jf.showMenuFor(show, "show"), x, y)
            }

            // tv shows, step 2: the show's page
            Item {
                anchors.fill: parent
                visible: jf.mode === "tv shows" && jf.selShow !== null

                LinkText {
                    id: backLink
                    text: "‹ all shows"
                    font.pixelSize: 15
                    onClicked: { jf.selShow = null; jf.selSeason = null }
                }
                AlbumArt {
                    id: poster
                    anchors { top: backLink.bottom; topMargin: 14 }
                    width: 180
                    height: 270
                    source: jf.selShow ? jf.selShow.art : ""
                    title: jf.selShow ? jf.selShow.title : ""
                }
                Column {
                    id: showInfo
                    anchors { left: poster.right; leftMargin: 28; right: parent.right; top: poster.top }
                    spacing: 10
                    Text {
                        width: parent.width
                        elide: Text.ElideRight
                        text: jf.selShow ? String(jf.selShow.title).toLowerCase() : ""
                        color: theme.text
                        font.pixelSize: 36
                        font.weight: Font.Light
                    }
                    Text {
                        visible: text !== ""
                        text: jf.selShow && jf.selShow.year > 0 ? String(jf.selShow.year) : ""
                        color: theme.dim
                        font.pixelSize: 14
                    }
                    Pivot {   // season tabs
                        items: jellyfin.seasons.map(function(s) { return String(s.title).toLowerCase() })
                        current: jf.selSeason ? String(jf.selSeason.title).toLowerCase() : ""
                        size: 18
                        weight: Font.Normal
                        onPicked: (name) => {
                            for (var i = 0; i < jellyfin.seasons.length; i++)
                                if (String(jellyfin.seasons[i].title).toLowerCase() === name) {
                                    jf.selSeason = jellyfin.seasons[i]
                                    jellyfin.loadEpisodes(jf.selShow.id, jf.selSeason.id)
                                    break
                                }
                        }
                    }
                    Row {
                        spacing: 24
                        LinkText {
                            visible: jellyfin.episodes.length > 0
                            text: "play season"
                            color: theme.accent
                            onClicked: root.playVideo(jellyfin.episodes[0], jellyfin.episodes)
                        }
                        LinkText {
                            visible: jellyfin.episodes.length > 0
                            text: "download season"
                            onClicked: jellyfin.download(jellyfin.episodes)
                        }
                        LinkText {
                            visible: jellyfin.episodes.length > 0
                            text: "send season to zune"
                            onClicked: jf.sendToZune(jellyfin.episodes)
                        }
                        LinkText {
                            id: seasonMark
                            visible: jellyfin.episodes.length > 0 && jf.selSeason !== null
                            readonly property bool allWatched: jellyfin.episodes.every(function(e) { return e.played })
                            text: allWatched ? "mark season unwatched" : "mark season watched"
                            onClicked: jellyfin.markPlayed(jf.selSeason.id, !allWatched)
                        }
                    }
                }

                // episodes, with a still from each
                ListView {
                    id: episodeList
                    anchors { left: showInfo.left; right: parent.right; top: showInfo.bottom; topMargin: 16; bottom: parent.bottom }
                    clip: true
                    spacing: 6
                    boundsBehavior: Flickable.StopAtBounds
                    model: shown
                    // Same season refreshed (watched marks): stay where you were.
                    property var shown: jellyfin.episodes
                    Connections {
                        target: jellyfin
                        function onEpisodesChanged() {
                            const list = jellyfin.episodes
                            const same = list.length > 0 && episodeList.shown.length > 0
                                         && list[0].id === episodeList.shown[0].id
                            const y = episodeList.contentY
                            episodeList.shown = list
                            if (same) {
                                episodeList.forceLayout()
                                episodeList.contentY = Math.max(0, Math.min(y, episodeList.contentHeight - episodeList.height))
                            }
                        }
                    }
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
                        Rectangle {   // how far in
                            anchors { left: still.left; right: still.right; bottom: still.bottom }
                            visible: !ep.modelData.played && (ep.modelData.progress || 0) > 0.01
                            height: 4
                            color: "#99000000"
                            Rectangle { height: parent.height; width: parent.width * (ep.modelData.progress || 0); color: theme.accent }
                        }
                        Rectangle {   // watched
                            anchors { right: still.right; top: still.top; margins: 5 }
                            visible: ep.modelData.played === true
                            width: 22; height: 22; radius: 11
                            color: theme.accent
                            Text { anchors.centerIn: parent; text: "\u2713"; color: "#FFFFFF"; font.pixelSize: 13; font.bold: true }
                        }
                        Column {
                            anchors { left: still.right; leftMargin: 16; right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter }
                            spacing: 4
                            Text {
                                width: parent.width
                                elide: Text.ElideRight
                                text: (ep.modelData.episode > 0 ? ep.modelData.episode + ".  " : "") + ep.modelData.title
                                color: root.videoItem && root.videoItem.id === ep.modelData.id ? theme.accent : theme.text
                                font.pixelSize: 16
                            }
                            Text {
                                text: ep.modelData.played ? ep.modelData.length + "  ·  watched"
                                    : (ep.modelData.positionMs || 0) > 60000 ? ep.modelData.length + "  ·  " + jf.minutesLeft(ep.modelData)
                                    : ep.modelData.length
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
                                    root.showMenu(jf.menuFor([ep.modelData]), p.x, p.y)
                                } else {
                                    root.playVideo(ep.modelData, jellyfin.episodes)
                                }
                            }
                        }
                    }
                    Text {
                        anchors.centerIn: parent
                        visible: jellyfin.episodes.length === 0
                        text: jellyfin.loading ? "loading..." : "no episodes"
                        color: theme.dim
                        font.pixelSize: 15
                    }
                }
            }
        }
    }
}
