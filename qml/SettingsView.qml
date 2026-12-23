// settings, in categories: collection (folders), zune, music (album art, Smart DJ),
// videos (cover keys), jellyfin, appearance, untested (new features not yet proven on a real Zune), about.
import QtQuick

Item {
    id: settings

    property string pickingFor: ""   // which field the folder dialog is filling
    readonly property var categoryNames: ["collection", "zune", "music", "videos", "podcasts", "jellyfin", "appearance", "untested", "about"]
    readonly property string category: root.settingsCategory   // kept on root so other pages can open a category
    onCategoryChanged: flick.contentY = 0

    function applyFolders() {
        library.musicFolder = musicField.text
        library.videoFolder = videoField.text
        library.podcastFolder = podcastField.text
        library.audiobookFolder = audiobookField.text
        library.rescan()
    }

    // File and folder choosers come from C++ (background.pick…): QML's FileDialog and
    // FolderDialog didn't open in the AppImage.
    function browseFor(kind, currentPath) {
        pickingFor = kind
        const path = background.pickFolder("choose your " + kind + " folder", currentPath)
        if (path === "") return
        if (kind === "music") musicField.text = path
        else if (kind === "videos") videoField.text = path
        else if (kind === "podcasts") podcastField.text = path
        else if (kind === "audiobooks") audiobookField.text = path
        settings.applyFolders()
    }

    // ---- podcast lists (OPML) from / for other podcast apps ----
    function importPodcastList() {
        const path = background.pickFile("import a podcast list", "Podcast lists (*.opml *.xml *.txt);;All files (*)")
        if (path === "") return
        var n = podcasts.importOpml(library.urlFromPath(path))
        if (n < 0)
            root.showMessage("couldn't read that file", "The app couldn't open that file.")
        else if (n === 0)
            root.showMessage("nothing new to add", "That list has no podcasts you aren't already subscribed to.")
    }
    function exportPodcastList() {
        const path = background.saveFile("export your podcast list", "Podcast list (*.opml)",
                                         library.podcastFolder + "/podcasts.opml", "opml")
        if (path === "") return
        if (podcasts.exportOpml(library.urlFromPath(path)))
            root.showMessage("podcast list saved", "Open it in any podcast app to bring your shows along.")
        else
            root.showMessage("couldn't save the list", "The app couldn't write to that place.")
    }
    Connections {
        target: podcasts
        function onImportFinished(added, failed) {
            root.showMessage("podcast list imported",
                             added + (added === 1 ? " podcast" : " podcasts") + " added"
                             + (failed > 0 ? ", " + failed + " couldn't be reached." : ".")
                             + (added > 0 ? " The newest three episodes of each are downloading." : ""))
        }
    }

    function chooseMyPicture() {
        const path = background.pickFile("choose your picture", "Images (*.jpg *.jpeg *.png *.webp *.bmp)")
        if (path !== "" && !friends.setMyPicture(library.urlFromPath(path)))
            root.showMessage("couldn't use that image", "The app couldn't read that file as a picture.")
    }

    // Categories down the left, like the Zune software's settings.
    Column {
        id: categories
        width: 190
        spacing: 6
        Text { text: "settings"; font.pixelSize: 26; font.weight: Font.Light; color: theme.text; bottomPadding: 14 }
        Repeater {
            model: settings.categoryNames
            delegate: Text {
                required property string modelData
                text: modelData
                font.pixelSize: 20
                color: settings.category === modelData ? theme.accent
                     : catArea.containsMouse ? theme.text : theme.dim
                MouseArea {
                    id: catArea
                    anchors { fill: parent; margins: -4 }
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.settingsCategory = parent.modelData
                }
            }
        }
    }

    Flickable {
        id: flick
        anchors { left: categories.right; leftMargin: 36; right: parent.right; top: parent.top; bottom: parent.bottom }
        contentHeight: column.height + 20
        clip: true
        boundsBehavior: Flickable.StopAtBounds

        Column {
            id: column
            width: Math.min(parent.width, 760)
            spacing: 16
            topPadding: 8

            Column {
                visible: settings.category === "collection"
                width: parent.width
                spacing: 16
                ColumnHeader { text: "WHERE YOUR MEDIA IS STORED" }
                FolderField {
                    id: musicField; label: "music"; value: library.musicFolder
                    onBrowse: settings.browseFor(label, text)
                    onSubmitted: settings.applyFolders()
                }
                FolderField {
                    id: videoField; label: "videos"; value: library.videoFolder
                    onBrowse: settings.browseFor(label, text)
                    onSubmitted: settings.applyFolders()
                }
                FolderField {
                    id: podcastField; label: "podcasts"; value: library.podcastFolder
                    onBrowse: settings.browseFor(label, text)
                    onSubmitted: settings.applyFolders()
                }
                FolderField {
                    id: audiobookField; label: "audiobooks"; value: library.audiobookFolder
                    onBrowse: settings.browseFor(label, text)
                    onSubmitted: settings.applyFolders()
                }

                Row {
                    spacing: 24
                    LinkText { text: "save and rescan"; color: theme.accent; font.pixelSize: 16; onClicked: settings.applyFolders() }
                    Text {
                        visible: library.scanning
                        text: "scanning " + library.scanDone + " of " + library.scanTotal
                        color: theme.dim
                        font.pixelSize: 14
                    }
                    Text {
                        visible: !library.scanning
                        text: library.songCount + " songs in your collection"
                        color: theme.dim
                        font.pixelSize: 14
                    }
                }
                ColumnHeader { text: "DUPLICATES" }
                LinkText {
                    readonly property int count: library.revision >= 0 ? library.numberedTitles() : 0
                    visible: count > 0
                    text: "fix " + count + (count === 1 ? " title" : " titles") + " with track numbers stuck on the front"
                    color: theme.accent
                    font.pixelSize: 16
                    enabled: !library.scanning
                    onClicked: {
                        const n = library.fixNumberedTitles()
                        root.showMessage("titles fixed", n + (n === 1 ? " song's title was" : " songs' titles were")
                                         + " cleaned up, like \"08 - 08 - Song\" to \"Song\". Now find duplicate songs "
                                         + "to clear out the extra copies.")
                    }
                }
                LinkText {
                    text: "find duplicate songs"
                    color: theme.accent
                    font.pixelSize: 16
                    enabled: !library.scanning
                    onClicked: root.findDuplicates("collection")
                }
                Text {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    text: "Finds the same song more than once (same title and artist, any spelling, about the same length), "
                          + "shows which copy stays, and moves the extras to your trash after you look them over. "
                          + "The copy on the original studio album stays over a greatest-hits, live or soundtrack copy."
                    color: theme.dim
                    font.pixelSize: 13
                }
                LinkText {
                    text: "find live recordings"
                    color: theme.accent
                    font.pixelSize: 16
                    enabled: !library.scanning
                    onClicked: root.findLive()
                }
                Text {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    text: "Lists songs and albums marked live (\"(Live)\", \"Live at …\", Unplugged, In Concert) "
                          + "so you can move the ones you don't want to your trash."
                    color: theme.dim
                    font.pixelSize: 13
                }
            }
            Column {
                visible: settings.category === "zune"
                width: parent.width
                spacing: 16
                ColumnHeader { text: "ZUNE DRIVER"; visible: Qt.platform.os === "windows" }
                LinkText {
                    visible: Qt.platform.os === "windows"
                    text: "set up the zune driver (step by step)..."
                    font.pixelSize: 15
                    onClicked: root.openZuneDriver()
                }
                ColumnHeader { text: "YOUR ZUNE'S NAME" }
                Row {
                    spacing: 18
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: device.connected ? (device.info.name || "zune") : "no zune plugged in"
                        color: device.connected ? theme.text : theme.dim
                        font.pixelSize: 18
                    }
                    LinkText {
                        anchors.verticalCenter: parent.verticalCenter
                        visible: device.connected
                        enabled: !device.busy
                        text: "rename"
                        font.pixelSize: 15
                        onClicked: root.renameZune()
                    }
                }
                Item { width: 1; height: 4 }
                ColumnHeader { text: "THE FIRST TIME A ZUNE CONNECTS" }
                Pivot {
                    items: ["copy its songs to this computer", "don't copy"]
                    current: library.autoImport ? "copy its songs to this computer" : "don't copy"
                    size: 18
                    weight: Font.Normal
                    onPicked: (name) => library.autoImport = (name !== "don't copy")
                }
                Text {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    text: "Only the first time a Zune connects, every song on it that isn't on this computer is copied into your "
                          + "collection (music folder / Artist / Album). It never copies by itself after that: songs you delete "
                          + "in Botched Sync come off the Zune too, and they're never copied back. To copy later, use "
                          + "the \"copy … songs that aren't on this computer\" link on the device page."
                    color: theme.dim
                    font.pixelSize: 13
                }
                ColumnHeader { text: "SONG QUALITY ON THE ZUNE" }
                Pivot {
                    id: convertPick
                    property string mode: String(library.setting("zuneConvert", "needed"))
                    items: ["convert only when needed", "always convert"]
                    current: mode === "mp3" ? "always convert" : "convert only when needed"
                    size: 18
                    weight: Font.Normal
                    onPicked: (name) => {
                        mode = name === "always convert" ? "mp3" : "needed"   // "mp3": the setting's old name
                        library.setSetting("zuneConvert", mode)
                    }
                }
                Pivot {
                    id: convertTo
                    property string to: String(library.setting("zuneConvertTo", "mp3"))
                    items: ["320 kbps mp3", "256 kbps aac"]
                    current: to === "aac" ? "256 kbps aac" : "320 kbps mp3"
                    size: 18
                    weight: Font.Normal
                    onPicked: (name) => {
                        to = name === "256 kbps aac" ? "aac" : "mp3"
                        library.setSetting("zuneConvertTo", to)
                    }
                }
                Text {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    readonly property string target: convertTo.to === "aac" ? "256 kbps AAC" : "320 kbps MP3"
                    text: "Anything the Zune can't play well (FLAC, Ogg, Opus, WAV, Apple Lossless, or audio above 48 kHz or "
                          + "320 kbps) is turned into a " + target + " when it's sent. "
                          + (convertTo.to === "aac"
                             ? "AAC at 256 kbps sounds about as good as MP3 at 320 and takes a fifth less room. "
                             : "320 kbps MP3 is the best quality MP3 the Zune plays. ")
                          + (convertPick.mode === "mp3"
                             ? (convertTo.to === "aac"
                                ? "WMA songs are converted too; AAC/M4A songs go as they are. "
                                : "WMA and AAC/M4A songs are converted too. ")
                               + "MP3s at or under 320 kbps go as they are (making them bigger wouldn't make them sound better)."
                             : "MP3, WMA and AAC/M4A songs the Zune plays go as they are.")
                          + " Your files here aren't changed."
                    color: theme.dim
                    font.pixelSize: 13
                }
                Item { width: 1; height: 4 }
                ColumnHeader { text: "AUDIOBOOKS READY AHEAD OF TIME" }
                Pivot {
                    items: ["on", "off"]
                    current: zunePrep.enabled ? "on" : "off"
                    size: 18
                    weight: Font.Normal
                    onPicked: (name) => zunePrep.enabled = name === "on"
                }
                Text {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    text: (zunePrep.enabled
                           ? "Audiobooks are turned into Zune-ready MP3s in the background, one file at a time, so sending a book "
                             + "only copies files. "
                           : "Audiobooks are converted when you send them, which takes longer. ")
                          + (zunePrep.total > 0 ? zunePrep.ready + " of " + zunePrep.total + " parts ready, using "
                             + library.formatSize(zunePrep.cacheBytes) + "." : "")
                    color: theme.dim
                    font.pixelSize: 13
                }
                Text {
                    width: parent.width
                    visible: zunePrep.status !== ""
                    elide: Text.ElideRight
                    text: zunePrep.status
                    color: theme.accent
                    font.pixelSize: 13
                }
                LinkText {
                    visible: zunePrep.cacheBytes > 0
                    text: "delete the ready copies"
                    font.pixelSize: 13
                    onClicked: zunePrep.clear()
                }
                Item { width: 1; height: 4 }
                ColumnHeader { text: "MUSIC SYNC" }
                Pivot {
                    items: ["all music", "only what i pick", "off"]
                    current: library.musicSync === "all" ? "all music" : library.musicSync === "picked" ? "only what i pick" : "off"
                    size: 18
                    weight: Font.Normal
                    onPicked: (name) => library.musicSync = name === "all music" ? "all" : name === "only what i pick" ? "picked" : "off"
                }
                Text {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    text: library.musicSync === "all"
                          ? "Every song in your collection goes to the Zune whenever it connects (songs already there are skipped). "
                            + "If it fills up, syncing stops there."
                        : library.musicSync === "picked"
                          ? "Only what you mark goes to the Zune whenever it connects: right-click an artist, album or song and "
                            + "choose \"Sync to Zune\". A marked artist or album takes in songs you add to it later. "
                            + "Marked so far: " + (library.syncRevision >= 0 ? library.pickedCount() : 0) + "."
                        : "Nothing goes to the Zune by itself. You can still right-click songs, albums or artists and choose "
                          + "\"Send to Zune\"."
                    color: theme.dim
                    font.pixelSize: 13
                }
                LinkText {
                    visible: library.musicSync !== "off"
                    text: device.connected ? "sync now" : "sync now (connect your zune first)"
                    enabled: device.connected
                    color: theme.accent
                    font.pixelSize: 15
                    onClicked: root.syncMusicNow(false)
                }
                LinkText {
                    visible: device.connected && !device.busy && device.songs.length > 0
                    text: "delete all music on the zune"
                    color: theme.dim
                    font.pixelSize: 15
                    onClicked: root.confirmDeleteAllMusicFromZune()
                }
            }
            Column {
                visible: settings.category === "music"
                width: parent.width
                spacing: 16
                ColumnHeader { text: "ALBUM ART" }
                Row {
                    spacing: 24
                    LinkText {
                        visible: !artFinder.busy
                        text: "find missing album art"
                        color: theme.accent
                        font.pixelSize: 16
                        onClicked: root.findMissingArt()
                    }
                    Text {
                        visible: artFinder.busy && artFinder.status !== ""
                        text: artFinder.status
                        color: theme.dim
                        font.pixelSize: 14
                    }
                    LinkText {
                        visible: artFinder.busy
                        text: "stop"
                        onClicked: artFinder.cancel()
                    }
                }
                Text {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    text: "Looks up albums without a cover on MusicBrainz and the Cover Art Archive. "
                          + "To choose a cover yourself, right-click an album and pick Find album art."
                    color: theme.dim
                    font.pixelSize: 13
                }

                ColumnHeader { text: "TAG CLEANUP" }
                LinkText {
                    readonly property int count: library.revision >= 0 && !library.scanning ? library.genreGroups().length : 0
                    text: count > 0 ? "clean up " + count + (count === 1 ? " genre" : " genres") + " spelled more than one way"
                                    : "genres are tidy"
                    color: count > 0 ? theme.accent : theme.dim
                    font.pixelSize: 16
                    enabled: !library.scanning
                    onClicked: root.cleanUpGenres()
                }
                Row {
                    spacing: 24
                    LinkText {
                        readonly property int count: library.revision >= 0 && !library.scanning ? library.messyAlbums().length : 0
                        visible: !artFinder.busy
                        text: count > 0 ? "fix tags on " + count + (count === 1 ? " album" : " albums") + " from MusicBrainz"
                                        : "no album is missing tags"
                        color: count > 0 ? theme.accent : theme.dim
                        font.pixelSize: 16
                        enabled: !library.scanning && count > 0
                        onClicked: root.fixTags(library.messyAlbums())
                    }
                    Text {
                        visible: artFinder.busy && artFinder.status !== ""
                        text: artFinder.status
                        color: theme.dim
                        font.pixelSize: 14
                    }
                    LinkText {
                        visible: artFinder.busy
                        text: "stop"
                        onClicked: artFinder.cancel()
                    }
                }
                Text {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    text: "Genres: \"Hip-Hop\", \"Hip Hop\" and \"hiphop\" become one (you pick the spelling). "
                          + "Tags: albums missing a year, track numbers or an album artist, or with numbers stuck on titles, "
                          + "are looked up on MusicBrainz (about two seconds an album). You see every change before it's made, "
                          + "and they're written into the song files. To check any album, right-click it and pick Fix tags from MusicBrainz."
                    color: theme.dim
                    font.pixelSize: 13
                }
                Item { width: 1; height: 4 }
                ColumnHeader { text: "SMART DJ" }
                Text {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    text: analyzer.running
                          ? "Listening to your music: " + analyzer.done + " of " + analyzer.total + " songs. It runs in the background at low priority."
                          : analyzer.analyzedCount + " songs analyzed. New songs are analyzed automatically."
                    color: theme.text
                    font.pixelSize: 14
                }
                Text {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    text: "Smart DJ measures each song's tempo, energy, brightness and sound to build the mixes on quickplay "
                          + "and Play Smart DJ mix on the right-click menu."
                    color: theme.dim
                    font.pixelSize: 13
                }
            }
            // Friend sync (also under "music": it only shares music)
            Column {
                visible: settings.category === "music"
                width: parent.width
                spacing: 16
                Item { width: 1; height: 4 }
                ColumnHeader { text: "FRIEND SYNC" }
                Text {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    text: "Share music with friends who use Botched Sync. Everyone puts in the same server and group code. "
                          + "Then each of you can see the others' libraries under collection > friends, and choose to get "
                          + "everything, only what you pick, or nothing from each person. Songs arrive in your music folder "
                          + "under \"From Friends\" and are never deleted when a friend deletes theirs."
                    color: theme.dim
                    font.pixelSize: 13
                }
                Pivot {
                    id: fsOn
                    items: ["on", "off"]
                    current: friends.enabled ? "on" : "off"
                    size: 18
                    weight: Font.Normal
                    onPicked: (name) => friends.configure(name === "on", fsServer.text, fsPassword.text, fsGroup.text, fsName.text, fsMatrix.text)
                }
                Row {
                    spacing: 18
                    Rectangle {   // your picture
                        width: 72; height: 72; radius: 36
                        color: theme.faint
                        clip: true
                        Text {
                            anchors.centerIn: parent
                            visible: friends.myPicture === ""
                            text: fsName.text.length > 0 ? fsName.text.charAt(0).toUpperCase() : "?"
                            color: theme.dim
                            font.pixelSize: 32
                            font.weight: Font.Light
                        }
                        Image {
                            anchors.fill: parent
                            visible: friends.myPicture !== ""
                            source: friends.myPicture
                            cache: false
                            fillMode: Image.PreserveAspectCrop
                        }
                    }
                    Column {
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 8
                        EditField {
                            id: fsName
                            width: 260
                            label: "your name (what friends see)"
                            text: friends.myName
                        }
                        Row {
                            spacing: 18
                            LinkText { text: "choose picture"; onClicked: settings.chooseMyPicture() }
                            LinkText { visible: friends.myPicture !== ""; text: "remove picture"; onClicked: friends.clearMyPicture() }
                        }
                    }
                }
                EditField {
                    id: fsMatrix
                    width: 360
                    label: "your Matrix ID (optional, for example @you:example.com)"
                    text: friends.matrixId
                }
                Text {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    text: "With a Matrix ID, the music request bot invites you to the Music Requests room, "
                          + "and your friends see your Matrix ID next to your name."
                    color: theme.dim
                    font.pixelSize: 12
                }
                EditField {
                    id: fsServer
                    width: 520
                    label: "server address (for example wss://sync.example.com)"
                    text: friends.server
                }
                EditField {
                    id: fsPassword
                    width: 300
                    label: "server password (if the server has one)"
                    text: friends.password
                    Component.onCompleted: input.echoMode = TextInput.Password
                }
                Row {
                    spacing: 14
                    EditField {
                        id: fsGroup
                        width: 360
                        label: "group code (everyone in the group uses the same one)"
                        text: friends.group
                    }
                    LinkText {
                        anchors.bottom: parent.bottom
                        anchors.bottomMargin: 7
                        text: "make a new code"
                        onClicked: fsGroup.text = friends.newGroupCode()
                    }
                    LinkText {
                        anchors.bottom: parent.bottom
                        anchors.bottomMargin: 7
                        text: "copy"
                        onClicked: { fsGroup.input.selectAll(); fsGroup.input.copy(); fsGroup.input.deselect() }
                    }
                }
                Row {
                    spacing: 24
                    LinkText {
                        text: "save and connect"
                        color: theme.accent
                        font.pixelSize: 16
                        onClicked: friends.configure(true, fsServer.text, fsPassword.text, fsGroup.text, fsName.text, fsMatrix.text)
                    }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: friends.status
                        color: theme.dim
                        font.pixelSize: 13
                    }
                }

                // Phone pairing: the Botched Sync phone app scans this to join the group.
                ColumnHeader { text: "PHONE"; topPadding: 12 }
                Text {
                    width: Math.min(parent.width, 620)
                    wrapMode: Text.WordWrap
                    color: theme.dim
                    font.pixelSize: 13
                    text: "Stream your music and your friends' music on your phone with the Botched Sync Android app. "
                          + "Open it, tap \"scan pairing code\" and point it at this code. It joins your group but "
                          + "shares nothing back, and it won't show up as a friend. The code holds the server password, "
                          + "so don't post it anywhere."
                }
                LinkText {
                    id: pairLink
                    property bool showing: false
                    visible: friends.server !== "" && friends.group.length >= 8
                    text: showing ? "hide pairing code" : "show pairing code"
                    color: theme.accent
                    onClicked: {
                        showing = !showing
                        if (showing) pairImage.source = friends.pairingCode()
                    }
                }
                Rectangle {
                    visible: pairLink.showing && pairLink.visible
                    width: 260; height: 260
                    color: "white"
                    Image {
                        id: pairImage
                        anchors.fill: parent
                        anchors.margins: 4
                        smooth: false
                        fillMode: Image.PreserveAspectFit
                    }
                }
            }
            Column {
                visible: settings.category === "videos"
                width: parent.width
                spacing: 16
                ColumnHeader { text: "VIDEO COVERS" }
                Text {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    text: "Movie posters and TV show covers come from The Movie Database (TMDB) and TheTVDB. "
                          + "Both need a free API key from your own account. Paste them here and press Enter; "
                          + "they're stored only on this computer."
                    color: theme.dim
                    font.pixelSize: 13
                }
                Row {
                    spacing: 14
                    EditField {
                        id: tmdbField
                        width: 520
                        label: "The Movie Database (TMDB) API key or read access token: movies and TV"
                        text: library.tmdbKey
                        placeholder: "not set"
                        onSubmitted: library.tmdbKey = text
                    }
                    LinkText {
                        anchors.bottom: parent.bottom
                        anchors.bottomMargin: 7
                        text: "get a key"
                        onClicked: Qt.openUrlExternally("https://www.themoviedb.org/settings/api")
                    }
                }
                Row {
                    spacing: 14
                    EditField {
                        id: tvdbField
                        width: 520
                        label: "TheTVDB API key: TV shows"
                        text: library.tvdbKey
                        placeholder: "not set"
                        onSubmitted: library.tvdbKey = text
                    }
                    LinkText {
                        anchors.bottom: parent.bottom
                        anchors.bottomMargin: 7
                        text: "get a key"
                        onClicked: Qt.openUrlExternally("https://thetvdb.com/api-information")
                    }
                }
                Row {
                    spacing: 24
                    LinkText {
                        text: "save keys and find covers"
                        color: theme.accent
                        font.pixelSize: 15
                        onClicked: {
                            library.tmdbKey = tmdbField.text
                            library.tvdbKey = tvdbField.text
                            artFinder.findVideoPosters()
                        }
                    }
                    Text {
                        visible: artFinder.status !== ""
                        text: artFinder.status
                        color: theme.dim
                        font.pixelSize: 13
                    }
                }
            }
            Column {
                visible: settings.category === "podcasts"
                width: parent.width
                spacing: 16
                ColumnHeader { text: "PODCASTS ON YOUR ZUNE" }
                Pivot {
                    items: ["newest 3", "newest 5", "off"]
                    current: podcasts.zuneCount === 5 ? "newest 5" : podcasts.zuneCount === 3 ? "newest 3" : "off"
                    size: 18
                    weight: Font.Normal
                    onPicked: (name) => podcasts.zuneCount = name === "newest 5" ? 5 : name === "newest 3" ? 3 : 0
                }
                Text {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    text: podcasts.zuneCount > 0
                          ? "Each time your Zune connects, the newest " + podcasts.zuneCount + " episodes of every show you "
                            + "haven't played go on it, and episodes you finished come off. That many stay downloaded here "
                            + "(at least 3); an episode still downloading goes the next time."
                          : "Episodes only go to the Zune when you right-click them and choose \"Send to Zune\". "
                            + "The newest 3 of every show still download here, and episodes you finish on the Zune still come off."
                    color: theme.dim
                    font.pixelSize: 13
                }
                Item { width: 1; height: 4 }
                ColumnHeader { text: "PODCAST LIST" }
                Text {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    text: "Bring your shows over from another podcast app, or take them with you. "
                          + "Podcast apps save the list as an OPML file (look for \"export\" in the old app's settings)."
                    color: theme.dim
                    font.pixelSize: 13
                }
                Row {
                    spacing: 28
                    LinkText {
                        text: "import list"
                        color: theme.accent
                        font.pixelSize: 16
                        onClicked: settings.importPodcastList()
                    }
                    LinkText {
                        visible: podcasts.revision >= 0 && podcasts.shows().length > 0
                        text: "export list"
                        font.pixelSize: 16
                        onClicked: settings.exportPodcastList()
                    }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        visible: podcasts.status !== ""
                        text: podcasts.status
                        color: theme.dim
                        font.pixelSize: 13
                    }
                }
                Item { width: 1; height: 4 }
                ColumnHeader { text: "DOWNLOADS" }
                Text {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    text: "Each podcast downloads its three newest episodes, and keeps the five newest it downloaded on its own. "
                          + "Episodes you download yourself stay until you delete them. Older episodes are listed and play by streaming."
                    color: theme.dim
                    font.pixelSize: 13
                }
            }
            Column {
                visible: settings.category === "jellyfin"
                width: parent.width
                spacing: 16
                ColumnHeader { text: "JELLYFIN" }
                Text {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    visible: jellyfin.signedIn
                    text: "Signed in as " + jellyfin.user + " on " + jellyfin.server + ". Your server's movies and TV shows are under collection > jellyfin."
                    color: theme.text
                    font.pixelSize: 14
                }
                LinkText {
                    visible: jellyfin.signedIn
                    text: "sign out"
                    onClicked: jellyfin.signOut()
                }
                Column {
                    visible: !jellyfin.signedIn
                    spacing: 10
                    Text {
                        width: 620
                        wrapMode: Text.WordWrap
                        text: "Sign in to your Jellyfin server to browse, stream and download its movies and TV shows. "
                              + "Botched Sync keeps a sign-in token on this computer, not your password."
                        color: theme.dim
                        font.pixelSize: 13
                    }
                    EditField {
                        id: jfServer
                        width: 520
                        label: "server address (for example http://192.168.1.20:8096 or https://jellyfin.example.com)"
                        text: jellyfin.server
                        onSubmitted: jfUser.input.forceActiveFocus()
                    }
                    EditField {
                        id: jfUser
                        width: 300
                        label: "username"
                        text: jellyfin.user
                        onSubmitted: jfPass.input.forceActiveFocus()
                    }
                    EditField {
                        id: jfPass
                        width: 300
                        label: "password"
                        Component.onCompleted: input.echoMode = TextInput.Password
                        onSubmitted: jellyfin.signIn(jfServer.text, jfUser.text, jfPass.text)
                    }
                    Row {
                        spacing: 20
                        LinkText {
                            text: "sign in"
                            color: theme.accent
                            font.pixelSize: 16
                            onClicked: jellyfin.signIn(jfServer.text, jfUser.text, jfPass.text)
                        }
                        Text {
                            visible: jellyfin.status !== ""
                            text: jellyfin.status
                            color: theme.dim
                            font.pixelSize: 13
                        }
                    }
                }
            }
            Column {
                // Part of the podcasts category: boosts only apply to podcasts.
                visible: settings.category === "podcasts"
                width: parent.width
                spacing: 16
                Item { width: 1; height: 4 }
                ColumnHeader { text: "LIGHTNING WALLET (BOOSTS)" }
                Text {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    text: "Connect a Lightning wallet to send boosts: sats with a message, straight to the podcasters, "
                          + "split the way the show sets it up. This uses Nostr Wallet Connect, which Alby Hub, Coinos, "
                          + "Primal and other wallets offer. In your wallet, add a connection for Botched Sync, give it a "
                          + "budget (the most it can spend), and paste the code it shows here."
                    color: theme.dim
                    font.pixelSize: 13
                }
                Text {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    visible: wallet.connected
                    text: "Connected" + (wallet.alias !== "" ? " to " + wallet.alias : "")
                          + (wallet.balance >= 0 ? ".  Balance: " + Number(wallet.balance).toLocaleString(Qt.locale(), "f", 0) + " sats" : ".")
                    color: theme.text
                    font.pixelSize: 15
                }
                Row {
                    visible: wallet.connected
                    spacing: 24
                    LinkText { text: "refresh balance"; onClicked: wallet.refreshBalance() }
                    LinkText { text: "disconnect"; onClicked: wallet.disconnectWallet() }
                }
                Column {
                    visible: !wallet.connected
                    spacing: 10
                    EditField {
                        id: nwcField
                        width: 620
                        label: "connection code (starts with nostr+walletconnect://)"
                        Component.onCompleted: input.echoMode = TextInput.Password
                        onSubmitted: wallet.connectWallet(text)
                    }
                    LinkText {
                        text: "connect"
                        color: theme.accent
                        font.pixelSize: 16
                        onClicked: wallet.connectWallet(nwcField.text)
                    }
                }
                Text {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    visible: wallet.status !== ""
                    text: wallet.status
                    color: theme.accent
                    font.pixelSize: 13
                }
                Item { width: 1; height: 4 }
                ColumnHeader { text: "BOOSTS" }
                Row {
                    spacing: 24
                    EditField {
                        width: 200
                        label: "usual boost (sats)"
                        text: String(wallet.defaultBoost)
                        onSubmitted: wallet.defaultBoost = parseInt(text) || 1000
                        onTextChanged: if (parseInt(text) > 0) wallet.defaultBoost = parseInt(text)
                    }
                    EditField {
                        width: 300
                        label: "your name on boosts (optional)"
                        text: wallet.senderName
                        onTextChanged: wallet.senderName = text
                    }
                }
                Text {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    text: "Boost from an episode's page (right-click an episode, Episode details). It shows up when the show "
                          + "has set up Lightning payments. The connection code is kept in this app's settings on this computer; "
                          + "the budget in your wallet is what keeps spending in check."
                    color: theme.dim
                    font.pixelSize: 13
                }
                Item { width: 1; height: 4 }
                ColumnHeader { text: "STREAMING FROM YOUR ZUNE" }
                EditField {
                    width: 260
                    label: "sats a minute (0 = off)"
                    text: String(wallet.streamRate)
                    onTextChanged: { const n = parseInt(text); if (!isNaN(n) && n >= 0) wallet.streamRate = n }
                }
                Text {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    text: "When your Zune connects, podcast episodes you finished on it come off the Zune and are marked played here. "
                          + "If this is above 0, each one also streams sats to the show for its length "
                          + (wallet.streamRate > 0 ? "(a 60-minute episode = " + Number(wallet.streamRate * 60).toLocaleString(Qt.locale(), "f", 0) + " sats)" : "")
                          + ", split the way the show asks, once per episode. Only shows that take Lightning payments get anything."
                    color: theme.dim
                    font.pixelSize: 13
                }
            }
            Column {
                visible: settings.category === "appearance"
                width: parent.width
                spacing: 16
                ColumnHeader { text: "THEME" }
                Pivot {
                    items: ["light", "dark"]
                    current: library.darkTheme ? "dark" : "light"
                    size: 22
                    weight: Font.Normal
                    onPicked: (name) => library.darkTheme = (name === "dark")
                }
            }
            Column {
                visible: settings.category === "untested"
                width: parent.width
                spacing: 16
                Text {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    text: "New features that haven't been fully tested yet. Use them with a bit of care."
                    color: theme.dim
                    font.pixelSize: 13
                }
                ColumnHeader { text: "RESTORE AND FIRMWARE" }
                Text {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    text: "Reinstall the firmware on a Zune 30 or a Zune 4, 8 or 16, like the original Zune software's restore: for a Zune that "
                          + "freezes, won't start, or is stuck in recovery mode. Also installs other firmware versions "
                          + "and custom firmware."
                    color: theme.dim
                    font.pixelSize: 13
                }
                LinkText {
                    text: "restore your zune..."
                    color: theme.accent
                    font.pixelSize: 15
                    onClicked: root.openRestore()
                }
                Item { width: 1; height: 4 }
                ColumnHeader { text: "FACTORY RESET" }
                Text {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    text: "Erase everything on the Zune and start it from empty: songs, videos, pictures, podcasts, audiobooks "
                          + "and playlists. Your collection here isn't touched, and the Zune's software stays. You confirm first."
                    color: theme.dim
                    font.pixelSize: 13
                }
                LinkText {
                    text: device.connected ? "erase everything on " + (device.info.name || "your zune") + "..." : "plug in your zune to reset it"
                    enabled: device.connected && !device.busy
                    color: device.connected ? theme.accent : theme.dim
                    font.pixelSize: 15
                    onClicked: root.confirmFactoryReset()
                }
            }
            Column {
                visible: settings.category === "about"
                width: parent.width
                spacing: 16
                ColumnHeader { text: "ABOUT" }
                Row {
                    spacing: 22
                    Image {
                        source: "qrc:/assets/botched-mark.png"
                        height: 120
                        width: Math.round(height * 400 / 444)
                        smooth: true
                        mipmap: true
                    }
                    Wordmark {
                        anchors.verticalCenter: parent.verticalCenter
                        size: 44
                    }
                }
                Text {
                    text: "Botched Sync  ·  alpha 1.0" + (updater.build !== "" ? "  ·  build " + updater.build : "") + "  ·  libzune " + device.libraryVersion
                    color: theme.dim
                    font.pixelSize: 14
                }
                LinkText {
                    text: "your year"
                    font.pixelSize: 15
                    onClicked: root.page = "wrapped"
                }
                Text {
                    text: "what you listened to and watched, december 1 to november 30"
                    color: theme.dim
                    font.pixelSize: 13
                }
                LinkText {
                    text: "run first-time setup again"
                    font.pixelSize: 15
                    onClicked: root.showSetup = true
                }
                Item { width: 1; height: 4 }
                ColumnHeader { text: "UPDATES" }
                Column {
                    width: parent.width
                    spacing: 8
                    Pivot {
                        visible: updater.available
                        items: ["update by itself", "don't"]
                        current: updater.automatic ? "update by itself" : "don't"
                        size: 18
                        weight: Font.Normal
                        onPicked: (name) => updater.automatic = (name === "update by itself")
                    }
                    Text {
                        width: parent.width
                        wrapMode: Text.WordWrap
                        text: !updater.available
                              ? "This copy was built from source. Update it with: cd ~/zune/zunesync && git pull && bash setup.sh"
                              : updater.state === "downloading"
                                ? updater.detail + "  " + Math.round(updater.progress * 100) + "%"
                                : updater.detail !== "" ? updater.detail
                                : updater.automatic ? "Botched Sync checks GitHub for a newer version a minute after it opens and every 6 hours, "
                                                      + "downloads it in the background, and uses it the next time it opens."
                                                    : "Updates are off. Check by hand below."
                        color: updater.state === "ready" ? theme.accent : theme.dim
                        font.pixelSize: 13
                    }
                    Row {
                        visible: updater.available
                        spacing: 24
                        LinkText {
                            visible: updater.state !== "ready" && updater.state !== "downloading" && updater.state !== "checking"
                            text: "check for updates now"
                            font.pixelSize: 15
                            onClicked: updater.check()
                        }
                        LinkText {
                            visible: updater.state === "ready"
                            text: "restart now"
                            font.pixelSize: 15
                            onClicked: updater.restart()
                        }
                    }
                }
                Item { width: 1; height: 4 }
                ColumnHeader { text: "RUNNING IN THE BACKGROUND" }
                Pivot {
                    items: ["keep running when closed", "quit when closed"]
                    current: background.keepRunning ? "keep running when closed" : "quit when closed"
                    size: 16
                    weight: Font.Normal
                    onPicked: (name) => background.keepRunning = name === "keep running when closed"
                }
                Pivot {
                    items: ["start when I log in", "don't"]
                    current: background.startAtLogin ? "start when I log in" : "don't"
                    size: 16
                    weight: Font.Normal
                    onPicked: (name) => background.startAtLogin = name === "start when I log in"
                }
                Text {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    text: "Kept running, closing the window leaves Botched Sync going, so friend sync, podcast downloads "
                          + "and your Zune stay up to date. "
                          + (background.trayAvailable
                             ? "Its icon in the top bar or tray opens it again; right-click the icon and choose Quit to stop it. "
                             : "Your desktop has no tray icons, so open Botched Sync from the app launcher to bring the window back "
                               + "(on Ubuntu the icons show; on plain GNOME add the AppIndicator extension). ")
                          + "Starting at login opens it in the background, without the window."
                    color: theme.dim
                    font.pixelSize: 13
                }
                Item { width: 1; height: 4 }
                ColumnHeader { text: "APP LAUNCHER"; visible: Qt.platform.os === "linux" }
                Column {
                    id: launcher
                    visible: Qt.platform.os === "linux"   // Mac: drag it into Applications; Windows: the installer
                    property string launchState: library.launcherState()
                    property string problem: ""
                    width: parent.width
                    spacing: 8
                    Text {
                        width: parent.width
                        wrapMode: Text.WordWrap
                        text: launcher.problem !== "" ? launcher.problem
                            : launcher.launchState === "this" ? "Botched Sync is in your app launcher."
                            : launcher.launchState === "other" ? "Your app launcher opens a different copy of Botched Sync. Add this one to switch it over."
                            : "Botched Sync isn't in your app launcher yet."
                              + (library.runningAppImage() !== "" ? " Adding it copies the app to the Applications folder in your home folder, "
                                 + "so it keeps working if you move or delete the download." : "")
                        color: launcher.problem !== "" ? theme.accent : theme.dim
                        font.pixelSize: 13
                    }
                    Row {
                        spacing: 24
                        LinkText {
                            visible: launcher.launchState !== "this"
                            text: "add to app launcher"
                            font.pixelSize: 15
                            onClicked: {
                                launcher.problem = library.addToLauncher()
                                launcher.launchState = library.launcherState()
                            }
                        }
                        LinkText {
                            visible: launcher.launchState !== "none"
                            text: "remove from app launcher"
                            font.pixelSize: 15
                            onClicked: {
                                library.removeFromLauncher()
                                launcher.problem = ""
                                launcher.launchState = library.launcherState()
                            }
                        }
                    }
                }
            }
        }
    }

    // One folder row: label, editable path, "browse" button, and a warning
    // if the folder doesn't exist.
    component FolderField: Column {
        id: field
        property string label: ""
        property string value: ""
        property alias text: input.text
        signal browse()
        signal submitted()
        width: 680
        spacing: 4

        Text { text: field.label; color: theme.text; font.pixelSize: 15 }
        Row {
            spacing: 14
            Rectangle {
                width: 560
                height: 34
                color: "transparent"
                border.width: 1
                border.color: input.activeFocus ? theme.accent : theme.faint
                TextInput {
                    id: input
                    anchors { fill: parent; leftMargin: 10; rightMargin: 10 }
                    verticalAlignment: TextInput.AlignVCenter
                    text: field.value
                    color: theme.text
                    font.pixelSize: 14
                    clip: true
                    selectByMouse: true
                    selectionColor: theme.accent
                    onAccepted: field.submitted()
                }
            }
            LinkText {
                anchors.verticalCenter: parent.verticalCenter
                text: "browse"
                font.pixelSize: 15
                onClicked: field.browse()
            }
        }
        Text {
            visible: !library.folderExists(input.text)
            text: "this folder doesn't exist"
            color: theme.accent
            font.pixelSize: 12
        }
    }
}
