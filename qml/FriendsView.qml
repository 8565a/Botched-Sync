// collection > friends: everyone in your friend-sync group, with their picture,
// name and whole music library. Per person: get everything, only what you pick
// (albums or songs), or nothing.
import QtQuick

Item {
    id: fv
    readonly property int rev: friends.revision
    property string selId: ""
    property string selAlbum: "missing"   // album key, "" = all songs, "missing" = songs you don't have
    property string what: "music"         // music | audiobooks

    readonly property var people: rev >= 0 ? friends.friends() : []
    readonly property var person: {
        for (var i = 0; i < people.length; i++) if (people[i].id === selId) return people[i]
        return null
    }
    readonly property var albums: rev >= 0 && selId !== "" ? friends.friendAlbums(selId) : []
    readonly property var songs: rev >= 0 && selId !== "" && what === "music" ? friends.friendSongs(selId, selAlbum) : []
    // Search their whole library: title, artist or album with every word typed.
    readonly property bool searching: what === "music" && friendSearch.words.length > 0
    readonly property var found: rev >= 0 && selId !== "" && searching
        ? friends.friendSongs(selId, "").filter(function(s) { return friendSearch.matches(s.title + " " + s.artist + " " + s.realAlbum) })
        : []
    readonly property var books: rev >= 0 && selId !== "" ? friends.friendBooks(selId) : []
    // book rows for the list: title = book, artist = author, album = status, length = size
    readonly property var bookRows: books.map(function(b) {
        return Object.assign({}, b, {
            title: b.book, artist: b.author,
            album: b.status === "have" ? "you have it"
                 : b.status === "getting" ? (b.have > 0 ? "getting it (" + b.have + " of " + b.parts + " parts)" : "getting it")
                 : b.status === "waiting" ? "asked for, when they're online"
                 : b.have > 0 ? b.have + " of " + b.parts + " parts here" : "",
            length: library.formatSize(b.size)
        })
    })

    onPeopleChanged: if (selId === "" && people.length > 0) selId = people[0].id
    onSelIdChanged: { selAlbum = "missing"; friendSearch.clear() }

    readonly property string friendName: person ? person.name : "friend"
    function n(x) { return Number(x).toLocaleString(Qt.locale(), "f", 0) }
    function modeLabel(m) { return m === "all" ? "get everything" : m === "picked" ? "only what I pick" : "off" }
    function modeOf(label) { return label === "get everything" ? "all" : label === "only what I pick" ? "picked" : "off" }

    // Round picture with the first letter of the name when there's no picture.
    component Avatar: Rectangle {
        id: av
        property string source: ""
        property string name: ""
        property bool online: false
        radius: width / 2
        color: theme.faint
        clip: true
        Text {
            anchors.centerIn: parent
            visible: av.source === ""
            text: av.name.length > 0 ? av.name.charAt(0).toUpperCase() : "?"
            color: theme.dim
            font.pixelSize: av.width * 0.45
            font.weight: Font.Light
        }
        Image {
            anchors.fill: parent
            visible: av.source !== ""
            source: av.source
            cache: false
            fillMode: Image.PreserveAspectCrop
            smooth: true
            layer.enabled: false
        }
        Rectangle {   // online dot
            visible: av.online
            width: av.width * 0.26; height: width; radius: width / 2
            anchors { right: parent.right; bottom: parent.bottom; rightMargin: av.width * 0.04; bottomMargin: av.width * 0.04 }
            color: "#3CC24A"
            border.color: theme.bg
            border.width: 2
        }
    }

    // ---- not set up yet ----
    Column {
        visible: fv.people.length === 0
        width: Math.min(parent.width, 600)
        spacing: 14
        Text { text: "friends"; font.pixelSize: 26; font.weight: Font.Light; color: theme.text }
        Text {
            width: parent.width
            wrapMode: Text.WordWrap
            text: !friends.enabled
                  ? "Share music with friends who also use Botched Sync. Everyone uses the same server and group code; "
                    + "each of you can see the others' libraries and get everything, or just the albums and songs you pick."
                  : "Nobody else in your group has connected yet. " + friends.status
            color: theme.text
            font.pixelSize: 14
        }
        LinkText {
            text: friends.enabled ? "friend sync settings" : "set up friend sync"
            color: theme.accent
            font.pixelSize: 16
            onClicked: root.openSettings("music")
        }
    }

    Row {
        anchors.fill: parent
        spacing: 28
        visible: fv.people.length > 0

        // ---- people ----
        Item {
            id: peopleCol
            width: 250
            height: parent.height
            // ---- listen party: everyone hears what the host plays, at the same time ----
            Column {
                id: partyBox
                width: parent.width
                spacing: 6
                ColumnHeader { width: parent.width; text: "LISTEN PARTY" }
                Text {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    visible: party.active
                    text: party.hosting ? "You're the host: whatever you play, everyone in the party hears."
                                        : "In " + party.hostName + "'s party. " + party.hostName + " picks the music."
                    color: theme.text
                    font.pixelSize: 13
                }
                Text {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    visible: party.active && party.members.length > 0
                    text: "listening: " + party.members.join(", ")
                    color: theme.dim
                    font.pixelSize: 12
                }
                LinkText {
                    visible: party.active
                    text: party.hosting ? "end the party" : "leave"
                    color: theme.accent
                    font.pixelSize: 14
                    onClicked: party.leave()
                }
                LinkText {
                    visible: !party.active && friends.online
                    text: "start a listen party"
                    color: theme.accent
                    font.pixelSize: 14
                    onClicked: { party.start(); party.setNowPlaying(root.nowPlaying || {}) }
                }
                Repeater {
                    model: party.active ? [] : party.parties
                    delegate: Column {
                        required property var modelData
                        width: partyBox.width
                        spacing: 1
                        LinkText {
                            text: "join " + modelData.name + "'s party"
                            color: theme.accent
                            font.pixelSize: 14
                            onClicked: party.join(modelData.id)
                        }
                        Text {
                            width: parent.width
                            elide: Text.ElideRight
                            visible: modelData.title !== ""
                            text: "playing " + modelData.title + (modelData.artist ? " · " + modelData.artist : "")
                            color: theme.dim
                            font.pixelSize: 11
                        }
                    }
                }
                Text {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    visible: party.status !== ""
                    text: party.status
                    color: theme.dim
                    font.pixelSize: 11
                }
                Item { width: 1; height: 8 }
            }
            ColumnHeader { id: peopleHdr; anchors.top: partyBox.bottom; width: parent.width; text: "FRIENDS" }
            ListView {
                id: peopleList
                anchors { top: peopleHdr.bottom; topMargin: 8; left: parent.left; right: parent.right; bottom: peopleFoot.top; bottomMargin: 8 }
                clip: true
                spacing: 4
                model: fv.people
                delegate: Rectangle {
                    id: pd
                    required property var modelData
                    width: peopleList.width
                    height: 62
                    color: modelData.id === fv.selId ? theme.faint : pArea.containsMouse ? theme.hover : "transparent"
                    Avatar {
                        id: pAv
                        x: 6
                        anchors.verticalCenter: parent.verticalCenter
                        width: 46; height: 46
                        source: pd.modelData.picture
                        name: pd.modelData.name
                        online: pd.modelData.online
                    }
                    Column {
                        anchors { left: pAv.right; leftMargin: 12; right: parent.right; rightMargin: 6; verticalCenter: parent.verticalCenter }
                        spacing: 2
                        Text {
                            width: parent.width
                            elide: Text.ElideRight
                            text: pd.modelData.name
                            color: pd.modelData.id === fv.selId ? theme.accent : theme.text
                            font.pixelSize: 16
                        }
                        Text {
                            width: parent.width
                            elide: Text.ElideRight
                            visible: pd.modelData.matrix !== ""
                            text: pd.modelData.matrix
                            color: theme.dim
                            font.pixelSize: 11
                        }
                        Text {
                            width: parent.width
                            elide: Text.ElideRight
                            text: pd.modelData.mode === "off" ? "off"
                                  : (pd.modelData.online ? "online" : "offline") + "  ·  " + fv.n(pd.modelData.songs) + " songs"
                            color: theme.dim
                            font.pixelSize: 12
                        }
                    }
                    MouseArea {
                        id: pArea
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        acceptedButtons: Qt.LeftButton | Qt.RightButton
                        onClicked: (mouse) => {
                            fv.selId = pd.modelData.id
                            if (mouse.button === Qt.RightButton) {
                                var p = pd.mapToItem(null, mouse.x, mouse.y)
                                var id = pd.modelData.id
                                root.showMenu([
                                    { text: "Get everything", action: function() { friends.setMode(id, "all") } },
                                    { text: "Only what I pick", action: function() { friends.setMode(id, "picked") } },
                                    { text: "Turn off", action: function() { friends.setMode(id, "off") } },
                                    { separator: true },
                                    { text: "Forget this person", action: function() { friends.forgetFriend(id) } }
                                ], p.x, p.y)
                            }
                        }
                    }
                }
            }
            Column {
                id: peopleFoot
                anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
                spacing: 6
                Text {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    text: friends.status
                    color: theme.dim
                    font.pixelSize: 12
                }
                LinkText { text: "friend sync settings"; font.pixelSize: 13; onClicked: root.openSettings("music") }
            }
        }

        // ---- one person ----
        Item {
            width: parent.width - peopleCol.width - 28
            height: parent.height
            visible: fv.person !== null

            Avatar {
                id: bigAv
                width: 96; height: 96
                source: fv.person ? fv.person.picture : ""
                name: fv.person ? fv.person.name : ""
                online: fv.person ? fv.person.online : false
            }
            SearchBox {
                id: friendSearch
                anchors { right: parent.right; top: bigAv.top }
                visible: fv.what === "music"
                placeholder: "search " + fv.friendName + "'s songs"
            }
            Column {
                id: head
                anchors { left: bigAv.right; leftMargin: 22; right: friendSearch.left; rightMargin: 18; top: bigAv.top }
                spacing: 6
                Row {
                    spacing: 14
                    Text {
                        text: fv.person ? String(fv.person.name).toLowerCase() : ""
                        color: theme.text
                        font.pixelSize: 32
                        font.weight: Font.Light
                    }
                    Text {
                        anchors.baseline: parent.children[0].baseline
                        visible: fv.person !== null && fv.person.matrix !== ""
                        text: fv.person ? fv.person.matrix : ""
                        color: theme.dim
                        font.pixelSize: 14
                    }
                }
                Text {
                    text: fv.person ? fv.n(fv.person.songs) + " songs  ·  " + fv.n(fv.person.missing) + " you don't have"
                                      + (fv.person.wanted > 0 ? "  ·  " + fv.n(fv.person.wanted) + " coming" : "")
                                      + (fv.person.online ? "" : "  ·  offline (their list from last time)") : ""
                    color: theme.dim
                    font.pixelSize: 13
                }
                Pivot {
                    visible: fv.what === "music"
                    items: ["get everything", "only what I pick", "off"]
                    current: fv.person ? fv.modeLabel(fv.person.mode) : ""
                    size: 16
                    weight: Font.Normal
                    onPicked: (label) => friends.setMode(fv.selId, fv.modeOf(label))
                }
                Pivot {
                    items: ["music", "audiobooks"]
                    current: fv.what
                    size: 22
                    onPicked: (name) => fv.what = name
                }
            }

            // albums (tick the ones you want in "only what I pick")
            Item {
                id: albumCol
                visible: fv.what === "music"
                anchors { top: head.bottom; topMargin: 18; left: parent.left; bottom: parent.bottom }
                width: 300
                ColumnHeader { id: albumHdr; width: parent.width; text: "ALBUM" }
                ListView {
                    id: albumList
                    anchors { top: albumHdr.bottom; topMargin: 6; left: parent.left; right: parent.right; bottom: parent.bottom }
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    model: [{ key: "missing", artist: "", album: "songs you don't have", songs: fv.person ? fv.person.missing : 0, have: 0, picked: false },
                            { key: "", artist: "", album: "all songs", songs: fv.person ? fv.person.songs : 0, have: 0, picked: false }].concat(fv.albums)
                    delegate: Rectangle {
                        id: al
                        required property var modelData
                        required property int index
                        readonly property bool special: modelData.key === "" || modelData.key === "missing"
                        readonly property bool complete: !special && modelData.have >= modelData.songs
                        width: albumList.width
                        height: 40
                        color: fv.selAlbum === modelData.key ? theme.faint : alArea.containsMouse ? theme.hover : "transparent"
                        Text {   // pick box
                            id: tick
                            x: 4
                            width: 22
                            anchors.verticalCenter: parent.verticalCenter
                            visible: !al.special && fv.person !== null && fv.person.mode !== "off"
                            text: al.complete ? "✓" : al.modelData.picked ? "☑" : "☐"
                            color: al.complete ? theme.dim : al.modelData.picked ? theme.accent : theme.dim
                            font.pixelSize: 17
                            MouseArea {
                                anchors { fill: parent; margins: -4 }
                                enabled: !al.complete
                                cursorShape: Qt.PointingHandCursor
                                onClicked: friends.pickAlbums(fv.selId, [al.modelData.key], !al.modelData.picked)
                            }
                        }
                        Column {
                            anchors { left: tick.visible ? tick.right : parent.left; leftMargin: tick.visible ? 6 : 8; right: parent.right; rightMargin: 6; verticalCenter: parent.verticalCenter }
                            Text {
                                width: parent.width
                                elide: Text.ElideRight
                                text: al.modelData.album || "Unknown Album"
                                color: fv.selAlbum === al.modelData.key ? theme.accent : theme.text
                                font.pixelSize: 14
                            }
                            Text {
                                width: parent.width
                                elide: Text.ElideRight
                                visible: !al.special || al.modelData.key === "missing"
                                text: al.modelData.key === "missing" ? fv.n(al.modelData.songs) + " songs" : al.modelData.artist + "  ·  " + (al.complete ? "you have it" : al.modelData.have > 0
                                      ? al.modelData.have + " of " + al.modelData.songs + " songs" : al.modelData.songs + " songs")
                                color: theme.dim
                                font.pixelSize: 11
                            }
                        }
                        MouseArea {
                            id: alArea
                            anchors { fill: parent; leftMargin: tick.visible ? 30 : 0 }
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            acceptedButtons: Qt.LeftButton | Qt.RightButton
                            onClicked: (mouse) => {
                                fv.selAlbum = al.modelData.key
                                if (mouse.button === Qt.RightButton && !al.special) {
                                    var p = al.mapToItem(null, mouse.x, mouse.y)
                                    var key = al.modelData.key
                                    root.showMenu([
                                        { text: "Squirt from " + fv.friendName, action: function() { friends.pickAlbums(fv.selId, [key], true) } },
                                        { text: "Don't squirt this album", action: function() { friends.pickAlbums(fv.selId, [key], false) } }
                                    ], p.x, p.y)
                                }
                            }
                        }
                    }
                }
            }

            // songs on that album, with what's happening to each
            // their audiobooks: only come over when you ask for one
            SongList {
                visible: fv.what === "audiobooks"
                anchors { top: head.bottom; topMargin: 18; left: parent.left; right: parent.right; bottom: parent.bottom }
                entries: fv.what === "audiobooks" ? fv.bookRows : []
                columns: [{ key: "title", label: "BOOK", share: 3 }, { key: "artist", label: "AUTHOR", share: 2 },
                          { key: "album", label: "STATUS", share: 2 }, { key: "length", label: "SIZE", px: 84, align: "right" }]
                columnsKey: "friend-books"
                showRating: false
                emptyText: fv.person && fv.person.online ? "no audiobooks from them (or their copy of Botched Sync doesn't share them yet)"
                                                         : "no audiobook list from them yet. it arrives when they're online."
                onContextMenu: (picked, x, y) => {
                    var get = picked.filter(function(b) { return b.status !== "have" && !b.wanted }).map(function(b) { return b.key })
                    var stop = picked.filter(function(b) { return b.wanted && b.status !== "have" }).map(function(b) { return b.key })
                    var items = []
                    if (get.length > 0)
                        items.push({ text: get.length === 1 ? "Squirt from " + fv.friendName : "Squirt " + get.length + " books from " + fv.friendName,
                                     action: function() { friends.getBooks(fv.selId, get, true) } })
                    if (stop.length > 0)
                        items.push({ text: stop.length === 1 ? "Stop squirting this book" : "Stop squirting these",
                                     action: function() { friends.getBooks(fv.selId, stop, false) } })
                    if (items.length > 0) root.showMenu(items, x, y)
                }
                onActivated: (i) => {
                    const b = fv.bookRows[i]
                    if (b && b.status !== "have" && !b.wanted) friends.getBooks(fv.selId, [b.key], true)
                }
            }

            SongList {
                visible: fv.what === "music"
                anchors { top: head.bottom; topMargin: 18; left: albumCol.right; leftMargin: 24; right: parent.right; bottom: parent.bottom }
                entries: fv.searching ? fv.found : fv.songs
                header: fv.searching ? "SONG  ·  " + fv.found.length + " MATCHING \"" + friendSearch.text.trim().toUpperCase() + "\"" : "SONG"
                showArtist: true
                showAlbum: true
                albumHeader: "STATUS"
                showRating: false
                emptyText: fv.searching ? "none of their songs match \"" + friendSearch.text.trim() + "\""
                         : fv.person && fv.person.songs === 0 ? "no song list from them yet. it arrives when they're online."
                         : fv.selAlbum === "missing" ? "you have every song they have" : "no songs"
                onContextMenu: (picked, x, y) => {
                    var keys = picked.filter(function(s) { return !s.have }).map(function(s) { return s.key })
                    if (keys.length === 0) return
                    root.showMenu([
                        { text: keys.length === 1 ? "Squirt from " + fv.friendName : "Squirt " + keys.length + " songs from " + fv.friendName,
                          action: function() { friends.pickSongs(fv.selId, keys, true) } },
                        { text: keys.length === 1 ? "Don't squirt this song" : "Don't squirt these",
                          action: function() { friends.pickSongs(fv.selId, keys, false) } }
                    ], x, y)
                }
            }
        }
    }
}
