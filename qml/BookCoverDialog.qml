// Find a book's cover: search Audible and Open Library, show covers, click one to use it.
// dialogData: { infoKey, title, author }  (the book as the collection groups it)
import QtQuick

Column {
    id: dlg
    readonly property var d: root.dialogData || ({})
    readonly property string infoKey: d.infoKey || ""
    readonly property string artist: d.author || ""
    readonly property string album: d.title || ""
    property var results: []
    property bool searching: false
    property string error: ""
    property string askedArtist: ""
    property string askedAlbum: ""
    width: parent ? parent.width : 640
    spacing: 14

    function runSearch() {
        askedArtist = artistField.text.trim()
        askedAlbum = albumField.text.trim()
        if (askedAlbum === "") return
        searching = true
        error = ""
        results = []
        artFinder.searchBookCovers(askedAlbum, askedArtist)
    }
    Component.onCompleted: runSearch()

    Connections {
        target: artFinder
        function onBookCoverResults(title, author, list) {
            if (author !== dlg.askedArtist || title !== dlg.askedAlbum) return
            dlg.searching = false
            dlg.results = list
            dlg.error = ""
        }
    }

    Text {
        width: parent.width
        text: "find book cover"
        color: theme.text
        font.pixelSize: 26
        font.weight: Font.Light
    }
    Row {
        spacing: 12
        EditField {
            id: artistField
            width: Math.round((dlg.width - 130) * 0.45)
            label: "author"
            text: dlg.artist === "Unknown Author" ? "" : dlg.artist
            onSubmitted: dlg.runSearch()
        }
        EditField {
            id: albumField
            width: Math.round((dlg.width - 130) * 0.55)
            label: "title"
            text: dlg.album
            onSubmitted: dlg.runSearch()
        }
        DialogButton {
            anchors.bottom: parent.bottom
            text: "search"
            onClicked: dlg.runSearch()
        }
    }

    Text {
        width: parent.width
        wrapMode: Text.WordWrap
        visible: text !== ""
        text: dlg.searching ? "searching Audible and Open Library..."
            : dlg.results.length === 0 ? "No covers found. Try a shorter title, fix the author, or pick an image file."
            : "Click the right cover to use it. It replaces the book's own cover in Botched Sync (your files aren't changed)."
        color: dlg.error !== "" ? theme.accent : theme.dim
        font.pixelSize: 13
    }

    GridView {
        id: grid
        width: parent.width
        height: dlg.results.length > 0 ? Math.min(3, Math.ceil(dlg.results.length / Math.max(1, Math.floor(width / cellWidth)))) * cellHeight : 0
        visible: dlg.results.length > 0
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        cellWidth: 140
        cellHeight: 184
        model: dlg.results
        delegate: Item {
            id: cell
            required property var modelData
            width: grid.cellWidth
            height: grid.cellHeight
            AlbumArt {
                id: cover
                width: 124
                height: 124
                source: cell.modelData.thumb
                title: "no cover in any edition"
                selected: area.containsMouse && cell.modelData.hasCover
                opacity: cell.modelData.hasCover ? 1 : 0.5
            }
            Text {
                anchors { top: cover.bottom; topMargin: 5 }
                width: 124
                elide: Text.ElideRight
                text: cell.modelData.title
                color: area.containsMouse ? theme.accent : theme.text
                font.pixelSize: 12
            }
            Text {
                anchors { top: cover.bottom; topMargin: 21 }
                width: 124
                elide: Text.ElideRight
                text: cell.modelData.source + (cell.modelData.year ? "  ·  " + cell.modelData.year : "")
                color: theme.dim
                font.pixelSize: 11
            }
            MouseArea {
                id: area
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: cell.modelData.hasCover ? Qt.PointingHandCursor : Qt.ArrowCursor
                onClicked: {
                    if (!cell.modelData.hasCover) return
                    const k = dlg.infoKey, c = cell.modelData.cover
                    root.closeDialog()
                    artFinder.applyBookCover(k, c)
                }
            }
        }
    }

    Row {
        anchors.right: parent.right
        spacing: 10
        DialogButton {
            text: "choose an image file..."
            // The file picker lives in the main window: one inside this dialog went away with
            // the dialog while it was still open, and that crashed the app.
            onClicked: {
                const k = dlg.infoKey
                root.closeDialog()
                Qt.callLater(function() { root.chooseBookCoverFile(k) })
            }
        }
        DialogButton { text: "cancel"; onClicked: root.closeDialog() }
    }
}
