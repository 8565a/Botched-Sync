// Genre cleanup: genres that are the same thing spelled differently
// ("Hip-Hop", "Hip Hop", "hiphop") become one. Click a spelling to use it;
// "leave alone" skips a group. The new genre is written into the files.
// dialogData: { groups: library.genreGroups() }
import QtQuick

Column {
    id: dlg
    readonly property var d: root.dialogData || ({})
    readonly property var groups: d.groups || []
    // per group: { name: the spelling to use, skip }
    property var choices: groups.map(function(g) { return { name: g.name, skip: false } })
    onGroupsChanged: choices = groups.map(function(g) { return { name: g.name, skip: false } })
    function setChoice(i, change) {
        var c = choices.slice()
        c[i] = Object.assign({}, c[i], change)
        choices = c
    }
    readonly property var toChange: {
        var out = []
        for (var i = 0; i < groups.length; i++) {
            const c = choices[i]
            if (!c || c.skip) continue
            const from = groups[i].variants.map(function(v) { return v.name }).filter(function(n) { return n !== c.name })
            const songs = groups[i].variants.filter(function(v) { return v.name !== c.name })
                                             .reduce(function(n, v) { return n + v.songs }, 0)
            out.push({ to: c.name, from: from, songs: songs })
        }
        return out
    }
    readonly property int songsToChange: toChange.reduce(function(n, g) { return n + g.songs }, 0)

    width: parent ? parent.width : 460
    spacing: 12

    Text {
        width: parent.width
        wrapMode: Text.WordWrap
        text: dlg.groups.length === 0 ? "your genres are tidy"
            : dlg.groups.length + (dlg.groups.length === 1 ? " genre is" : " genres are") + " spelled more than one way"
        color: theme.text
        font.pixelSize: 26
        font.weight: Font.Light
    }
    Text {
        width: parent.width
        wrapMode: Text.WordWrap
        text: dlg.groups.length === 0
            ? "No genre is spelled two different ways. To rename one, right-click it under music > genres."
            : "Each line becomes one genre. The highlighted spelling is the one kept (the most used); click another to use it instead. "
              + "The change is written into the song files, so other music programs see it too."
        color: theme.dim
        font.pixelSize: 13
        lineHeight: 1.2
    }

    ListView {
        id: list
        visible: dlg.groups.length > 0
        width: parent.width
        height: Math.min(contentHeight, 400)
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        spacing: 12
        model: dlg.groups
        delegate: Item {
            id: grp
            required property var modelData
            required property int index
            readonly property var choice: dlg.choices[index] || ({ name: modelData.name, skip: false })
            width: list.width
            height: Math.max(spellings.height, skipLink.height)
            Flow {
                id: spellings
                anchors { left: parent.left; right: skipLink.left; rightMargin: 16 }
                spacing: 16
                opacity: grp.choice.skip ? 0.45 : 1
                Repeater {
                    model: grp.modelData.variants
                    delegate: Text {
                        required property var modelData
                        readonly property bool kept: modelData.name === grp.choice.name
                        text: modelData.name + "  (" + modelData.songs + ")"
                        color: kept ? theme.accent : vArea.containsMouse ? theme.text : theme.dim
                        font.pixelSize: 15
                        font.bold: kept
                        MouseArea {
                            id: vArea
                            anchors { fill: parent; margins: -4 }
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            enabled: !grp.choice.skip
                            onClicked: dlg.setChoice(grp.index, { name: parent.modelData.name })
                        }
                    }
                }
            }
            LinkText {
                id: skipLink
                anchors.right: parent.right
                text: grp.choice.skip ? "include" : "leave alone"
                font.pixelSize: 12
                onClicked: dlg.setChoice(grp.index, { skip: !grp.choice.skip })
            }
        }
    }

    Row {
        anchors.right: parent.right
        spacing: 10
        DialogButton {
            visible: dlg.songsToChange > 0
            text: "fix " + dlg.songsToChange + (dlg.songsToChange === 1 ? " song" : " songs")
            primary: true
            onClicked: {
                const work = dlg.toChange
                root.closeDialog()
                var problems = []
                for (var i = 0; i < work.length; i++) {
                    const err = library.renameGenres(work[i].from, work[i].to)
                    if (err !== "") problems.push(err)
                }
                if (problems.length > 0) root.showMessage("some songs weren't changed", problems.join("\n"))
            }
        }
        DialogButton {
            text: dlg.groups.length > 0 ? "cancel" : "ok"
            onClicked: root.closeDialog()
        }
    }
}
