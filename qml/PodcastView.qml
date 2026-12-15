// collection > podcasts: a grid of your podcasts (subscriptions from RSS plus
// any show folders already in your podcasts folder). Click one for its page:
// every episode in the feed, the newest three downloaded, the rest stream or
// download on request.
import QtQuick

Item {
    id: pv
    property string selected: ""     // show folder name
    readonly property int rev: library.revision
    readonly property int prev: podcasts.revision

    readonly property var subscribed: prev >= 0 ? podcasts.shows() : []
    readonly property var showNames: {
        var names = []
        var seen = {}
        for (var i = 0; i < subscribed.length; i++) {
            names.push(subscribed[i].folder)
            seen[subscribed[i].folder.toLowerCase()] = true
        }
        var local = rev >= 0 ? library.mediaGroups("podcasts") : []
        for (var j = 0; j < local.length; j++)
            if (!seen[local[j].toLowerCase()]) names.push(local[j])
        names.sort(function(a, b) { return a.toLowerCase().localeCompare(b.toLowerCase()) })
        return names
    }
    readonly property var show: (prev >= 0 && selected !== "") ? podcasts.showByTitle(selected) : ({})
    readonly property bool isFeed: show.feedUrl !== undefined
    readonly property var items: {
        if (rev < 0 || prev < 0 || selected === "") return []
        if (isFeed) return podcasts.episodes(show.feedUrl)
        return Array.prototype.filter.call(library.mediaItems("podcasts"),
                                           function(it) { return it.group === pv.selected })
    }

    // Back to the grid if the open podcast goes away (unsubscribed).
    onShowNamesChanged: if (selected !== "" && showNames.indexOf(selected) < 0) selected = ""

    // Grid tiles: cover, title, and how many episodes are here.
    readonly property var tiles: showNames.map(function(name) {
        var s = (prev >= 0) ? podcasts.showByTitle(name) : ({})
        var feed = s.feedUrl !== undefined
        return {
            title: feed ? s.title : name,
            artist: feed ? (s.downloadedCount + " of " + s.episodeCount + " downloaded") : "in your podcasts folder",
            art: feed ? (s.image || "") : "",
            folder: name
        }
    })

    function play(list, index) {
        root.playMedia(list, index)
        if (isFeed && list[index].guid)
            podcasts.setPlayed(show.feedUrl, [list[index].guid], true)
    }

    // ---- top line: status and add ----
    Row {
        id: topRow
        spacing: 24
        LinkText {
            visible: pv.selected !== ""
            text: "‹ all podcasts"
            font.pixelSize: 15
            onClicked: pv.selected = ""
        }
        LinkText {
            text: "+ add podcast"
            color: theme.accent
            font.pixelSize: 15
            onClicked: root.promptAddPodcast()
        }
        Text {
            anchors.verticalCenter: parent.verticalCenter
            visible: podcasts.status !== ""
            text: podcasts.status
            color: theme.dim
            font.pixelSize: 12
        }
    }

    // ---- all podcasts: a grid of covers ----
    AlbumGrid {
        anchors { left: parent.left; right: parent.right; top: topRow.bottom; topMargin: 12; bottom: parent.bottom }
        visible: pv.selected === ""
        header: "PODCAST"
        tile: 150
        albums: pv.tiles
        emptyText: "no podcasts yet. click \"+ add podcast\" to search for a show or paste its RSS feed address."
        onPicked: (t) => pv.selected = t.folder
        onActivated: (t) => pv.selected = t.folder
        onContextMenu: (t, x, y) => {
            var s = podcasts.showByTitle(t.folder)
            if (s.feedUrl !== undefined) {
                root.showMenu(root.podcastShowMenu(s), x, y)
            } else {
                // a show that's only files in your podcasts folder
                const files = Array.prototype.filter.call(library.mediaItems("podcasts"),
                                                          function(it) { return it.group === t.folder })
                root.showMenu([
                    { text: "Open", action: function() { pv.selected = t.folder } },
                    { text: files.length === 1 ? "Send to Zune" : "Send " + files.length + " to Zune",
                      enabled: files.length > 0, action: function() { root.sendPodcastsToZune(files) } },
                    { separator: true },
                    { text: "Remove podcast", enabled: files.length > 0, action: function() { root.confirmDeleteFiles(files) } }
                ], x, y)
            }
        }
    }

    // ---- one podcast: its page ----
    Item {
        anchors { left: parent.left; right: parent.right; top: topRow.bottom; topMargin: 12; bottom: parent.bottom }
        visible: pv.selected !== ""

        // ---- episodes ----
        Item {
            anchors.fill: parent

            Item {
                id: showHeader
                width: parent.width
                height: pv.isFeed ? 150 : 0
                visible: pv.isFeed
                AlbumArt {
                    id: cover
                    width: 136
                    height: 136
                    source: pv.show.image || ""
                    title: pv.show.title || ""
                }
                Column {
                    anchors { left: cover.right; leftMargin: 18; right: parent.right; top: parent.top }
                    spacing: 4
                    Text {
                        width: parent.width
                        elide: Text.ElideRight
                        text: String(pv.show.title || "").toLowerCase()
                        color: theme.text
                        font.pixelSize: 28
                        font.weight: Font.Light
                    }
                    Text {
                        width: parent.width
                        elide: Text.ElideRight
                        visible: text !== ""
                        text: pv.show.author || ""
                        color: theme.dim
                        font.pixelSize: 14
                    }
                    Row {
                        spacing: 18
                        topPadding: 6
                        LinkText { text: "refresh"; onClicked: podcasts.refresh(pv.show.feedUrl) }
                        LinkText {
                            text: "download all"
                            onClicked: {
                                var guids = []
                                for (var i = 0; i < pv.items.length; i++)
                                    if (!pv.items[i].downloaded) guids.push(pv.items[i].guid)
                                podcasts.download(pv.show.feedUrl, guids)
                            }
                        }
                        LinkText { text: "remove podcast"; onClicked: root.confirmUnsubscribe(pv.show) }
                    }
                }
            }

            SongList {
                anchors { left: parent.left; right: parent.right; top: showHeader.bottom; bottom: parent.bottom }
                entries: pv.items
                header: "EPISODE"
                artistHeader: pv.isFeed ? "DATE" : "SHOW"
                albumHeader: "STATUS"
                showArtist: true
                showAlbum: pv.isFeed
                showRating: false
                emptyText: "no episodes"
                onActivated: (i) => pv.play(pv.items, i)
                onContextMenu: (picked, x, y) => {
                    if (pv.isFeed) root.showMenu(root.podcastMenu(picked, pv.show), x, y)
                    else root.showMenu(root.mediaMenu(picked, "podcasts"), x, y)
                }
                onDeletePressed: (picked) => {
                    if (pv.isFeed) root.confirmDeleteEpisodes(pv.show, picked)
                    else root.confirmDeleteFiles(picked)
                }
            }
        }
    }
}
