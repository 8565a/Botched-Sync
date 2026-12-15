// Tag fixer results: what MusicBrainz says each song's tags should be.
// Untick anything you don't want; the rest is written into the files.
// dialogData: { albums: [{ artist, album, mbArtist, mbAlbum, mbYear, fixes: [{ path, title, changes, what }] }],
//               checked, notFound, stopped }
import QtQuick

Column {
    id: dlg
    readonly property var d: root.dialogData || ({})
    readonly property var albums: d.albums || []
    property var off: ({})          // path -> true when unticked
    function toggle(path) {
        var o = Object.assign({}, off)
        if (o[path]) delete o[path]; else o[path] = true
        off = o
    }
    function toggleAlbum(a, on) {
        var o = Object.assign({}, off)
        a.fixes.forEach(function(f) { if (on) delete o[f.path]; else o[f.path] = true })
        off = o
    }
    readonly property var chosen: {
        var out = []
        albums.forEach(function(a) { a.fixes.forEach(function(f) { if (!dlg.off[f.path]) out.push({ path: f.path, changes: f.changes }) }) })
        return out
    }
    readonly property int total: albums.reduce(function(n, a) { return n + a.fixes.length }, 0)

    width: parent ? parent.width : 460
    spacing: 12

    Text {
        width: parent.width
        wrapMode: Text.WordWrap
        text: dlg.total === 0 ? "nothing to fix"
            : dlg.total + (dlg.total === 1 ? " song" : " songs") + " on " + dlg.albums.length
              + (dlg.albums.length === 1 ? " album" : " albums") + " can be fixed"
        color: theme.text
        font.pixelSize: 26
        font.weight: Font.Light
    }
    Text {
        width: parent.width
        wrapMode: Text.WordWrap
        text: (dlg.d.checked || 0) + (dlg.d.checked === 1 ? " album" : " albums") + " checked on MusicBrainz"
              + (dlg.d.notFound > 0 ? ", " + dlg.d.notFound + " not found there (left as they are)" : "")
              + (dlg.d.stopped ? ". You stopped it partway." : ".")
              + (dlg.total > 0 ? " Untick anything you don't want. The changes are written into the song files, so other music programs see them too." : "")
        color: theme.dim
        font.pixelSize: 13
        lineHeight: 1.2
    }

    ListView {
        id: list
        visible: dlg.total > 0
        width: parent.width
        height: Math.min(contentHeight, 420)
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        spacing: 14
        model: dlg.albums
        delegate: Column {
            id: al
            required property var modelData
            readonly property bool allOn: modelData.fixes.every(function(f) { return !dlg.off[f.path] })
            width: list.width
            spacing: 4
            Item {
                width: parent.width
                height: alTitle.implicitHeight
                Text {
                    id: alTitle
                    anchors { left: parent.left; right: alLink.left; rightMargin: 12 }
                    elide: Text.ElideRight
                    text: al.modelData.album + "  ·  " + al.modelData.artist
                          + (al.modelData.mbYear > 0 ? "  ·  " + al.modelData.mbYear : "")
                    color: theme.text
                    font.pixelSize: 14
                    font.bold: true
                }
                LinkText {
                    id: alLink
                    anchors.right: parent.right
                    text: al.allOn ? "untick album" : "tick album"
                    font.pixelSize: 12
                    onClicked: dlg.toggleAlbum(al.modelData, !al.allOn)
                }
            }
            Repeater {
                model: al.modelData.fixes
                delegate: Item {
                    id: fx
                    required property var modelData
                    readonly property bool on: !dlg.off[modelData.path]
                    width: al.width
                    height: Math.max(26, what.implicitHeight + 4)
                    Text {
                        id: box
                        x: 2
                        anchors.verticalCenter: parent.verticalCenter
                        text: fx.on ? "☑" : "☐"
                        color: fx.on ? theme.accent : theme.dim
                        font.pixelSize: 16
                    }
                    Text {
                        id: songName
                        anchors { left: box.right; leftMargin: 8; verticalCenter: parent.verticalCenter }
                        width: Math.min(implicitWidth, parent.width * 0.4)
                        elide: Text.ElideRight
                        text: fx.modelData.title
                        color: fx.on ? theme.text : theme.dim
                        font.pixelSize: 13
                    }
                    Text {
                        id: what
                        anchors { left: songName.right; leftMargin: 10; right: parent.right; verticalCenter: parent.verticalCenter }
                        wrapMode: Text.WordWrap
                        text: "→ " + fx.modelData.what
                        color: theme.dim
                        font.pixelSize: 12
                    }
                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: dlg.toggle(fx.modelData.path)
                    }
                }
            }
        }
    }

    Row {
        anchors.right: parent.right
        spacing: 10
        DialogButton {
            visible: dlg.chosen.length > 0
            text: "fix " + dlg.chosen.length + (dlg.chosen.length === 1 ? " song" : " songs")
            primary: true
            onClicked: {
                const work = dlg.chosen
                root.closeDialog()
                const err = library.applyTagFixes(work)
                if (err !== "") root.showMessage("some songs weren't changed", err)
            }
        }
        DialogButton {
            text: dlg.total > 0 ? "cancel" : "ok"
            onClicked: root.closeDialog()
        }
    }
}
