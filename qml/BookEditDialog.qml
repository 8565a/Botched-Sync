// Clean up an audiobook's info: written into all of its files (title = album tag,
// author = album artist and artist, narrator = composer). Optionally numbers the parts
// in the order they're listed. dialogData: { key, tags } where tags comes from library.bookTags().
import QtQuick

Column {
    id: dlg
    readonly property var d: root.dialogData || ({})
    readonly property var tags: d.tags || ({})
    property string error: ""
    property bool numberParts: false
    readonly property string shownSeries: dlg.tags.series || d.series || ""
    readonly property string shownPart: dlg.tags.series ? (dlg.tags.seriesPart || "")
                                       : (d.series && d.seriesIndex > 0 ? String(d.seriesIndex) : "")
    width: parent ? parent.width : 520
    spacing: 14

    function save() {
        var changes = {}
        var fields = [titleField, authorField, narratorField, yearField, genreField]
        for (var i = 0; i < fields.length; i++) {
            var f = fields[i]
            var value = f.text.trim()
            if (value !== (dlg.tags[f.key] || "")) changes[f.key] = value
        }
        // series: what the files say, else what the app shows now (from the folders or a lookup)
        if (seriesField.text.trim() !== dlg.shownSeries) changes.series = seriesField.text.trim()
        if (partField.text.trim() !== dlg.shownPart) changes.seriesPart = partField.text.trim()
        if (dlg.numberParts) changes.numberParts = true
        var err = library.editBook(dlg.d.key, changes)
        if (err !== "") {
            dlg.error = err
            return
        }
        root.closeDialog()
    }

    Text {
        width: parent.width
        text: "edit book info"
        color: theme.text
        font.pixelSize: 26
        font.weight: Font.Light
    }
    Text {
        width: parent.width
        wrapMode: Text.WordWrap
        text: "Saved into " + ((dlg.tags.parts || 1) === 1 ? "the book's file" : "all " + dlg.tags.parts + " of the book's files")
              + ". Files with the same title (album) and author are one book, so this is also how to join or split books."
        color: theme.dim
        font.pixelSize: 13
    }
    EditField {
        id: titleField; key: "title"; label: "title"
        width: dlg.width; text: dlg.tags.title || ""
        onSubmitted: dlg.save()
    }
    EditField {
        id: authorField; key: "author"; label: "author"
        width: dlg.width; text: dlg.tags.author || ""
        onSubmitted: dlg.save()
    }
    EditField {
        id: narratorField; key: "narrator"; label: "narrator"
        width: dlg.width; text: dlg.tags.narrator || ""
        onSubmitted: dlg.save()
    }
    Row {
        spacing: 14
        EditField {
            id: yearField; key: "year"; label: "year"; width: 120
            text: dlg.tags.year || ""
            onSubmitted: dlg.save()
        }
        EditField {
            id: genreField; key: "genre"; label: "genre"; width: dlg.width - 134
            text: dlg.tags.genre || ""
            onSubmitted: dlg.save()
        }
    }
    Row {
        spacing: 14
        EditField {
            id: seriesField; key: "series"; label: "series"; width: dlg.width - 134
            text: dlg.shownSeries
            onSubmitted: dlg.save()
        }
        EditField {
            id: partField; key: "seriesPart"; label: "book #"; width: 120
            text: dlg.shownPart
            onSubmitted: dlg.save()
        }
    }
    LinkText {
        visible: (dlg.tags.parts || 1) > 1
        text: (dlg.numberParts ? "☑" : "☐") + "  number the parts 1 to " + (dlg.tags.parts || 0) + " in the order they're listed"
        font.pixelSize: 14
        onClicked: dlg.numberParts = !dlg.numberParts
    }

    Text {
        width: parent.width
        wrapMode: Text.WordWrap
        visible: dlg.error !== ""
        text: dlg.error
        color: theme.accent
        font.pixelSize: 13
    }
    Row {
        anchors.right: parent.right
        spacing: 10
        DialogButton { text: "save"; primary: true; onClicked: dlg.save() }
        DialogButton { text: "cancel"; onClicked: root.closeDialog() }
    }
}
