// collection > audiobooks: books as a grid of covers, series in reading order,
// and authors. Covers and series come from Audible's catalog (Open Library as a
// backup) unless the book has its own cover; series also come from
// Author/Series/Book folders.
import QtQuick

Item {
    id: ab
    readonly property int rev: library.revision
    property string mode: "books"          // books | series | authors
    property var book: null                // open book page
    property string pickedSeries: ""
    property string pickedAuthor: ""
    property string openSeries: ""         // books: a series tile you opened

    readonly property var books: rev >= 0 ? library.audiobooks() : []
    readonly property var seriesList: rev >= 0 && mode === "series" ? library.audiobookSeries() : []
    readonly property var authors: rev >= 0 && mode === "authors" ? library.audiobookAuthors() : []
    readonly property var parts: rev >= 0 && book ? library.bookParts(book.key) : []

    // Keep the open book's details fresh after a lookup.
    onBooksChanged: if (book) {
        for (var i = 0; i < books.length; i++)
            if (books[i].key === book.key) { book = books[i]; return }
    }
    onSeriesListChanged: if (pickedSeries === "" && seriesList.length > 0) pickedSeries = seriesList[0].name
    onAuthorsChanged: if (pickedAuthor === "" && authors.length > 0) pickedAuthor = authors[0]

    // The books grid: a series is one tile (its first book's cover); click it for its books.
    function stacked(list) {
        var out = [], bySeries = {}
        for (var i = 0; i < list.length; i++) {
            const b = list[i]
            if (b.series === "") { out.push(b); continue }
            var s = bySeries[b.series]
            if (!s) {
                s = { isSeries: true, series: b.series, key: "series\u001f" + b.series, title: b.series,
                      art: b.art, author: b.author, count: 0, firstIndex: b.seriesIndex > 0 ? b.seriesIndex : 1e9 }
                bySeries[b.series] = s
                out.push(s)
            }
            s.count++
            const idx = b.seriesIndex > 0 ? b.seriesIndex : 1e9
            if (idx < s.firstIndex || (s.art === "" && b.art !== "")) { if (idx < s.firstIndex) s.firstIndex = idx; if (b.art !== "") s.art = b.art }
        }
        return out.map(function(t) {
            if (!t.isSeries) return Object.assign({}, t, { artist: t.seriesLabel !== "" ? t.seriesLabel : t.author })
            // a series with one book is just that book
            if (t.count === 1) {
                for (var j = 0; j < list.length; j++)
                    if (list[j].series === t.series) return Object.assign({}, list[j], { artist: list[j].seriesLabel || list[j].author })
            }
            return Object.assign({}, t, { artist: t.count + " books  ·  " + t.author })
        })
    }
    function pick(b) {
        if (b.isSeries) ab.openSeries = b.series
        else ab.book = b
    }

    // Grid tiles: the second line says where the book sits in its series.
    function tiles(list, numbered) {
        return list.map(function(b) {
            return Object.assign({}, b, {
                artist: numbered && b.seriesIndex > 0 ? "book " + b.seriesIndex + "  ·  " + b.author
                      : b.seriesLabel !== "" ? b.seriesLabel : b.author
            })
        })
    }
    function bookMenu(b) {
        return [
            { text: "Play", action: function() { root.playBook(b) } },
            { text: "Open", action: function() { ab.book = b } },
            { text: "Send to Zune", action: function() { root.sendAudiobookToZune(library.bookParts(b.key), b.art) } },
            { text: "Edit book info...", action: function() { root.editBook(b) } },
            { text: "Find cover...", action: function() { root.findBookCover(b) } },
            { text: "Look up every book's cover and series again", action: function() { artFinder.findBookInfo(true) } },
            { separator: true },
            { text: "Open file location", action: function() { root.openFolderOf(library.bookParts(b.key)[0].path) } }
        ]
    }

    // ---- top line ----
    Row {
        id: top
        spacing: 36
        visible: ab.book === null
        Pivot {
            items: ["books", "series", "authors"]
            current: ab.mode
            size: 13
            weight: Font.DemiBold
            onPicked: (name) => ab.mode = name
        }
        LinkText {
            anchors.verticalCenter: parent.verticalCenter
            text: "find missing covers"
            font.pixelSize: 12
            onClicked: artFinder.findMissingBookCovers()
        }
        Text {
            anchors.verticalCenter: parent.verticalCenter
            text: artFinder.status
            visible: text !== ""
            color: theme.dim
            font.pixelSize: 12
        }
    }

    Item {
        anchors { top: top.bottom; topMargin: 14; left: parent.left; right: parent.right; bottom: parent.bottom }
        visible: ab.book === null

        // books (a series is one tile; open it for its books in order)
        LinkText {
            id: seriesBack
            visible: ab.mode === "books" && ab.openSeries !== ""
            text: "‹ all audiobooks"
            font.pixelSize: 15
            onClicked: ab.openSeries = ""
        }
        AlbumGrid {
            anchors { fill: parent; topMargin: seriesBack.visible ? seriesBack.height + 10 : 0 }
            visible: ab.mode === "books"
            header: ab.openSeries !== "" ? ab.openSeries.toUpperCase() + "  ·  IN ORDER" : "BOOK"
            tile: 150
            albums: ab.openSeries !== "" ? ab.tiles(library.booksInSeries(ab.openSeries), true) : ab.stacked(ab.books)
            emptyText: library.scanning ? "scanning..." : "no audiobooks in " + library.audiobookFolder + " yet. pick a different folder in settings."
            onPicked: (b) => ab.pick(b)
            onActivated: (b) => ab.pick(b)
            onContextMenu: (b, x, y) => { if (!b.isSeries) root.showMenu(ab.bookMenu(b), x, y) }
        }

        // series: pick one on the left, its books in order on the right
        Row {
            anchors.fill: parent
            spacing: 28
            visible: ab.mode === "series"
            NameList {
                id: seriesNames
                width: 260
                height: parent.height
                label: "SERIES"
                entries: ab.seriesList.map(function(s) { return s.name })
                current: ab.pickedSeries
                onPicked: (name) => ab.pickedSeries = name
            }
            AlbumGrid {
                width: parent.width - seriesNames.width - 28
                height: parent.height
                header: "IN ORDER"
                tile: 140
                albums: ab.rev >= 0 && ab.pickedSeries !== "" ? ab.tiles(library.booksInSeries(ab.pickedSeries), true) : []
                emptyText: "no series yet. they come from Audible's catalog, or from Author / Series / Book folders."
                onPicked: (b) => ab.book = b
                onActivated: (b) => ab.book = b
                onContextMenu: (b, x, y) => root.showMenu(ab.bookMenu(b), x, y)
            }
        }

        // authors
        Row {
            anchors.fill: parent
            spacing: 28
            visible: ab.mode === "authors"
            NameList {
                id: authorNames
                width: 260
                height: parent.height
                label: "AUTHOR"
                entries: ab.authors
                current: ab.pickedAuthor
                onPicked: (name) => ab.pickedAuthor = name
            }
            AlbumGrid {
                width: parent.width - authorNames.width - 28
                height: parent.height
                header: "BOOK"
                tile: 140
                albums: ab.rev >= 0 && ab.pickedAuthor !== "" ? ab.tiles(library.booksByAuthor(ab.pickedAuthor), false) : []
                onPicked: (b) => ab.book = b
                onActivated: (b) => ab.book = b
                onContextMenu: (b, x, y) => root.showMenu(ab.bookMenu(b), x, y)
            }
        }
    }

    // ---- one book ----
    Item {
        anchors.fill: parent
        visible: ab.book !== null

        LinkText {
            id: back
            text: ab.mode === "books" && ab.openSeries !== "" ? "‹ " + ab.openSeries : "‹ all audiobooks"
            font.pixelSize: 15
            onClicked: ab.book = null
        }
        AlbumArt {
            id: cover
            anchors { top: back.bottom; topMargin: 14 }
            width: 180
            height: 180
            source: ab.book ? ab.book.art : ""
            title: ab.book ? ab.book.title : ""
        }
        Column {
            id: info
            anchors { left: cover.right; leftMargin: 26; right: parent.right; top: cover.top }
            spacing: 6
            Text {
                width: parent.width
                wrapMode: Text.WordWrap
                maximumLineCount: 2
                elide: Text.ElideRight
                text: ab.book ? String(ab.book.title).toLowerCase() : ""
                color: theme.text
                font.pixelSize: 30
                font.weight: Font.Light
            }
            Text {
                text: ab.book ? ab.book.author : ""
                color: theme.text
                font.pixelSize: 16
            }
            LinkText {
                visible: ab.book !== null && ab.book.series !== ""
                text: ab.book ? ab.book.seriesLabel : ""
                font.pixelSize: 14
                onClicked: { ab.pickedSeries = ab.book.series; ab.mode = "series"; ab.book = null }
            }
            Text {
                text: ab.book ? ab.book.parts + (ab.book.parts === 1 ? " part" : " parts") + "  ·  " + ab.book.length : ""
                color: theme.dim
                font.pixelSize: 13
            }
            Row {
                spacing: 22
                topPadding: 6
                LinkText {
                    // where you are in it, here or on your phone
                    readonly property var spot: ab.rev >= 0 && ab.parts.length > 0 ? library.bookPosition(ab.parts[0].infoKey) : ({})
                    text: spot.ms > 5000 ? "resume" + (ab.parts.length > 1 ? " part " + spot.part : "") + " at " + root.timeText(spot.ms) : "play"
                    color: theme.accent
                    font.pixelSize: 17
                    onClicked: root.playBook(ab.book)
                }
                LinkText {
                    text: "edit info"
                    font.pixelSize: 13
                    anchors.bottom: parent.bottom
                    onClicked: root.editBook(ab.book)
                }
                LinkText {
                    text: "find cover"
                    font.pixelSize: 13
                    anchors.bottom: parent.bottom
                    onClicked: root.findBookCover(ab.book)
                }
            }
        }
        SongList {
            anchors { left: parent.left; right: parent.right; top: cover.bottom; topMargin: 20; bottom: parent.bottom }
            entries: ab.parts
            header: "PART"
            showArtist: false
            showAlbum: false
            showRating: false
            emptyText: "no parts"
            onActivated: (i) => root.playList(ab.parts, i)
            onContextMenu: (picked, x, y) => {
                var menu = root.mediaMenu(picked.map(function(p) { return Object.assign({}, p, { art: p.art || (ab.book ? ab.book.art : "") }) }), "audiobooks")
                root.showMenu(menu, x, y)
            }
            onDeletePressed: (picked) => root.confirmDeleteFiles(picked)
        }
    }
}
