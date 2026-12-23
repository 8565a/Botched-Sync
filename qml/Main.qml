// zunesync main window: Zune-style pivots on top, content in the middle,
// device and playback bar along the bottom.
import QtQuick

Window {
    id: root
    width: 1280
    height: 800
    minimumWidth: 1000
    minimumHeight: 640
    visible: !background.startHidden   // started at login with --background: just the tray icon
    title: nowPlaying && nowPlaying.title ? nowPlaying.title + " - Botched Sync" : "Botched Sync"
    color: theme.bg

    QtObject {
        id: theme
        readonly property bool dark: library.darkTheme
        readonly property color bg: dark ? "#121212" : "#FFFFFF"
        readonly property color text: dark ? "#F2F2F2" : "#1B1B1B"
        readonly property color dim: dark ? "#7A7A7A" : "#9A9A9A"
        readonly property color faint: dark ? "#2B2B2B" : "#E9E9E9"
        readonly property color hover: dark ? "#1E1E1E" : "#F5F5F5"
        readonly property color accent: "#EC008C"   // zune pink
        readonly property color accent2: "#F7941D"  // zune orange
    }

    // ---- navigation ----
    property string page: "collection"      // quickplay | collection | device | settings
    property string section: "music"        // music | videos | podcasts | audiobooks
    // jellyfin, friends and requests only show once they're set up in settings:
    // jellyfin needs a sign-in; friends and requests need friend sync turned on
    // with a server and group code.
    readonly property bool friendSyncReady: friends.enabled && friends.server !== "" && friends.group !== ""
    readonly property var sections: {
        var s = ["music", "videos", "podcasts", "audiobooks"]
        if (jellyfin.signedIn) s.push("jellyfin")
        if (friendSyncReady) s.push("friends", "requests")
        return s
    }
    // If a tab goes away (signed out, friend sync turned off), go back to music.
    onSectionsChanged: if (sections.indexOf(section) < 0) section = "music"
    property string musicMode: "artists"    // artists | albums | songs | genres
    property string videoMode: "movies"     // movies | tv shows | other videos

    // ---- podcast episode page (Podcasting 2.0: chapters, transcript, people, support) ----
    property var episodeItem: null          // the episode whose page is open
    property var extras: ({})               // guid -> { chapters: [], transcript: [] }
    onPageChanged: episodeItem = null
    onSectionChanged: episodeItem = null
    function hasExtras(ep) { return ep && ep.podcast && (ep.chaptersUrl || ep.transcriptUrl) }
    function loadExtras(ep) {
        if (!hasExtras(ep) || extras[ep.guid] !== undefined) return
        var copy = Object.assign({}, extras)
        copy[ep.guid] = { chapters: [], transcript: [], loading: true }
        extras = copy
        podcasts.loadExtras(ep.guid, ep.chaptersUrl || "", ep.transcriptUrl || "", ep.transcriptType || "")
    }
    function openEpisode(ep) {
        loadExtras(ep)
        episodeItem = ep
    }
    function isPlayingEpisode(ep) { return ep && nowPlaying && nowPlaying.guid === ep.guid }
    // Jump to a spot in an episode, starting it first if something else is playing.
    function seekEpisode(ep, ms) {
        if (!isPlayingEpisode(ep))
            playMedia([ep], 0)
        player.setPosition(ms)
        player.play()
    }
    // The chapter playing right now (for the bottom bar and the episode page).
    readonly property var nowChapters: nowPlaying && nowPlaying.guid && extras[nowPlaying.guid]
                                       ? extras[nowPlaying.guid].chapters : []
    readonly property int nowChapterIndex: {
        var pos = player.position, found = -1
        for (var i = 0; i < nowChapters.length; i++)
            if (nowChapters[i].start <= pos + 250) found = i
        return found
    }
    readonly property var nowChapter: nowChapterIndex >= 0 ? nowChapters[nowChapterIndex] : null
    onNowPlayingChanged: {
        dropFinishedDownloads()   // a played podcast episode that was still playing: its download goes now
        if (hasExtras(nowPlaying)) loadExtras(nowPlaying)
        party.setNowPlaying(nowPlaying || {})   // hosting a listen party: everyone hears it too
    }

    // ---- playback ----
    property var queue: []
    property int queueIndex: -1
    readonly property var nowPlaying: (queueIndex >= 0 && queueIndex < queue.length) ? queue[queueIndex] : null
    readonly property bool playing: player.playing   // player = libmpv, from C++

    // Shuffle works like the Zune: the current song keeps playing and the rest
    // of the list plays in random order, each song once, until all have played.
    // Turning shuffle off returns to the list's own order from the current song.
    property var listOrder: []   // the list as you picked it (queue may be shuffled)

    function shuffledCopy(list) {
        var out = Array.prototype.slice.call(list)
        for (var i = out.length - 1; i > 0; i--) {
            var j = Math.floor(Math.random() * (i + 1))
            var t = out[i]; out[i] = out[j]; out[j] = t
        }
        return out
    }
    function withoutItem(list, item) {
        var out = Array.prototype.slice.call(list)
        var k = out.indexOf(item)
        if (k >= 0) out.splice(k, 1)
        return out
    }
    // November 30 to December 20: "your year" sits next to settings
    property bool yearSeason: false
    function updateYearSeason() {
        const d = new Date(), m = d.getMonth(), day = d.getDate()
        // starts with 2027 (2026 was skipped: it only began counting in December)
        yearSeason = d.getFullYear() >= 2027 && ((m === 10 && day >= 30) || (m === 11 && day <= 20))
    }
    Component.onCompleted: updateYearSeason()
    // "your year" is ready on November 30: say so once (here and as a desktop notification).
    function checkYearReady() {
        const y = playStats.currentYear() - ((new Date().getMonth() === 11) ? 1 : 0)   // in December: the year that just ended
        if (y < 2027) return   // 2026 is skipped: nothing to show yet
        const w = playStats.wrapped(y)
        if (!w.ready || library.setting("wrappedShown/" + y, false) === true || library.setting("wrappedShown/" + y, false) === "true") return
        library.setSetting("wrappedShown/" + y, true)
        library.notify("your " + y + " is ready", "See what you listened to and watched this year in Botched Sync.")
        openDialog(confirmDialog, { title: "your " + y + " is ready",
                                    message: "Your top songs, artists, podcasts, books, shows and movies from December 1 to November 30.",
                                    confirmText: "see it", cancelText: "later",
                                    onConfirm: function() { root.page = "wrapped" } })
    }
    Timer { interval: 60 * 60 * 1000; repeat: true; running: true; triggeredOnStart: false
            onTriggered: { root.updateYearSeason(); root.checkYearReady() } }
    Timer { interval: 8000; running: true; onTriggered: root.checkYearReady() }   // a moment after starting
    // "your year": a play counts once 30 seconds (or half of something shorter) have played
    property bool playCounted: false
    function countPlay() {
        const np = nowPlaying
        if (playCounted || !np || player.duration <= 0) return
        if (player.position < Math.min(30000, player.duration / 2)) return
        playCounted = true
        if (np.feedUrl || np.guid || np.kind === "podcasts")          // a podcast episode
            playStats.recordListen("podcast", np.title, np.show || np.group || np.artist || "", player.duration)
        else if (np.book || np.partNo || np.kind === "audiobooks")     // audiobooks count by time (bookTime)
            return
        else if (np.title)
            playStats.recordPlay(np.title, np.artist || "", np.album || "", player.duration)
    }
    // Audiobooks count by the time you actually listen: added up as it plays,
    // saved each minute and when you move on.
    property real bookMs: 0
    property real bookLastPos: -1
    property var bookItem: null
    function isBook(np) { return np && (np.book || np.partNo || np.kind === "audiobooks") }
    function bookTick() {
        const np = nowPlaying
        if (!isBook(np) || !player.playing) { bookLastPos = -1; return }
        if (bookItem !== np) { flushBookTime(); bookItem = np }
        const pos = player.position
        if (bookLastPos >= 0) {
            const d = pos - bookLastPos
            if (d > 0 && d < 5000) bookMs += d   // jumps (seeking) don't count
        }
        bookLastPos = pos
        if (bookMs >= 60000) flushBookTime()
    }
    function flushBookTime() {
        if (bookItem && bookMs >= 1000)
            playStats.recordBookTime(bookItem.book || bookItem.album || bookItem.group || bookItem.title,
                                     bookItem.author || bookItem.artist || "", bookMs)
        bookMs = 0
    }
    function playAt(i) {
        if (i < 0 || i >= queue.length) return
        flushBookTime()
        bookLastPos = -1
        playCounted = false
        queueIndex = i
        player.source = queue[i].url
        player.play()
    }
    // Start playing a list (songs, album, playlist, episodes) from one item.
    function playList(list, index) {
        if (!list || index < 0 || index >= list.length)
            return
        listOrder = Array.prototype.slice.call(list)
        if (library.shuffle) {
            const first = listOrder[index]
            queue = [first].concat(shuffledCopy(withoutItem(listOrder, first)))
            playAt(0)
        } else {
            queue = listOrder
            playAt(index)
        }
    }
    function shuffleAll() {
        const all = library.songs("", "")
        if (all.length === 0) { showMessage("nothing to shuffle", "Your music collection is empty."); return }
        library.shuffle = true
        playList(all, Math.floor(Math.random() * all.length))
    }
    function setShuffle(on) {
        library.shuffle = on
        const cur = nowPlaying
        if (!cur) return
        if (on) {
            queue = [cur].concat(shuffledCopy(withoutItem(listOrder, cur)))
            queueIndex = 0
        } else {
            queue = listOrder
            queueIndex = Math.max(0, listOrder.indexOf(cur))
        }
    }
    function togglePlay() {
        if (playing)
            player.pause()
        else if (nowPlaying)
            player.play()
    }
    function next() {
        // In a file with chapters (an audiobook), next goes to the next chapter first.
        const ch = player.chapters
        if (ch.length > 1 && player.chapter >= 0 && player.chapter + 1 < ch.length) {
            player.setPosition(ch[player.chapter + 1].ms)
            return
        }
        if (queueIndex + 1 < queue.length) {
            playAt(queueIndex + 1)
        } else if (library.repeat && listOrder.length > 0) {
            if (library.shuffle) queue = shuffledCopy(listOrder)   // fresh order each time around
            playAt(0)
        }
    }
    function previous() {
        // Chapters: back to the start of this one, or (near its start) the one before.
        const ch = player.chapters
        if (ch.length > 1 && player.chapter >= 0) {
            const start = ch[player.chapter].ms
            if (player.position - start > 3000) { player.setPosition(start); return }
            if (player.chapter > 0) { player.setPosition(ch[player.chapter - 1].ms); return }
        }
        if (player.position > 3000 || (queueIndex <= 0 && !library.repeat))
            player.setPosition(0)
        else if (queueIndex <= 0)
            playAt(queue.length - 1)
        else
            playAt(queueIndex - 1)
    }

    // ---- video ----
    property var videoItem: null
    property int visibilityBeforeFull: Window.Windowed
    function isVideo(url) {
        return /\.(mp4|m4v|mov|mkv|webm|avi|wmv|mpg|mpeg)(\?|#|$)/i.test(String(url))
    }
    // TV episodes play on to the next episode and stop at the end of the
    // season; movies and other videos stop after one.
    property var videoQueue: []
    property int videoIndex: -1
    readonly property var nextVideo: (videoIndex >= 0 && videoIndex + 1 < videoQueue.length) ? videoQueue[videoIndex + 1] : null
    // fromStart: ignore where you left off.
    // startMs: start exactly there (joining a watch party partway).
    function playVideo(item, list, fromStart, startMs) {
        player.pause()
        videoQueue = []
        videoIndex = -1
        if (item.kind === "tv" && list && list.length > 0) {
            const season = list.filter(function(e) { return e.show === item.show && e.season === item.season })
            for (var i = 0; i < season.length; i++)
                if (season[i].path === item.path) { videoQueue = season; videoIndex = i; break }
        }
        // A Jellyfin episode on its own (from continue watching): fetch its
        // season so it plays on to the next episode.
        if (item.jellyfin && item.kind === "tv" && videoQueue.length === 0)
            jellyfin.fetchSeason(item.seriesId, item.seasonId, item.id)
        videoItem = item
        videoView.open(item, fromStart === true, startMs)
    }
    Connections {
        target: watchParty
        // in a friend's watch party: open what they put on, at their spot
        function onOpenItem(item, posMs, playing) { root.playVideo(item, [], true, posMs) }
        function onCloseVideo() {
            const why = watchParty.status
            if (root.videoItem) videoView.close()
            root.showMessage("watch party over", why)
        }
    }
    function playNextVideo() {
        if (!nextVideo) return false
        const item = nextVideo
        videoIndex = videoIndex + 1
        videoItem = item
        videoView.open(item)
        return true
    }
    // Audiobooks start where you are in them (here or on your phone): the part, then the spot.
    // The place is kept every 10 seconds so the phone can carry on from it (phonebooks.cpp).
    property real bookLastSave: 0
    function timeText(ms) {
        const s = Math.floor(ms / 1000), h = Math.floor(s / 3600), m = Math.floor(s / 60) % 60, sec = s % 60
        return (h > 0 ? h + ":" + (m < 10 ? "0" : "") : "") + m + ":" + (sec < 10 ? "0" : "") + sec
    }
    function playBook(b) {
        const parts = library.bookParts(b.key)
        if (parts.length === 0) return
        const spot = library.bookPosition(parts[0].infoKey)
        var i = spot.part > 0 ? Math.min(spot.part, parts.length) - 1 : 0
        // a book plays in order, even with shuffle on
        listOrder = Array.prototype.slice.call(parts)
        queue = listOrder
        playAt(i)
        bookLastSave = Date.now()   // nothing saved until it's had time to get there
        if ((spot.ms || 0) > 5000) player.setPosition(spot.ms)   // waits for the file to load
    }
    function bookSpotTick() {
        const np = nowPlaying
        if (!isBook(np) || !np.infoKey) return
        if (Date.now() - bookLastSave > 10000 && player.position > 0) {
            bookLastSave = Date.now()
            library.saveBookPosition(np.infoKey, np.partNo || 1, player.position)
        }
    }
    // Podcast episodes start where you stopped (here or on your phone), and the spot is
    // kept every 10 seconds so the phone can carry on from it (phonepodcasts.cpp).
    property string podResumeFor: ""
    property real podLastSave: 0
    // Played (finished here, on the Zune, on the phone, or marked by hand): the episode's
    // download goes (to the trash) here, the phone drops its copy, and it comes off the
    // Zune the next time that's plugged in. One that's playing right now goes when it ends.
    property var podPlayedPending: ({})   // guid -> feed, played but still playing
    function markPodcastsPlayed(feed, guids) {
        podcasts.setPlayed(feed, guids, true)
        const playing = nowPlaying && nowPlaying.guid ? nowPlaying.guid : ""
        const now = guids.filter(function(g) { return g !== playing })
        if (now.length > 0) podcasts.deleteDownloads(feed, now)
        if (now.length < guids.length) { var p = Object.assign({}, podPlayedPending); p[playing] = feed; podPlayedPending = p }
    }
    function dropFinishedDownloads() {
        const playing = nowPlaying && nowPlaying.guid ? nowPlaying.guid : ""
        var left = {}
        for (var g in podPlayedPending) {
            if (g === playing) left[g] = podPlayedPending[g]
            else podcasts.deleteDownloads(podPlayedPending[g], [g])
        }
        podPlayedPending = left
    }
    property string podFinishedFor: ""
    function podcastTick() {
        const np = nowPlaying
        if (!np || !np.guid || !np.feedUrl) { podResumeFor = ""; return }
        // Played once you're in the last 20 seconds (like the phone), not when it starts.
        if (podFinishedFor !== np.guid && player.duration > 60000 && player.position >= player.duration - 20000) {
            podFinishedFor = np.guid
            markPodcastsPlayed(np.feedUrl, [np.guid])
        }
        if (podResumeFor !== np.guid) {
            podResumeFor = np.guid
            podLastSave = Date.now()
            const spot = podcasts.positionFor(np.guid)
            if (spot > 5000 && player.position < 3000 && (player.duration <= 0 || spot < player.duration - 30000))
                player.setPosition(spot)
            return
        }
        if (Date.now() - podLastSave > 10000) {
            podLastSave = Date.now()
            podcasts.savePosition(np.feedUrl, np.guid, player.position, player.duration)
        }
    }
    // Plays a podcast episode or other media item as video or audio as needed.
    function playMedia(list, index) {
        if (isVideo(list[index].url)) playVideo(list[index])
        else playList(list, index)
    }
    function toggleFullScreen() {
        if (visibility === Window.FullScreen) {
            if (visibilityBeforeFull === Window.Maximized) showMaximized()
            else showNormal()
        } else {
            visibilityBeforeFull = visibility
            showFullScreen()
        }
    }

    // ---- right-click menus ----
    property var menuItems: []
    property real menuX: 0
    property real menuY: 0
    property var findRequest: null

    // Open settings at a category: collection, zune, music, videos, jellyfin, appearance, about.
    property string settingsCategory: "collection"
    function openSettings(category) {
        settingsCategory = category
        page = "settings"
    }
    function showMenu(items, x, y) { menuX = x; menuY = y; menuItems = items }
    function closeMenu() { menuItems = [] }
    function activateMenuItem(item) {
        var act = item.action
        closeMenu()
        if (act) Qt.callLater(act)
    }

    function pathsOf(list) {
        var out = []
        for (var i = 0; i < list.length; i++)
            if (list[i].path) out.push(list[i].path)
        return out
    }
    function addToNowPlaying(list) {
        if (!list || list.length === 0) return
        if (!nowPlaying) { playList(list, 0); return }
        const extra = Array.prototype.slice.call(list)
        listOrder = listOrder.concat(extra)
        queue = queue.concat(library.shuffle ? shuffledCopy(extra) : extra)
    }
    function findInCollection(artist, album) {
        page = "collection"
        section = "music"
        musicMode = "artists"
        findRequest = { artist: artist, album: album }
    }
    function openFolderOf(path) {
        Qt.openUrlExternally(library.urlFromPath(library.folderOf(path)))
    }

    function playlistSubmenu(list) {
        var items = [{ text: "New playlist...", action: function() { root.promptNewPlaylist(list) } }]
        var names = library.playlists()
        if (names.length > 0) items.push({ separator: true })
        for (let i = 0; i < names.length; i++) {
            const name = names[i]
            items.push({ text: name, action: function() { library.addToPlaylist(name, root.pathsOf(list)) } })
        }
        return items
    }
    function rateSubmenu(list) {
        const paths = pathsOf(list)
        return [
            { text: "♥   I like it", action: function() { library.setRating(paths, 8) } },
            { text: "💔   I don't like it", action: function() { library.setRating(paths, 3) } },
            { text: "Unrated", action: function() { library.setRating(paths, 0) } }
        ]
    }

    // Songs in your collection. opts: { playlist, album, artist }
    function songMenu(list, opts) {
        opts = opts || {}
        if (!list || list.length === 0) return []
        const one = list.length === 1 ? list[0] : null
        const find = one ? { artist: one.albumArtist, album: one.album }
                   : opts.album ? { artist: opts.album.artist, album: opts.album.title }
                   : opts.artist ? { artist: opts.artist, album: "" } : null
        const folderPath = one ? one.path : (opts.album ? list[0].path : "")

        var items = [
            { text: "Play", action: function() { root.playList(list, 0) } },
            { text: "Add to now playing", action: function() { root.addToNowPlaying(list) } },
            { text: "Add to playlist", submenu: playlistSubmenu(list) }
        ]
        if (opts.playlist) {
            const name = opts.playlist
            items.push({ text: "Remove from playlist", action: function() {
                library.removeFromPlaylist(name, list.map(function(s) { return s.row }))
            } })
        }
        items.push({ separator: true })
        if (one)
            items.push({ text: "Play Smart DJ mix", action: function() { root.smartDj(one) } })
        if (one && analyzer.has(one.path))
            items.push({ text: "Make a \"sounds like\" playlist", action: function() { root.makeSoundsLike(one) } })
        if (find)
            items.push({ text: "Find in collection", action: function() { root.findInCollection(find.artist, find.album) } })
        items.push({ text: "Rate", submenu: rateSubmenu(list) })
        items.push({ text: "Edit", action: function() { root.openEdit(list) } })
        const artTarget = opts.album ? { artist: opts.album.artist, title: opts.album.title }
                        : one ? { artist: one.albumArtist, title: one.album } : null
        if (artTarget && artTarget.title !== "Unknown Album") {
            items.push({ text: "Find album art", action: function() { root.findAlbumArt(artTarget) } })
            if (opts.album)
                items.push({ text: "Fix tags from MusicBrainz", action: function() {
                    const a = library.albumForTags(artTarget.artist, artTarget.title)
                    root.fixTags(a.tracks ? [a] : [])
                } })
        }
        items.push({ text: list.length === 1 ? "Send to Zune" : "Send " + list.length + " songs to Zune",
                     enabled: device.connected, action: function() { root.sendSongsToZune(list) } })
        // "Only what I pick" sync: mark this artist / album / song to stay on the Zune.
        if (library.musicSync === "picked") {
            const pick = opts.artist ? { kind: "artist", artist: opts.artist, album: "", path: "" }
                       : opts.album ? { kind: "album", artist: opts.album.artist, album: opts.album.title, path: "" }
                       : one ? { kind: "song", artist: "", album: "", path: one.path } : null
            if (pick) {
                const on = library.isPicked(pick.kind, pick.artist, pick.album, pick.path)
                items.push({ text: on ? "✓ Sync to Zune" : "Sync to Zune", action: function() {
                    library.setPicked(pick.kind, pick.artist, pick.album, pick.path, !on)
                } })
            } else {
                items.push({ text: "Sync these " + list.length + " to Zune", action: function() {
                    for (var i = 0; i < list.length; i++) library.setPicked("song", "", "", list[i].path, true)
                } })
            }
        }
        items.push({ separator: true })
        if (folderPath !== "")
            items.push({ text: "Open file location", action: function() { root.openFolderOf(folderPath) } })
        if (one)
            items.push({ text: "Properties", action: function() { root.openProperties(one.path) } })
        items.push({ text: "Delete", action: function() { root.confirmDeleteFiles(list) } })
        return items
    }
    function albumMenu(album) {
        return songMenu(library.songs(album.artist, album.title), { album: album })
    }
    function artistMenu(name) {
        return songMenu(library.songs(name, ""), { artist: name })
    }
    // Several albums or artists picked with Ctrl/Shift: one menu for all their songs.
    function albumsMenu(albums) {
        var list = []
        for (var i = 0; i < albums.length; i++) list = list.concat(library.songs(albums[i].artist, albums[i].title))
        var items = songMenu(list, {})
        if (library.musicSync === "picked")
            items = items.filter(function(it) { return !it.text || it.text.indexOf("Sync these") !== 0 }).concat([
                { text: "Sync these " + albums.length + " albums to Zune", action: function() {
                    for (var j = 0; j < albums.length; j++) library.setPicked("album", albums[j].artist, albums[j].title, "", true)
                } }])
        return items
    }
    function artistsMenu(names) {
        var list = []
        for (var i = 0; i < names.length; i++) list = list.concat(library.songs(names[i], ""))
        var items = songMenu(list, {})
        if (library.musicSync === "picked")
            items = items.filter(function(it) { return !it.text || it.text.indexOf("Sync these") !== 0 }).concat([
                { text: "Sync these " + names.length + " artists to Zune", action: function() {
                    for (var j = 0; j < names.length; j++) library.setPicked("artist", names[j], "", "", true)
                } }])
        return items
    }
    function playlistMenu(name) {
        const list = library.playlistSongs(name)
        return [
            { text: "Play", enabled: list.length > 0, action: function() { root.playList(list, 0) } },
            { text: "Add to now playing", enabled: list.length > 0, action: function() { root.addToNowPlaying(list) } },
            { separator: true },
            { text: "Delete playlist", action: function() { root.confirmDeletePlaylist(name) } }
        ]
    }
    // Videos, podcasts and audiobooks.
    // Songs from the collection to the Zune (ones already on it are skipped).
    function sendSongsToZune(list) {
        if (!device.connected) {
            showMessage("connect your zune", "Plug in your Zune, then try again.")
            return
        }
        if (device.busy) {
            showMessage("your zune is busy", "Wait for what it's doing now (" + device.status + "), then try again.")
            return
        }
        sendNew(list)
    }
    // Only what isn't on the Zune yet (by the same rules as its duplicates check).
    function sendNew(list) {
        const todo = library.notOnZune(list, device.songs)
        device.sendSongs(todo, list.length - todo.length)
    }
    // Your own videos: converted for the Zune and sent (the files here stay).
    function sendVideosToZune(list) {
        if (!device.connected) {
            showMessage("connect your zune", "Plug in your Zune, then try again.")
            return
        }
        for (var i = 0; i < list.length; i++)
            device.sendVideo(list[i].path, list[i], false)
    }
    // Podcast episodes to the Zune. Subscribed episodes need downloading first;
    // files from your podcasts folder go as they are (one show per folder).
    function sendPodcastsToZune(list) {
        if (!device.connected) { showMessage("connect your zune", "Plug in your Zune, then try again."); return }
        if (device.busy) { showMessage("your zune is busy", "Wait for what it's doing now (" + device.status + "), then try again."); return }
        var ready = [], notYet = 0
        for (var i = 0; i < list.length; i++) {
            const e = list[i]
            if (e.podcast) {                       // from a subscription
                if (!e.downloaded) { notYet++; continue }
                ready.push(e)
            } else {                               // a file in your podcasts folder
                const folder = String(e.path).substring(0, String(e.path).lastIndexOf("/"))
                ready.push({ path: e.path, title: e.title, show: e.group || "Podcast", author: e.group || "",
                             feedUrl: "file://" + folder, sourceUrl: e.url, showArt: e.art || "", ms: 0 })
            }
        }
        if (ready.length > 0) device.sendPodcasts(ready)
        if (notYet > 0)
            showMessage("download first", (notYet === 1 ? "One episode isn't" : notYet + " episodes aren't")
                        + " downloaded yet, so " + (notYet === 1 ? "it" : "they") + " didn't go. Right-click > Download, then send "
                        + (notYet === 1 ? "it" : "them") + " again.")
    }
    // Audiobook parts (from library.bookParts) to the Zune; bookArt is used when a part has no picture.
    function sendAudiobookToZune(parts, bookArt) {
        if (!device.connected) { showMessage("connect your zune", "Plug in your Zune, then try again."); return }
        if (device.busy) { showMessage("your zune is busy", "Wait for what it's doing now (" + device.status + "), then try again."); return }
        // Files made ready ahead of time go as they are; one split by chapter goes as
        // one part per chapter, so the Zune's next button skips chapters.
        // Parts are numbered across the whole book.
        var out = [], n = 0
        for (var i = 0; i < parts.length; i++) {
            const p = parts[i]
            const art = p.art || bookArt || ""
            const ready = zunePrep.readyParts(p.path)
            if (ready.length > 1) {
                for (var c = 0; c < ready.length; c++)
                    out.push(Object.assign({}, p, { art: art, ready: ready[c].ready, ms: ready[c].ms, partNo: ++n,
                                                    title: ready[c].title || ("Chapter " + (c + 1)) }))
            } else {
                out.push(Object.assign({}, p, { art: art, ready: ready.length ? ready[0].ready : "", partNo: ++n }))
            }
        }
        device.sendAudiobooks(out)
    }
    // Podcasts the Zune says you finished: stream sats for them (if that's on),
    // mark them played here, and take them off the Zune.
    // "your year": what's been played on the Zune since last time (before anything comes off it)
    property bool playsReadThisConnection: false
    function readZunePlays() {
        if (playsReadThisConnection || device.songs.length === 0) return false
        playsReadThisConnection = true
        device.readPlayCounts()      // onPlayCountsRead carries on with the rest
        return true
    }
    property bool finishedCheckedThisConnection: false
    function handleFinishedPodcasts() {
        if (finishedCheckedThisConnection) return false
        finishedCheckedThisConnection = true
        const finished = device.podcasts.filter(function(p) { return p.played })
        // and ones played here or on the phone that the Zune doesn't know about
        const done = finished.concat(podcasts.playedElsewhere(device.podcasts))
        if (done.length === 0) return false
        if (finished.length > 0) playStats.zunePodcasts(finished)   // finished on the Zune: counts for "your year"
        const known = podcasts.finishedOnZune(device.podcasts)
        for (var i = 0; i < known.length; i++) {
            const e = known[i]
            root.markPodcastsPlayed(e.feedUrl, [e.guid])
            if (!e.streamed && wallet.connected && wallet.streamRate > 0 && e.value && e.value.length > 0) {
                const minutes = Math.max(1, Math.round((e.zuneMs || e.ms || 0) / 60000))
                wallet.stream(e, minutes * wallet.streamRate)
                podcasts.markStreamed(e.guid)
            }
        }
        device.deleteMedia(done, "podcasts")   // onMediaDeleted carries on with the rest
        return true
    }
    // The newest episodes of every show onto the Zune (Settings > podcasts), once a connection.
    property bool podcastsSyncedThisConnection: false
    function syncPodcastsToZune() {
        if (podcastsSyncedThisConnection || podcasts.zuneCount <= 0) return false
        podcastsSyncedThisConnection = true
        var there = {}
        for (var i = 0; i < device.podcasts.length; i++)
            there[device.podcasts[i].feedUrl + "\u241f" + device.podcasts[i].sourceUrl] = true
        const send = podcasts.zuneSyncEpisodes().filter(function(e) { return !there[e.feedUrl + "\u241f" + e.sourceUrl] })
        if (send.length === 0) return false
        device.sendPodcasts(send)          // onMediaSent carries on with the rest
        return true
    }
    function mediaMenu(list, kind) {
        if (!list || list.length === 0) return []
        const one = list.length === 1 ? list[0] : null
        var items = []
        if (kind === "videos") {
            items.push({ text: "Play", action: function() { root.playVideo(list[0], list) } })
            items.push({ text: "Open in another player", action: function() { Qt.openUrlExternally(list[0].url) } })
        } else {
            items.push({ text: "Play", action: function() { root.playList(list, 0) } })
            items.push({ text: "Add to now playing", action: function() { root.addToNowPlaying(list) } })
        }
        const sendText = list.length === 1 ? "Send to Zune" : "Send " + list.length + " to Zune"
        if (kind === "videos")
            items.push({ text: sendText, action: function() { root.sendVideosToZune(list) } })
        else if (kind === "podcasts")
            items.push({ text: sendText, action: function() { root.sendPodcastsToZune(list) } })
        else if (kind === "audiobooks")
            items.push({ text: sendText, action: function() { root.sendAudiobookToZune(list, "") } })
        items.push({ separator: true })
        if (one) {
            items.push({ text: "Open file location", action: function() { root.openFolderOf(one.path) } })
            items.push({ text: "Properties", action: function() { root.openProperties(one.path) } })
        }
        items.push({ text: "Delete", action: function() { root.confirmDeleteFiles(list) } })
        return items
    }
    // Podcast episodes from a subscription. show: { feedUrl, title, ... }
    function podcastMenu(list, show) {
        if (!list || list.length === 0) return []
        const feed = show.feedUrl
        const guids = list.map(e => e.guid)
        const downloaded = list.filter(e => e.downloaded)
        const missing = list.filter(e => !e.downloaded)
        var items = [
            { text: "Play", action: function() { root.playMedia(list, 0) } },
            { text: "Episode details", action: function() { root.openEpisode(list[0]) } },
            { text: "Add to now playing", action: function() { root.addToNowPlaying(list) } }
        ]
        if (missing.length > 0)
            items.push({ text: "Download", action: function() { podcasts.download(feed, missing.map(e => e.guid)) } })
        items.push({ text: "Mark as played", action: function() { root.markPodcastsPlayed(feed, guids) } })
        items.push({ text: "Mark as unplayed", action: function() { podcasts.setPlayed(feed, guids, false) } })
        items.push({ text: list.length === 1 ? "Send to Zune" : "Send " + list.length + " to Zune",
                     action: function() { root.sendPodcastsToZune(list) } })
        items.push({ separator: true })
        if (list.length === 1 && list[0].downloaded) {
            const path = list[0].path
            items.push({ text: "Open file location", action: function() { root.openFolderOf(path) } })
            items.push({ text: "Properties", action: function() { root.openProperties(path) } })
        }
        if (downloaded.length > 0)
            items.push({ text: "Delete download", action: function() { root.confirmDeleteEpisodes(show, downloaded) } })
        return items
    }
    function podcastShowMenu(show) {
        const eps = podcasts.episodes(show.feedUrl)
        const downloaded = eps.filter(function(e) { return e.downloaded })
        var items = [
            { text: "Refresh", action: function() { podcasts.refresh(show.feedUrl) } },
            { text: downloaded.length === 1 ? "Send to Zune" : "Send " + downloaded.length + " downloaded to Zune",
              enabled: downloaded.length > 0, action: function() { root.sendPodcastsToZune(downloaded) } },
            { separator: true }
        ]
        if (downloaded.length > 0)
            items.push({ text: "Delete downloads", action: function() { root.confirmDeleteEpisodes(show, downloaded) } })
        items.push({ text: "Remove podcast", action: function() { root.confirmUnsubscribe(show) } })
        return items
    }
    function promptAddPodcast() {
        openDialog(promptDialog, {
            title: "add a podcast",
            label: "search by name, or paste the show's RSS feed address",
            text: "", confirmText: "add",
            onAccept: function(text) { podcasts.addPodcast(text) }
        })
    }
    // Remove a podcast: unsubscribe, and its downloaded episodes go to the trash.
    function confirmUnsubscribe(show) {
        const downloaded = podcasts.episodes(show.feedUrl).filter(function(e) { return e.downloaded })
        openDialog(confirmDialog, {
            title: "remove \"" + show.title + "\"?",
            message: "You're unsubscribed, so no new episodes download"
                     + (downloaded.length > 0 ? ", and its " + downloaded.length + " downloaded "
                        + (downloaded.length === 1 ? "episode goes" : "episodes go") + " to your trash (you can get them back from there)." : ".")
                     + " Episodes already on your Zune stay there until you delete them or finish them.",
            confirmText: "remove podcast",
            onConfirm: function() {
                if (downloaded.length > 0)
                    podcasts.deleteDownloads(show.feedUrl, downloaded.map(function(e) { return e.guid }))
                podcasts.unsubscribe(show.feedUrl)
            }
        })
    }
    function confirmDeleteEpisodes(show, list) {
        const done = list.filter(e => e.downloaded)
        if (done.length === 0) return
        openDialog(confirmDialog, {
            title: done.length === 1 ? "delete the download of \"" + done[0].title + "\"?" : "delete " + done.length + " downloaded episodes?",
            message: "The files move to your trash. The episodes stay listed, so you can download them again.",
            confirmText: "delete",
            onConfirm: function() { podcasts.deleteDownloads(show.feedUrl, done.map(e => e.guid)) }
        })
    }

    // Songs on the Zune itself (device page).
    function deviceSongMenu(list) {
        if (!list || list.length === 0) return []
        return [
            { text: "Copy to my collection", enabled: !device.busy,
              action: function() { device.copySongs(list, library.musicFolder) } },
            { separator: true },
            { text: "Delete from Zune", enabled: !device.busy,
              action: function() { root.confirmDeleteFromZune(list) } }
        ]
    }

    // ---- bringing songs from the Zune into the collection ----
    // The library only grows: songs on the Zune that aren't on this computer
    // get copied over (automatically on connect if that setting is on).
    property bool importCheckedThisConnection: false

    // When the Zune connects (and after each library scan):
    //  1. first time this Zune is seen: copy everything on it to this computer;
    //  2. after that: take off the Zune the songs you deleted here, then the usual top-up.
    property bool removalsCheckedThisConnection: false
    property bool spotsTakenThisConnection: false
    function zuneConnected() {
        if (!device.connected || device.busy || device.info.authOk !== true || library.scanning) return
        if (zuneStopped) return   // you pressed cancel: nothing more by itself until it's plugged in again
        if (!spotsTakenThisConnection) {
            // where you got to on the Zune, before anything comes off it (your phone hears about it too)
            spotsTakenThisConnection = true
            podcasts.takeZuneSpots(device.podcasts)
            library.takeZuneBookSpots(device.audiobooks)
        }
        const name = device.info.name || "zune"
        // Copying songs off the Zune happens only the first time a Zune connects.
        if (!library.zuneSeen(name)) {
            if (library.autoImport && !library.folderExists(library.musicFolder)) {
                // music folder missing (drive not mounted?): don't copy anywhere, try again next time
                importCheckedThisConnection = true
                showMessage("your music folder isn't there", "Botched Sync didn't copy your Zune's songs because "
                            + library.musicFolder + " doesn't exist right now. If it's on a drive, plug the drive in "
                            + "and reconnect the Zune, or pick the folder in settings > collection.")
                return
            }
            library.markZuneSeen(name)
            importCheckedThisConnection = true
            if (!library.autoImport) return
            const missing = library.missingFrom(device.songs)
            if (missing.length > 0) importMissing(true, true)
            return
        }
        if (readZunePlays()) return
        if (handleFinishedPodcasts()) return
        if (syncPodcastsToZune()) return
        if (!removalsCheckedThisConnection) {
            removalsCheckedThisConnection = true
            const gone = library.zuneRemovalsOn(device.songs)
            if (gone.length > 0) {
                removingFromZune = gone.length
                device.deleteSongs(gone)     // onSongsDeleted carries on with the top-up
                return
            }
            library.settleZuneRemovals(device.songs)
        }
        if (fixZuneAlbums()) return
        Qt.callLater(root.tryAutoSync)
    }
    // Songs on the Zune showing "Unknown Album" (from a sync that got cut off):
    // put them in their albums, once each time it's plugged in.
    property bool albumsFixedThisConnection: false
    function fixZuneAlbums() {
        if (albumsFixedThisConnection || device.songs.length === 0) return false
        albumsFixedThisConnection = true
        device.findOrphans()         // onOrphansFound -> fixAlbums -> onAlbumsFixed carries on
        return true
    }

    // ---- music sync (Settings → zune → music sync) ----
    property bool musicSyncPending: false   // set when the Zune connects; runs once it's free
    property bool autoSyncing: false
    // Cancel: stop what's going to the Zune now, and the automatic steps after it
    // (podcasts, music sync) until it's plugged in again.
    property bool zuneStopped: false
    function stopZuneSync() {
        zuneStopped = true
        musicSyncPending = false
        podcastsSyncedThisConnection = true
        finishedCheckedThisConnection = true
        playsReadThisConnection = true
        albumsFixedThisConnection = true
        device.cancel()
    }
    function tryAutoSync() {
        if (!musicSyncPending || !device.connected || device.busy || library.scanning
            || device.info.authOk !== true || library.musicSync === "off") return
        musicSyncPending = false
        syncMusicNow(true)
    }
    // automatic: quiet unless something goes wrong
    function syncMusicNow(automatic) {
        if (!device.connected) { if (!automatic) showMessage("connect your zune", "Plug in your Zune, then try again."); return }
        if (device.busy) { if (!automatic) showMessage("your zune is busy", "Wait for what it's doing now, then try again."); return }
        const list = library.syncSongs()
        if (list.length === 0) {
            if (!automatic) showMessage("nothing to sync", library.musicSync === "picked"
                ? "Nothing is marked yet. Right-click an artist, album or song and choose \"Sync to Zune\"."
                : "Turn on music sync in settings > zune.")
            return
        }
        autoSyncing = automatic
        sendNew(list)
    }
    // Sats streamed for podcasts finished on the Zune: only problems get a message.
    Connections {
        target: wallet
        function onStreamFinished(title, sats, ok, message) {
            if (!ok) root.showMessage("couldn't stream sats for \"" + title + "\"", message)
        }
    }
    Connections {
        target: device
        function onBusyChanged() { if (!device.busy) Qt.callLater(root.tryAutoSync) }
    }
    Connections {
        target: library
        function onScanningChanged() { if (!library.scanning) Qt.callLater(root.tryAutoSync) }
        function onSyncChanged() { if (device.connected && library.musicSync !== "off") { root.musicSyncPending = true; Qt.callLater(root.tryAutoSync) } }
    }
    property int removingFromZune: 0

    function importMissing(automatic, firstTime) {
        if (!device.connected || device.busy || device.info.authOk !== true) return
        if (library.scanning) return            // wait for the collection to finish loading
        importCheckedThisConnection = true
        const missing = library.missingFrom(device.songs)
        if (missing.length === 0) {
            if (!automatic) showMessage("nothing to copy", "Every song on your Zune is already in your collection.")
            return
        }
        var bytes = 0
        for (var i = 0; i < missing.length; i++) bytes += missing[i].size || 0
        const free = library.freeSpace(library.musicFolder)
        if (bytes > free) {
            showMessage("not enough space to copy from your zune",
                        "The " + missing.length + " songs need " + library.formatSize(bytes) + ", but only "
                        + library.formatSize(free) + " is free where your music is stored.")
            return
        }
        const go = function() { device.copySongs(missing, library.musicFolder) }
        // First time this Zune connects: copy everything, no questions.
        // Small top-ups happen quietly; a big one asks first.
        if (firstTime) {
            go()
            showMessage("copying your zune's music",
                        "This is the first time " + (device.info.name || "this Zune") + " has connected, so all "
                        + missing.length + " songs on it that aren't here are being copied into your collection ("
                        + library.musicFolder + "). From now on, songs you delete in Botched Sync come off the Zune too.")
            return
        }
        if (automatic && missing.length <= 50) { go(); return }
        openDialog(confirmDialog, {
            title: "copy " + missing.length + " songs from your zune?",
            message: "They're on your Zune but not on this computer (" + library.formatSize(bytes) + "). They'll go into "
                     + library.musicFolder + " (Artist / Album), with album art where the Zune has it. You can keep using "
                     + "the app while it copies, and cancel from the device page.",
            confirmText: "copy",
            onConfirm: go
        })
    }

    // ---- Smart DJ ----
    // Sound-alike when the song has been analyzed, otherwise same artist/genre.
    function smartDj(song) {
        const list = analyzer.has(song.path) ? analyzer.similar(song.path, 50) : library.smartDj(song.path)
        if (list.length > 0) playList(list, 0)
    }
    function makeSoundsLike(song) {
        const list = analyzer.similar(song.path, 40)
        const name = library.createPlaylist("Sounds like " + song.title)
        if (name === "") { showMessage("couldn't create the playlist", "Check that your music folder exists in settings."); return }
        library.addToPlaylist(name, pathsOf(list))
        showMessage("playlist made", "\"" + name + "\" has " + list.length + " songs. It's under music > playlists.")
    }
    function playMix(mix) {
        const list = analyzer.mixSongs(mix.index)
        if (list.length > 0) playList(list, library.shuffle ? Math.floor(Math.random() * list.length) : 0)
    }
    function saveMix(mix) {
        const list = analyzer.mixSongs(mix.index)
        const name = library.createPlaylist(mix.name)
        if (name === "") { showMessage("couldn't create the playlist", "Check that your music folder exists in settings."); return }
        library.addToPlaylist(name, pathsOf(list))
        showMessage("saved \"" + name + "\"", list.length + " songs, under music > playlists. Smart DJ mixes change as your collection grows; the saved playlist won't.")
    }
    function mixMenu(mix) {
        return [
            { text: "Play", action: function() { root.playMix(mix) } },
            { text: "Add to now playing", action: function() { root.addToNowPlaying(analyzer.mixSongs(mix.index)) } },
            { separator: true },
            { text: "Save as playlist", action: function() { root.saveMix(mix) } }
        ]
    }

    // ---- album art ----
    function findAlbumArt(album) {
        openDialog(artDialog, { artist: album.artist, album: album.title })
    }
    function findMissingArt() {
        const n = library.albumsMissingArt().length
        if (n === 0) { showMessage("every album has art", "There are no albums without a cover in your collection."); return }
        openDialog(confirmDialog, {
            title: "find covers for " + n + (n === 1 ? " album?" : " albums?"),
            message: "Botched Sync looks each one up on MusicBrainz and the Cover Art Archive and uses a cover only when the "
                     + "album and artist match exactly. It takes about a second per album, and you can keep using the app. "
                     + "Albums it can't match stay as they are; right-click them and choose Find album art to pick by hand.",
            confirmText: "find covers",
            onConfirm: function() { artFinder.findMissing() }
        })
    }

    // ---- dialogs ----
    property Component dialog: null
    property var dialogData: null
    function openDialog(component, data) { closeMenu(); dialogData = data; dialog = component }
    function closeDialog() { dialog = null; dialogData = null }
    function openRestore() { openDialog(restoreDialog, {}) }   // reinstall the Zune's firmware
    function showMessage(title, message) {
        openDialog(confirmDialog, { title: title, message: message, confirmText: "ok", cancelText: "" })
    }
    function confirmDeleteFiles(list) {
        if (!list || list.length === 0) return
        const n = list.length
        openDialog(confirmDialog, {
            title: n === 1 ? "delete \"" + list[0].title + "\"?" : "delete " + n + " items?",
            message: (n === 1 ? "It" : "They") + " will be moved to your trash and removed from your collection. You can restore "
                     + (n === 1 ? "it" : "them") + " from the trash later."
                     + (list.every(function(x) { return root.isVideo(x.path || x.url) }) ? ""
                        : " Songs also come off your Zune " + (device.connected ? "now." : "the next time it connects.")),
            confirmText: "delete",
            onConfirm: function() {
                const r = library.deleteFiles(root.pathsOf(list))
                if (device.connected && !device.busy) {   // Zune plugged in: take them off now
                    root.removalsCheckedThisConnection = false
                    Qt.callLater(root.zuneConnected)
                }
                if (r.failed.length > 0)
                    root.showMessage("some files weren't deleted", "These couldn't be moved to the trash: " + r.failed.join(", "))
            }
        })
    }
    function confirmDeleteFromZune(list) {
        if (!list || list.length === 0) return
        const n = list.length
        openDialog(confirmDialog, {
            title: n === 1 ? "delete \"" + list[0].title + "\" from your zune?" : "delete " + n + " songs from your zune?",
            message: "This removes " + (n === 1 ? "it" : "them") + " from " + (device.info.name || "your Zune")
                     + ". Copies in your collection on this computer aren't touched. This can't be undone.",
            confirmText: "delete from zune",
            onConfirm: function() { device.deleteSongs(list) }
        })
    }
    // Every song on the Zune (device tab and settings > zune > music sync).
    // Settings > zune: give the Zune a new name.
    function renameZune() {
        if (!device.connected) { showMessage("plug in your zune", "Connect the Zune, wait for it to show up, then try again."); return }
        openDialog(promptDialog, {
            title: "rename your zune", label: "its new name (up to 32 letters)", text: device.info.name || "", confirmText: "rename",
            onAccept: function(name) { if (name.trim() !== "") device.renameZune(name) }
        })
    }
    Connections {
        target: device
        function onRenameFinished(ok, name, error) {
            if (!ok) root.showMessage("the name didn't change", error)
        }
    }
    // Settings > zune > factory reset: erase everything on the Zune.
    property real keepZuneEmptyUntil: 0
    function confirmFactoryReset() {
        if (!device.connected) { showMessage("plug in your zune", "Connect the Zune, wait for it to show up, then try again."); return }
        if (device.busy) { showMessage("your zune is busy", "Wait for what it's doing now, then try again."); return }
        const name = device.info.name || "your Zune"
        openDialog(confirmDialog, {
            title: "erase everything on " + name + "?",
            message: "This puts the Zune back to empty, like new: every song, video, picture, podcast, audiobook and "
                     + "playlist on it is erased. Your collection on this computer isn't touched, and the Zune's own "
                     + "software stays, so it still starts. Its settings on the Zune itself (like its name) may stay.\n\n"
                     + "Automatic syncing waits until you plug it in again later, so it stays empty for now; "
                     + "\"sync now\" fills it back up whenever you like.\n\nThis can't be undone.",
            confirmText: "erase everything",
            onConfirm: function() {
                root.keepZuneEmptyUntil = Date.now() + 15 * 60 * 1000
                device.eraseZune()
            }
        })
    }
    Connections {
        target: device
        function onEraseFinished(ok, title, message) {
            if (!ok) root.keepZuneEmptyUntil = 0
            root.showMessage(title, message)
        }
    }
    function confirmDeleteAllMusicFromZune() {
        const list = device.songs
        if (!device.connected || device.busy || !list || list.length === 0) return
        const n = list.length
        openDialog(confirmDialog, {
            title: "delete all " + n + " songs from your zune?",
            message: "This removes every song from " + (device.info.name || "your Zune")
                     + ". Videos, podcasts, audiobooks and photos stay, and your collection on this computer isn't touched. "
                     + (library.musicSync === "off" ? ""
                        : "Music sync is on, so your music goes back on the next time the Zune connects "
                          + "(set music sync to off first if you don't want that). ")
                     + "This can't be undone.",
            confirmText: "delete all music",
            onConfirm: function() { device.deleteSongs(list) }
        })
    }
    // Videos, photos, podcast episodes or audiobook parts on the Zune.
    function confirmDeleteMediaFromZune(list, kind) {
        if (!list || list.length === 0) return
        const n = list.length
        const nouns = { videos: ["video", "videos"], photos: ["photo", "photos"],
                        podcasts: ["podcast episode", "podcast episodes"], audiobooks: ["audiobook part", "audiobook parts"] }
        const noun = (nouns[kind] || ["item", "items"])[n === 1 ? 0 : 1]
        openDialog(confirmDialog, {
            title: n === 1 ? "delete \"" + list[0].title + "\" from your zune?" : "delete " + n + " " + noun + " from your zune?",
            message: "This removes " + (n === 1 ? "it" : "them") + " from " + (device.info.name || "your Zune")
                     + ". Anything on this computer isn't touched. This can't be undone.",
            confirmText: "delete from zune",
            onConfirm: function() { device.deleteMedia(list, kind) }
        })
    }
    // Duplicate songs in the collection (where: "collection") or on the Zune ("zune").
    function findDuplicates(where) {
        if (where === "zune" && device.busy) {
            showMessage("your zune is busy", "Wait for what it's doing now, then try again.")
            return
        }
        openDialog(duplicatesDialog, { mode: where, wide: true,
                   groups: where === "zune" ? library.duplicatesIn(device.songs) : library.findDuplicates(true) })
    }
    // Live recordings in the collection, to review and remove.
    // ---- tag cleanup ----
    function cleanUpGenres() { openDialog(genreDialog, { wide: true, groups: library.genreGroups() }) }
    function renameGenre(name) {
        openDialog(promptDialog, {
            title: "rename genre", label: "new name (an existing genre's name merges them)", text: name, confirmText: "rename",
            onAccept: function(to) {
                const err = library.renameGenres([name], to)
                if (err !== "") root.showMessage("some songs weren't changed", err)
            }
        })
    }
    // albums: library.messyAlbums(), or one album from its right-click menu
    function fixTags(albums) {
        if (artFinder.busy) { showMessage("busy looking things up", "Wait for what's being looked up now (" + artFinder.status + "), then try again."); return }
        if (!albums || albums.length === 0) { showMessage("nothing to fix", "No album is missing a year, track numbers or an album artist."); return }
        artFinder.fixTags(albums)
    }
    Connections {
        target: artFinder
        function onTagFixes(albums, checked, notFound, stopped) {
            root.openDialog(tagFixDialog, { wide: true, albums: albums, checked: checked, notFound: notFound, stopped: stopped })
        }
    }
    function findLive() {
        openDialog(liveDialog, { wide: true, songs: library.findLive() })
    }
    function confirmDeletePlaylist(name) {
        openDialog(confirmDialog, {
            title: "delete the playlist \"" + name + "\"?",
            message: "The playlist moves to your trash. The songs in it stay in your collection.",
            confirmText: "delete",
            onConfirm: function() { library.deletePlaylist(name) }
        })
    }
    function promptNewPlaylist(list, after) {
        openDialog(promptDialog, {
            title: "new playlist", label: "name", text: "", confirmText: "create",
            onAccept: function(name) {
                const saved = library.createPlaylist(name)
                if (saved === "") { root.showMessage("couldn't create the playlist", "Check that your music folder exists in settings."); return }
                if (list && list.length > 0) library.addToPlaylist(saved, root.pathsOf(list))
                if (after) after(saved)
            }
        })
    }
    function openEdit(list) {
        const paths = pathsOf(list)
        if (paths.length === 0) return
        openDialog(editDialog, { paths: paths, tags: library.tagsFor(paths) })
    }
    function openProperties(path) {
        openDialog(propertiesDialog, library.fileInfo(path))
    }

    Component { id: confirmDialog; ConfirmDialog {} }
    Component { id: promptDialog; PromptDialog {} }
    Component { id: editDialog; EditDialog {} }
    Component { id: propertiesDialog; PropertiesDialog {} }
    Component { id: searchDialog; SearchDialog {} }
    Component { id: artDialog; ArtDialog {} }
    Component { id: duplicatesDialog; DuplicatesDialog {} }
    Component { id: liveDialog; LiveDialog {} }
    Component { id: genreDialog; GenreDialog {} }
    // Album art from a file (right-click an album > Find album art > choose an image file).
    // The desktop's own file chooser, opened from C++ (QML's FileDialog didn't open in the AppImage).
    function chooseBookCoverFile(infoKey) {
        const path = background.pickFile("choose a cover image", "Images (*.jpg *.jpeg *.png *.webp *.bmp);;All files (*)")
        if (path !== "") artFinder.applyBookCoverFile(infoKey, library.urlFromPath(path))
    }
    function editBook(book) {
        openDialog(bookEditDialog, { key: book.key, tags: library.bookTags(book.key),
                                     series: book.series || "", seriesIndex: book.seriesIndex || 0 })
    }
    function findBookCover(book) {
        openDialog(bookCoverDialog, { infoKey: book.infoKey, title: book.title, author: book.author })
    }
    function chooseCoverFile(artist, album) {
        const path = background.pickFile("choose a cover image", "Images (*.jpg *.jpeg *.png *.webp *.bmp);;All files (*)")
        if (path !== "") artFinder.applyFile(artist, album, library.urlFromPath(path))
    }
    Component { id: tagFixDialog; TagFixDialog {} }
    Component { id: zuneDriverDialog; ZuneDriverDialog {} }
    // Windows: the checked Zune driver walkthrough (ZuneDriverSteps.qml)
    function openZuneDriver() { openDialog(zuneDriverDialog, { wide: true }) }
    Component { id: restoreDialog; RestoreDialog {} }
    Component { id: bookCoverDialog; BookCoverDialog {} }
    Component { id: bookEditDialog; BookEditDialog {} }

    Connections {
        target: jellyfin
        function onSeasonFetched(forItemId, episodes) {
            if (!root.videoItem || root.videoItem.id !== forItemId || root.videoQueue.length > 0) return
            for (var i = 0; i < episodes.length; i++)
                if (episodes[i].id === forItemId) { root.videoQueue = episodes; root.videoIndex = i; break }
        }
    }
    // Closing the window: keep running in the background (friend sync, podcasts, the Zune)
    // unless that's turned off in settings > about. Quit for real from the tray icon.
    onClosing: (close) => {
        if (background.keepRunning) {
            close.accepted = false
            if (root.videoItem) videoView.close()   // a video stops (music can keep playing)
            root.hide()
            background.noteStillRunning()
            return
        }
        root.quitApp()
    }
    // Save the spot of a video that's still playing, then quit.
    function quitApp() {
        videoView.finish()
        flushBookTime()
        Qt.quit()
    }
    function bringBack() {
        if (root.visibility === Window.Hidden || !root.visible) root.show()
        if (root.visibility === Window.Minimized) root.showNormal()
        root.raise()
        root.requestActivate()
    }
    Connections {
        target: background
        function onShowRequested() { root.bringBack() }
        function onQuitRequested() { root.quitApp() }
    }
    // What's happening, for the tray icon's tooltip.
    readonly property string backgroundStatus: device.busy ? device.status
        : friends.status.indexOf("getting") === 0 || friends.status.indexOf("sending") === 0 ? friends.status : ""
    onBackgroundStatusChanged: background.setStatus(backgroundStatus)

    Connections {
        target: library
        function onArtEmbedded(album, written, failed) {
            if (failed > 0)
                root.showMessage("cover not saved into every song",
                                 "The cover for \"" + album + "\" went into " + written + " song files, but "
                                 + failed + " couldn't be changed (they may be read-only or a format that can't hold a cover).")
        }
    }

    Connections {
        target: artFinder
        function onApplied(artist, album, ok, message) {
            if (!ok) root.showMessage("couldn't use that cover", message)
        }
        function onBulkFinished(found, notFound) {
            root.showMessage("album art search finished",
                             found + (found === 1 ? " album got a cover. " : " albums got covers. ")
                             + (notFound > 0 ? notFound + " had no exact match; right-click those and choose Find album art to pick one yourself." : ""))
        }
    }

    Connections {
        target: podcasts
        function onProblem(title, message) { root.showMessage(title, message) }
        function onSearchResults(term, results) { root.openDialog(searchDialog, { term: term, results: results }) }
        function onExtrasLoaded(guid, kind, items) {
            var copy = Object.assign({}, root.extras)
            var e = Object.assign({ chapters: [], transcript: [] }, copy[guid] || {})
            e[kind] = items
            e.loading = false
            copy[guid] = e
            root.extras = copy
        }
    }

    Connections {
        target: device
        function onMediaDeleted(kind, deleted, failed) {
            if (failed > 0)
                root.showMessage("some things stayed on your zune",
                                 deleted + " deleted, " + failed + " couldn't be removed from your Zune.")
            Qt.callLater(root.zuneConnected)   // after finished podcasts come off: the rest of the connect steps
        }
        function onOrphansFound(songs) {
            const fixes = songs.length > 0 ? library.albumRepairs(songs) : []
            const unmatched = songs.length - fixes.length
            if (unmatched > 0)
                root.showMessage("some songs on your zune have no album",
                                 unmatched + (unmatched === 1 ? " song on your Zune isn't" : " songs on your Zune aren't")
                                 + " in any album, and Botched Sync couldn't find "
                                 + (unmatched === 1 ? "it" : "them") + " in your collection to tell which album they belong in. "
                                 + "They show as Unknown Album. Delete them from the Zune and sync again to fix them.")
            if (fixes.length > 0) device.fixAlbums(fixes)    // onAlbumsFixed carries on with the rest
            else Qt.callLater(root.zuneConnected)
        }
        function onAlbumsFixed(count) {
            Qt.callLater(root.zuneConnected)
        }
        function onPlayCountsRead(songs) {
            if (songs.length > 0) playStats.zuneCounts(device.info.name || "zune", songs)
            Qt.callLater(root.zuneConnected)
        }
        function onMediaSent(kind, sent, failed, already, message) {
            if (message === "Stopped.") {
                root.showMessage("stopped", sent + (kind === "podcasts" ? (sent === 1 ? " episode" : " episodes") : (sent === 1 ? " part" : " parts"))
                                 + " went to your Zune before you stopped it.")
                return
            }
            Qt.callLater(root.zuneConnected)   // after an automatic podcast sync: the rest of the connect steps
            const noun = kind === "podcasts" ? ["episode", "episodes"] : ["part", "parts"]
            var parts = []
            if (sent > 0) parts.push(sent + " " + noun[sent === 1 ? 0 : 1] + " sent")
            if (already > 0) parts.push(already + (already === 1 ? " was" : " were") + " already on your Zune")
            if (failed > 0) parts.push(failed + " didn't go")
            if (failed > 0)
                root.showMessage(kind === "podcasts" ? "some episodes didn't go to your zune" : "some of the book didn't go to your zune",
                                 parts.join(", ") + "." + (message ? "\n\n" + message : ""))
            else if (sent === 0 && already > 0)
                root.showMessage("nothing new to send", parts.join(", ") + ".")
        }
        function onSongsDeleted(deleted, failed) {
            if (root.removingFromZune > 0) {   // songs you'd deleted here, coming off the Zune
                root.removingFromZune = 0
                library.settleZuneRemovals(device.songs)
                if (failed > 0)
                    root.showMessage("some songs stayed on your zune",
                                     failed + " of the songs you deleted here couldn't be removed from your Zune. "
                                     + "They'll be tried again next time it connects.")
                Qt.callLater(root.zuneConnected)
                return
            }
            if (failed > 0)
                root.showMessage("some songs weren't deleted", deleted + " deleted, " + failed + " couldn't be removed from your Zune.")
        }
        function onConnectedChanged() {
            if (device.connected) {
                root.musicSyncPending = true
                if (Date.now() < root.keepZuneEmptyUntil) {   // just factory reset: don't fill it straight back up
                    root.musicSyncPending = false
                    root.podcastsSyncedThisConnection = true
                }
                Qt.callLater(root.zuneConnected)
            }
            else { root.importCheckedThisConnection = false; root.removalsCheckedThisConnection = false; root.finishedCheckedThisConnection = false; root.podcastsSyncedThisConnection = false; root.zuneStopped = false; root.playsReadThisConnection = false; root.albumsFixedThisConnection = false; root.spotsTakenThisConnection = false }
        }
        function onSongsCopied(copied, failed, folder) {
            library.rescan()
            root.showMessage("copied " + copied + (copied === 1 ? " song" : " songs") + " to your collection",
                             "They're in " + folder + "." + (failed > 0 ? " " + failed + " couldn't be copied." : ""))
        }
    }

    Connections {
        target: library
        function onScanningChanged() {
            if (!library.scanning && device.connected) Qt.callLater(root.zuneConnected)
            if (!library.scanning) { artFinder.findVideoPosters(); artFinder.findBookInfo(false) }
        }
        function onKeysChanged() { artFinder.findVideoPosters() }
    }

    Shortcut {
        sequence: "Escape"
        onActivated: {
            if (root.menuItems.length > 0) root.closeMenu()
            else if (root.dialog) root.closeDialog()
            else if (root.videoItem && root.visibility === Window.FullScreen) root.toggleFullScreen()
            else if (root.videoItem) videoView.close()
            else if (root.episodeItem) root.episodeItem = null
        }
    }
    // True while you're typing in a box (search, settings, tag edits...):
    // then the space bar types a space and never pauses anything.
    readonly property bool typing: activeFocusItem !== null
                                   && activeFocusItem.cursorPosition !== undefined
    // Space bar: pause/play the video if one is open, otherwise the music.
    Shortcut {
        enabled: root.videoItem !== null && root.dialog === null && !root.typing
        sequence: "Space"
        onActivated: videoView.togglePlay()
    }
    Shortcut {
        enabled: root.videoItem === null && root.dialog === null && !root.typing
        sequence: "Space"
        onActivated: root.togglePlay()
    }
    // Video keys, only while a video is open.
    Shortcut {
        enabled: root.videoItem !== null && root.dialog === null
        sequence: "Left"
        onActivated: videoView.skip(-10)
    }
    Shortcut {
        enabled: root.videoItem !== null && root.dialog === null
        sequence: "Right"
        onActivated: videoView.skip(10)
    }
    Shortcut {
        enabled: root.videoItem !== null && root.dialog === null
        sequence: "F"
        onActivated: root.toggleFullScreen()
    }

    // Listen party (guest): the host started a song; play it here at their spot.
    Connections {
        target: party
        function onStartTrack(item, posMs, playing) {
            root.listOrder = [item]
            root.queue = [item]
            root.queueIndex = 0
            player.source = item.url
            player.setPosition(posMs)
            if (playing) player.play(); else player.pause()
        }
    }

    Connections {
        target: player
        function onEndOfMedia() { root.countPlay(); root.next(); Qt.callLater(root.dropFinishedDownloads) }
        function onPositionChanged() { if (!root.playCounted) root.countPlay(); root.bookTick(); root.podcastTick(); root.bookSpotTick() }
        function onFailed(message) {
            if (root.nowPlaying)
                root.showMessage("couldn't play \"" + root.nowPlaying.title + "\"", message)
        }
    }

    Connections {
        target: device
        function onConnectedChanged() {
            if (!device.connected && root.page === "device")
                root.page = "collection"
        }
    }

    // ---- header pivots ----
    Column {
        id: header
        anchors { left: parent.left; top: parent.top; leftMargin: 36; topMargin: 10 }
        spacing: 0

        Pivot {
            items: device.connected ? ["quickplay", "collection", "device"] : ["quickplay", "collection"]
            current: root.page
            size: 46
            onPicked: (name) => root.page = name
        }
        Pivot {
            visible: root.page === "collection"
            items: root.sections
            labels: ({ "friends": "squirt" })   // the Zune's name for sharing with friends
            current: root.section
            size: 22
            weight: Font.Normal
            onPicked: (name) => root.section = name
        }
        Item { width: 1; height: 8 }
        Pivot {
            visible: root.page === "collection" && root.section === "videos"
            items: ["movies", "tv shows", "other videos"]
            current: root.videoMode
            size: 13
            weight: Font.DemiBold
            onPicked: (name) => root.videoMode = name
        }
        Row {
            visible: root.page === "collection" && root.section === "music"
            spacing: 40
            Pivot {
                items: ["artists", "albums", "songs", "genres", "playlists"]
                current: root.musicMode
                size: 13
                weight: Font.DemiBold
                onPicked: (name) => root.musicMode = name
            }
            LinkText {
                anchors.verticalCenter: parent.verticalCenter
                text: "shuffle all"
                color: theme.accent
                font.pixelSize: 13
                font.weight: Font.DemiBold
                onClicked: root.shuffleAll()
            }
        }
    }

    Row {
        anchors { right: parent.right; top: parent.top; rightMargin: 36; topMargin: 24 }
        spacing: 22
        // The Zune is busy (converting / sending a video, deleting, copying): say so on every page.
        Text {
            anchors.verticalCenter: parent.verticalCenter
            visible: device.busy && root.page !== "device"
            text: device.status
            color: theme.dim
            font.pixelSize: 13
            elide: Text.ElideRight
            width: Math.min(implicitWidth, 420)
        }
        // In a listen party: who you're listening with (click: the friends tab, to leave or see more).
        LinkText {
            anchors.verticalCenter: parent.verticalCenter
            visible: party.active
            text: party.hosting ? "listen party: " + party.members.join(", ")
                                : "listening with " + (party.members.length ? party.members.join(", ") : party.hostName)
            color: theme.accent
            font.pixelSize: 13
            onClicked: { root.page = "collection"; root.section = "friends" }
        }
        Text {
            visible: library.scanning
            text: library.scanTotal > 0 ? "scanning " + library.scanDone + " of " + library.scanTotal : "scanning..."
            color: theme.dim
            font.pixelSize: 13
        }
        LinkText {   // up top only while it's new (Nov 30 - Dec 20); the rest of the year it's in settings > about
            anchors.verticalCenter: parent.verticalCenter
            visible: root.yearSeason
            text: "your year"
            active: root.page === "wrapped"
            onClicked: root.page = "wrapped"
        }
        LinkText {
            anchors.verticalCenter: parent.verticalCenter
            text: "settings"
            active: root.page === "settings"
            onClicked: root.openSettings("collection")
        }
        Row {   // Botched Sync badge + wordmark
            anchors.verticalCenter: parent.verticalCenter
            spacing: 8
            Image {
                anchors.verticalCenter: parent.verticalCenter
                source: "qrc:/assets/botched-mark-small.png"
                height: 26
                width: Math.round(height * 128 / 145)
                smooth: true
                mipmap: true
            }
            Column {
                anchors.verticalCenter: parent.verticalCenter
                spacing: -2
                Wordmark { size: 17 }
                Text {   // the Zune's old line, with a wink
                    text: "welcome to the social, again"
                    color: theme.dim
                    font.pixelSize: 10
                    font.italic: true
                    font.letterSpacing: 0.4
                }
            }
        }
    }

    // ---- content ----
    Loader {
        id: content
        anchors {
            left: parent.left; right: parent.right; top: header.bottom; bottom: bottomBar.top
            leftMargin: 36; rightMargin: 36; topMargin: 18; bottomMargin: 10
        }
        sourceComponent: root.page === "wrapped" ? wrappedPage
                       : root.page === "quickplay" ? quickplayPage
                       : root.page === "device" ? devicePage
                       : root.page === "settings" ? settingsPage
                       : root.section === "music" ? musicPage
                       : root.section === "podcasts" ? podcastPage
                       : root.section === "videos" ? videoLibraryPage
                       : root.section === "jellyfin" ? jellyfinPage
                       : root.section === "audiobooks" ? audiobookPage
                       : root.section === "friends" ? friendsPage
                       : root.section === "requests" ? requestsPage
                       : mediaPage
    }
    Component { id: quickplayPage; QuickplayView {} }
    Component { id: wrappedPage; WrappedView {} }
    Component { id: devicePage; DeviceView {} }
    Component { id: settingsPage; SettingsView {} }
    Component { id: musicPage; MusicView { mode: root.musicMode } }
    Component { id: mediaPage; MediaView { kind: root.section } }
    Component { id: podcastPage; PodcastView {} }
    Component { id: videoLibraryPage; VideoLibrary { mode: root.videoMode } }
    Component { id: jellyfinPage; JellyfinView {} }
    Component { id: audiobookPage; AudiobookView {} }
    Component { id: friendsPage; FriendsView {} }
    Component { id: requestsPage; RequestsView {} }

    // Podcast episode page, over the content area (the play bar stays visible).
    EpisodeView {
        anchors.fill: content
        z: 5
        visible: root.episodeItem !== null
        episode: root.episodeItem
    }

    Connections {
        target: jellyfin
        function onProblem(title, message) { root.showMessage(title, message) }
        function onReadyForZune(path, item) { device.sendVideo(path, item, true) }
    }
    Connections {
        target: device
        function onSongsSent(sent, failed, already, message) {
            const quiet = root.autoSyncing
            root.autoSyncing = false
            if (message === "Stopped.") {
                root.showMessage("sync stopped", sent + (sent === 1 ? " song" : " songs") + " went to your Zune before you stopped it."
                                 + (sent > 0 ? " They're on it with their albums." : ""))
                return
            }
            // Anything this sync left with no album ("Unknown Album" on the Zune): fix it now.
            if (sent > 0) { root.albumsFixedThisConnection = false; Qt.callLater(root.fixZuneAlbums) }
            if (quiet && failed === 0) return   // automatic sync: only speak up about problems
            var parts = []
            if (sent > 0) parts.push(sent + (sent === 1 ? " song" : " songs") + " sent")
            if (already > 0) parts.push(already + (already === 1 ? " was" : " were") + " already on your Zune")
            if (failed > 0) parts.push(failed + " didn't go")
            if (failed > 0 || (sent === 0 && already > 0))
                root.showMessage(failed > 0 ? "some songs didn't go to your zune" : "nothing new to send",
                                 parts.join(", ") + "." + (message ? "\n\n" + message : ""))
        }
        function onVideoSent(title, ok, message) {
            if (!ok) root.showMessage("couldn't send \"" + title + "\"", message)
            else if (message !== "") root.showMessage("\"" + title + "\" is on your zune", message)
        }
    }

    // ---- bottom bar ----
    Item {
        id: bottomBar
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
        height: 92

        Rectangle {
            anchors { left: parent.left; right: parent.right; top: parent.top }
            height: 1
            color: theme.faint
        }
        DeviceBadge {
            anchors { left: parent.left; leftMargin: 36; verticalCenter: parent.verticalCenter }
            width: 250
            onClicked: if (device.connected) root.page = "device"
        }
        TransportBar {
            anchors.centerIn: parent
            width: Math.max(260, Math.min(520, parent.width - 760))
        }
        VolumeControl {
            anchors { right: nowPlaying.left; rightMargin: 16; verticalCenter: parent.verticalCenter }
            width: 104
        }
        NowPlaying {
            id: nowPlaying
            anchors { right: parent.right; rightMargin: 36; verticalCenter: parent.verticalCenter }
            width: 220
        }
    }

    // ---- video player (covers the window while a video is open) ----
    VideoView {
        id: videoView
        anchors.fill: parent
        z: 150
    }

    // ---- first-time setup (over everything but dialogs and menus) ----
    property bool showSetup: !library.setupDone()
    Loader {
        anchors.fill: parent
        z: 180
        active: root.showSetup
        sourceComponent: FirstRunSetup { onFinished: root.showSetup = false }
    }

    // ---- dialog layer ----
    Item {
        anchors.fill: parent
        visible: root.dialog !== null
        z: 200

        Rectangle {
            anchors.fill: parent
            color: "#000000"
            opacity: 0.4
            MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onWheel: (wheel) => {} }
        }
        Rectangle {
            id: dialogPanel
            anchors.centerIn: parent
            width: Math.min(root.dialogData && root.dialogData.wide ? 940 : 560, parent.width - 80)
            height: dialogLoader.item ? dialogLoader.item.height + 56 : 0
            color: theme.bg
            border.color: theme.faint
            border.width: 1
            Rectangle {   // zune pink edge
                anchors { left: parent.left; right: parent.right; top: parent.top }
                height: 4
                color: theme.accent
            }
            Loader {
                id: dialogLoader
                x: 28
                y: 30
                width: dialogPanel.width - 56
                sourceComponent: root.dialog
            }
        }
    }

    // ---- right-click menu layer (on top of everything) ----
    ZuneMenu { z: 300 }
}
