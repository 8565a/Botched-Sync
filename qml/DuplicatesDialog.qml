// Duplicate songs: review, pick which copy stays, then remove the others.
// dialogData: { mode: "collection" | "zune", groups: [{ title, artist, keep, extra: [...] }] }
// collection: removed copies go to the trash; zune: they're deleted from the Zune.
import QtQuick

Column {
    id: dlg
    readonly property var d: root.dialogData || ({})
    readonly property bool zune: d.mode === "zune"
    property bool acrossAlbums: true
    property var groups: d.groups || []
    // per group: { keep: index of the copy that stays, skip: leave the group alone }
    property var choices: groups.map(function() { return { keep: 0, skip: false } })
    onGroupsChanged: choices = groups.map(function() { return { keep: 0, skip: false } })

    function copiesOf(g) { return [g.keep].concat(g.extra) }
    readonly property var toRemove: {
        var out = []
        for (var i = 0; i < groups.length; i++) {
            const c = choices[i]
            if (!c || c.skip) continue
            const all = copiesOf(groups[i])
            for (var k = 0; k < all.length; k++) if (k !== c.keep) out.push(all[k])
        }
        return out
    }
    function setChoice(i, change) {
        var c = choices.slice()
        c[i] = Object.assign({}, c[i], change)
        choices = c
    }
    function sizeText(b) {
        if (!b) return ""
        return b >= 1e6 ? (b / 1e6).toFixed(1) + " MB" : Math.round(b / 1e3) + " KB"
    }
    function details(s) {
        var bits = []
        if (s.format) bits.push(s.format)
        if (s.kbps) bits.push(s.kbps + " kbps")
        if (s.size) bits.push(sizeText(s.size))
        if (s.length) bits.push(s.length)
        return bits.join("  ·  ")
    }
    function where(s) {
        if (dlg.zune) return s.album || "(no album)"
        return (s.album || "(no album)") + "  —  " + (s.file || String(s.path || "").split("/").pop())
    }

    width: parent ? parent.width : 460
    spacing: 12

    Text {
        width: parent.width
        wrapMode: Text.WordWrap
        text: dlg.groups.length === 0 ? "no duplicate songs"
            : dlg.groups.length + (dlg.groups.length === 1 ? " song" : " songs") + " found more than once"
              + (dlg.zune ? " on your zune" : "")
        color: theme.text
        font.pixelSize: 26
        font.weight: Font.Light
    }
    Pivot {
        visible: !dlg.zune
        items: ["same album only", "any album"]
        current: dlg.acrossAlbums ? "any album" : "same album only"
        size: 15
        weight: Font.Normal
        onPicked: (name) => {
            dlg.acrossAlbums = name === "any album"
            dlg.groups = library.findDuplicates(dlg.acrossAlbums)
        }
    }
    Text {
        width: parent.width
        wrapMode: Text.WordWrap
        text: dlg.groups.length === 0
            ? (dlg.zune ? "Every song on your Zune is there once."
                        : dlg.acrossAlbums ? "No song is in your collection twice." : "No album has the same song twice. "
                          + "\"any album\" also finds a song that's on its album and on a greatest-hits or soundtrack.")
            : "Left: the copy that stays. Right: the copies that go"
              + (dlg.zune ? " (deleted from the Zune; your computer isn't touched)." : " (to your trash, so you can get them back).")
              + " Click a copy on the right to keep it instead; \"leave alone\" skips a song."
        color: theme.dim
        font.pixelSize: 13
        lineHeight: 1.2
    }

    // Column headings: what stays on the left, what goes on the right.
    Row {
        visible: dlg.groups.length > 0
        width: parent.width
        spacing: 16
        ColumnHeader { width: (parent.width - 16) / 2; text: "KEEPING" }
        ColumnHeader { width: (parent.width - 16) / 2; text: dlg.zune ? "DELETING FROM THE ZUNE" : "MOVING TO TRASH" }
    }

    ListView {
        id: list
        visible: dlg.groups.length > 0
        width: parent.width
        height: Math.min(contentHeight, 420)
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        spacing: 12
        model: dlg.groups
        delegate: Column {
            id: grp
            required property var modelData
            required property int index
            readonly property var choice: dlg.choices[index] || ({ keep: 0, skip: false })
            readonly property var copies: dlg.copiesOf(modelData)
            readonly property real colW: (list.width - 16) / 2
            width: list.width
            spacing: 4

            // song name, and "leave alone"
            Item {
                width: parent.width
                height: titleText.implicitHeight
                Text {
                    id: titleText
                    anchors { left: parent.left; right: skipLink.left; rightMargin: 12 }
                    elide: Text.ElideRight
                    text: grp.modelData.title + "  ·  " + grp.modelData.artist
                    color: grp.choice.skip ? theme.dim : theme.text
                    font.pixelSize: 14
                    font.bold: true
                }
                LinkText {
                    id: skipLink
                    anchors.right: parent.right
                    text: grp.choice.skip ? "include" : "leave alone"
                    font.pixelSize: 12
                    onClicked: dlg.setChoice(grp.index, { skip: !grp.choice.skip })
                }
            }

            Row {
                spacing: 16
                opacity: grp.choice.skip ? 0.45 : 1
                // KEEPING
                Column {
                    width: grp.colW
                    Repeater {
                        model: grp.copies
                        delegate: Column {
                            required property var modelData
                            required property int index
                            visible: grp.choice.skip ? index === 0 : index === grp.choice.keep
                            width: grp.colW
                            Text {
                                width: parent.width
                                elide: Text.ElideMiddle
                                text: dlg.where(modelData)
                                color: grp.choice.skip ? theme.text : theme.accent
                                font.pixelSize: 12
                            }
                            Text {
                                width: parent.width
                                elide: Text.ElideRight
                                visible: text !== ""
                                text: dlg.details(modelData)
                                color: theme.dim
                                font.pixelSize: 11
                            }
                        }
                    }
                }
                // REMOVING (click one to keep it instead)
                Column {
                    width: grp.colW
                    spacing: 4
                    Repeater {
                        model: grp.copies
                        delegate: Item {
                            id: goRow
                            required property var modelData
                            required property int index
                            visible: grp.choice.skip ? index !== 0 : index !== grp.choice.keep
                            width: grp.colW
                            height: visible ? goCol.implicitHeight : 0
                            Column {
                                id: goCol
                                width: parent.width
                                Text {
                                    width: parent.width
                                    elide: Text.ElideMiddle
                                    text: dlg.where(goRow.modelData)
                                    color: goArea.containsMouse && !grp.choice.skip ? theme.accent : theme.text
                                    font.pixelSize: 12
                                    font.strikeout: !grp.choice.skip
                                }
                                Text {
                                    width: parent.width
                                    elide: Text.ElideRight
                                    visible: text !== ""
                                    text: dlg.details(goRow.modelData)
                                    color: theme.dim
                                    font.pixelSize: 11
                                }
                            }
                            MouseArea {
                                id: goArea
                                anchors.fill: parent
                                enabled: !grp.choice.skip
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: dlg.setChoice(grp.index, { keep: goRow.index })
                            }
                        }
                    }
                }
            }
        }
    }

    Row {
        anchors.right: parent.right
        spacing: 10
        DialogButton {
            visible: dlg.toRemove.length > 0
            text: dlg.zune ? "delete " + dlg.toRemove.length + " from zune" : "move " + dlg.toRemove.length + " to trash"
            primary: true
            onClicked: {
                const list = dlg.toRemove
                const zune = dlg.zune
                root.closeDialog()
                if (zune) {
                    device.deleteSongs(list)
                } else {
                    const r = library.deleteFiles(root.pathsOf(list))
                    if (r.failed.length > 0)
                        root.showMessage("some files weren't moved", "These couldn't be moved to the trash: " + r.failed.join(", "))
                }
            }
        }
        DialogButton {
            text: dlg.groups.length > 0 ? "cancel" : "ok"
            onClicked: root.closeDialog()
        }
    }
}
