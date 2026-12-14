// Edit song info. dialogData: { paths, tags } where tags comes from library.tagsFor().
// With several songs selected, fields that differ show "multiple values" and
// are only changed if you type something.
import QtQuick

Column {
    id: dlg
    readonly property var d: root.dialogData || ({})
    readonly property var tags: d.tags || ({})
    readonly property var mixed: tags.mixed || ({})
    readonly property bool single: (tags.count || 0) === 1
    property string error: ""
    width: parent ? parent.width : 520
    spacing: 14

    function save() {
        var changes = {}
        var fields = [titleField, artistField, albumArtistField, albumField, genreField,
                      yearField, trackField, discField]
        for (var i = 0; i < fields.length; i++) {
            var f = fields[i]
            if (!f.visible) continue
            var original = dlg.tags[f.key] || ""
            var value = f.text.trim()
            if (dlg.mixed[f.key] && value === "") continue   // left as "multiple values"
            if (value !== original) changes[f.key] = value
        }
        var err = library.editTags(dlg.d.paths, changes)
        if (err !== "") {
            dlg.error = err
            return
        }
        root.closeDialog()
    }

    Text {
        width: parent.width
        text: dlg.single ? "edit song info" : "edit info for " + (dlg.tags.count || 0) + " songs"
        color: theme.text
        font.pixelSize: 26
        font.weight: Font.Light
    }

    function hint(key) { return dlg.mixed[key] ? "multiple values" : "" }

    EditField {
        id: titleField; key: "title"; label: "title"; visible: dlg.single
        width: dlg.width; text: dlg.tags.title || ""; placeholder: dlg.hint("title")
        onSubmitted: dlg.save()
    }
    EditField {
        id: artistField; key: "artist"; label: "contributing artist"
        width: dlg.width; text: dlg.tags.artist || ""; placeholder: dlg.hint("artist")
        onSubmitted: dlg.save()
    }
    EditField {
        id: albumArtistField; key: "albumArtist"; label: "album artist"
        width: dlg.width; text: dlg.tags.albumArtist || ""; placeholder: dlg.hint("albumArtist")
        onSubmitted: dlg.save()
    }
    EditField {
        id: albumField; key: "album"; label: "album"
        width: dlg.width; text: dlg.tags.album || ""; placeholder: dlg.hint("album")
        onSubmitted: dlg.save()
    }
    EditField {
        id: genreField; key: "genre"; label: "genre"
        width: dlg.width; text: dlg.tags.genre || ""; placeholder: dlg.hint("genre")
        onSubmitted: dlg.save()
    }
    Row {
        spacing: 14
        EditField {
            id: yearField; key: "year"; label: "year"; width: 120
            text: dlg.tags.year || ""; placeholder: dlg.hint("year")
            onSubmitted: dlg.save()
        }
        EditField {
            id: trackField; key: "trackNo"; label: "track"; width: 90; visible: dlg.single
            text: dlg.tags.trackNo || ""; placeholder: dlg.hint("trackNo")
            onSubmitted: dlg.save()
        }
        EditField {
            id: discField; key: "disc"; label: "disc"; width: 90
            text: dlg.tags.disc || ""; placeholder: dlg.hint("disc")
            onSubmitted: dlg.save()
        }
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
