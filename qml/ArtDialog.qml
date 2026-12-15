// Find album art: search MusicBrainz, show covers, click one to use it.
// dialogData: { artist, album }  (the album as the collection groups it)
import QtQuick

Column {
    id: dlg
    readonly property var d: root.dialogData || ({})
    readonly property string artist: d.artist || ""
    readonly property string album: d.album || ""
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
        artFinder.search(askedArtist, askedAlbum)
    }
    Component.onCompleted: runSearch()

    Connections {
        target: artFinder
        function onResults(artist, album, list, err) {
            if (artist !== dlg.askedArtist || album !== dlg.askedAlbum) return
            dlg.searching = false
            dlg.results = list
            dlg.error = err
        }
    }

    Text {
        width: parent.width
        text: "find album art"
        color: theme.text
        font.pixelSize: 26
        font.weight: Font.Light
    }
    Row {
        spacing: 12
        EditField {
            id: artistField
            width: Math.round((dlg.width - 130) * 0.45)
            label: "artist"
            text: dlg.artist === "Unknown Artist" ? "" : dlg.artist
            onSubmitted: dlg.runSearch()
        }
        EditField {
            id: albumField
            width: Math.round((dlg.width - 130) * 0.55)
            label: "album"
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
        text: dlg.searching ? (artFinder.status !== "" ? artFinder.status : "searching MusicBrainz...")
            : dlg.error !== "" ? "The search didn't work: " + dlg.error
            : dlg.results.length === 0 ? "No matches. Try fixing the artist or album name above, or pick an image file."
            : "Click the right cover to use it."
        color: dlg.error !== "" ? theme.accent : theme.dim
        font.pixelSize: 13
    }

    GridView {
        id: grid
        width: parent.width
        height: dlg.results.length > 0 ? Math.min(2, Math.ceil(dlg.results.length / Math.max(1, Math.floor(width / cellWidth)))) * cellHeight : 0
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
                text: cell.modelData.artist + (cell.modelData.year ? "  ·  " + cell.modelData.year : "")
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
                    const a = dlg.artist, b = dlg.album, c = cell.modelData.cover
                    root.closeDialog()
                    artFinder.apply(a, b, c)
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
                const a = dlg.artist, b = dlg.album
                root.closeDialog()
                Qt.callLater(function() { root.chooseCoverFile(a, b) })
            }
        }
        DialogButton { text: "cancel"; onClicked: root.closeDialog() }
    }
}
