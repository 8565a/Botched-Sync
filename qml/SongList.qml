// Song (or episode/part) list with Zune-style column headers.
// Click selects, Ctrl-click adds, Shift-click selects a range, Ctrl+A selects
// all. Double-click or Enter plays. Right-click opens the menu; Delete key
// asks to delete.
import QtQuick

Item {
    id: songs
    property var entries: []
    property bool showArtist: true
    property bool showAlbum: false
    property bool showRating: true
    property string header: "SONG"
    property string artistHeader: "ARTIST"
    property string albumHeader: "ALBUM"
    property string emptyText: "no songs"

    property var selected: ({})      // index -> true
    property int anchorIndex: -1

    signal activated(int index)
    signal contextMenu(var items, real x, real y)   // selected entries, window coordinates
    signal deletePressed(var items)

    readonly property string playingPath: root.nowPlaying ? root.nowPlaying.path : ""
    // Keep scroll position and selection when the same list is refreshed
    // (rating, edit, new cover); a different list starts at the top.
    property var shown: []
    property string firstKey: ""
    function keyOf(list) { return list && list.length ? list[0].title + "\u001f" + list[0].artist + "\u001f" + list[0].album : "" }
    Component.onCompleted: { shown = entries; firstKey = keyOf(entries); loadOrder() }
    onEntriesChanged: {
        const k = keyOf(entries)
        const keep = k !== "" && k === firstKey && entries.length === shown.length
        const y = list.contentY
        firstKey = k
        shown = entries
        if (keep) {
            list.forceLayout()
            list.contentY = Math.max(0, Math.min(y, list.contentHeight - list.height))
        } else {
            selected = ({})
            anchorIndex = -1
        }
    }

    function selectedEntries() {
        var out = []
        for (var i = 0; i < entries.length; i++)
            if (selected[i]) out.push(entries[i])
        return out
    }
    function firstSelected() {
        for (var i = 0; i < entries.length; i++)
            if (selected[i]) return i
        return -1
    }
    function clickRow(i, modifiers) {
        var s = {}
        if (modifiers & Qt.ControlModifier) {
            s = Object.assign({}, selected)
            if (s[i]) delete s[i]
            else s[i] = true
            anchorIndex = i
        } else if ((modifiers & Qt.ShiftModifier) && anchorIndex >= 0) {
            var a = Math.min(anchorIndex, i), b = Math.max(anchorIndex, i)
            for (var k = a; k <= b; k++) s[k] = true
        } else {
            s[i] = true
            anchorIndex = i
        }
        selected = s
    }
    function selectAll() {
        var s = {}
        for (var i = 0; i < entries.length; i++) s[i] = true
        selected = s
    }

    // Optional columns you can move around (drag a header, or right-click it):
    // [{ key, label, share (of the free width) | px, align: "right" }]. key is the
    // entry field shown; "title" is the bright one and its header gets the count.
    // columnsKey: where the order is kept between runs.
    property var columns: []
    property string columnsKey: ""
    readonly property bool custom: columns.length > 0
    property var order: []
    readonly property var orderedColumns: {
        var byKey = {}, out = []
        for (var i = 0; i < columns.length; i++) byKey[columns[i].key] = columns[i]
        for (var j = 0; j < order.length; j++)
            if (byKey[order[j]]) { out.push(byKey[order[j]]); delete byKey[order[j]] }
        for (var k = 0; k < columns.length; k++)
            if (byKey[columns[k].key]) out.push(columns[k])
        return out
    }
    function loadOrder() {
        const saved = columnsKey !== "" ? library.setting("columns/" + columnsKey, "") : ""
        order = saved ? String(saved).split(",") : []
    }
    onColumnsKeyChanged: loadOrder()
    function moveColumn(from, to) {
        var keys = orderedColumns.map(function(c) { return c.key })
        if (from < 0 || to < 0 || from >= keys.length || to >= keys.length || from === to) return
        const k = keys.splice(from, 1)[0]
        keys.splice(to, 0, k)
        order = keys
        if (columnsKey !== "") library.setSetting("columns/" + columnsKey, keys.join(","))
    }
    function resetColumns() {
        order = []
        if (columnsKey !== "") library.setSetting("columns/" + columnsKey, "")
    }
    readonly property real fixedW: {
        var t = 0
        for (var i = 0; i < columns.length; i++) if (columns[i].px) t += columns[i].px
        return t
    }
    readonly property real shareTotal: {
        var t = 0
        for (var i = 0; i < columns.length; i++) if (!columns[i].px) t += (columns[i].share || 1)
        return t || 1
    }
    function colWidth(c) {
        return c.px ? c.px : Math.max(0, width - fixedW - 8) * (c.share || 1) / shareTotal
    }
    function columnAt(x) {   // header position -> column index
        var left = 0
        for (var i = 0; i < orderedColumns.length; i++) {
            left += colWidth(orderedColumns[i])
            if (x < left) return i
        }
        return orderedColumns.length - 1
    }
    property int dragFrom: -1
    property int dropAt: -1

    readonly property real lengthW: 58
    readonly property real ratingW: showRating ? 28 : 0
    readonly property real restW: Math.max(0, width - lengthW - ratingW - 8)
    readonly property real titleW: showArtist && showAlbum ? restW * 0.44
                                 : (showArtist || showAlbum) ? restW * 0.6 : restW
    readonly property real artistW: !showArtist ? 0 : (showAlbum ? restW * 0.28 : restW * 0.4)
    readonly property real albumW: !showAlbum ? 0 : (showArtist ? restW * 0.28 : restW * 0.4)

    Row {
        id: hdr
        width: parent.width
        ColumnHeader {
            width: songs.titleW
            visible: !songs.custom
            text: songs.header + (songs.entries.length > 0 ? "   " + songs.entries.length : "")
        }
        ColumnHeader { width: songs.artistW; visible: songs.showArtist && !songs.custom; text: songs.artistHeader }
        ColumnHeader { width: songs.albumW; visible: songs.showAlbum && !songs.custom; text: songs.albumHeader }
        Item { width: songs.ratingW; height: 1; visible: songs.showRating && !songs.custom }
        ColumnHeader { width: songs.lengthW; visible: !songs.custom; text: "LENGTH"; horizontalAlignment: Text.AlignRight }

        Repeater {
            model: songs.custom ? songs.orderedColumns : []
            delegate: ColumnHeader {
                id: colHead
                required property var modelData
                required property int index
                width: songs.colWidth(modelData)
                leftPadding: index === 0 ? 4 : 0
                rightPadding: modelData.align === "right" ? 4 : 8
                text: modelData.label + (modelData.key === "title" && songs.entries.length > 0 ? "   " + songs.entries.length : "")
                horizontalAlignment: modelData.align === "right" ? Text.AlignRight : Text.AlignLeft
                opacity: songs.dragFrom === index ? 0.4 : 1
                Rectangle {   // where it'll land
                    visible: songs.dragFrom >= 0 && songs.dropAt === colHead.index && songs.dropAt !== songs.dragFrom
                    width: 2
                    height: parent.height + 4
                    y: -2
                    x: songs.dropAt > songs.dragFrom ? parent.width - 2 : 0
                    color: theme.accent
                }
                MouseArea {
                    anchors.fill: parent
                    anchors.margins: -4
                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                    cursorShape: songs.dragFrom >= 0 ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                    onPressed: (mouse) => {
                        if (mouse.button === Qt.LeftButton) { songs.dragFrom = colHead.index; songs.dropAt = colHead.index }
                    }
                    onPositionChanged: (mouse) => {
                        if (songs.dragFrom >= 0) songs.dropAt = songs.columnAt(mapToItem(hdr, mouse.x, 0).x)
                    }
                    onReleased: {
                        if (songs.dragFrom >= 0 && songs.dropAt >= 0) songs.moveColumn(songs.dragFrom, songs.dropAt)
                        songs.dragFrom = -1
                        songs.dropAt = -1
                    }
                    onCanceled: { songs.dragFrom = -1; songs.dropAt = -1 }
                    onClicked: (mouse) => {
                        if (mouse.button !== Qt.RightButton) return
                        const i = colHead.index
                        var p = mapToItem(null, mouse.x, mouse.y)
                        root.showMenu([
                            { text: "Move left", enabled: i > 0, action: function() { songs.moveColumn(i, i - 1) } },
                            { text: "Move right", enabled: i < songs.orderedColumns.length - 1, action: function() { songs.moveColumn(i, i + 1) } },
                            { separator: true },
                            { text: "Reset columns", enabled: songs.order.length > 0, action: function() { songs.resetColumns() } }
                        ], p.x, p.y)
                    }
                }
            }
        }
    }

    ListView {
        id: list
        anchors { top: hdr.bottom; topMargin: 6; left: parent.left; right: parent.right; bottom: parent.bottom }
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        model: songs.shown
        keyNavigationEnabled: false

        Keys.onPressed: (event) => {
            if (event.key === Qt.Key_Delete) {
                var items = songs.selectedEntries()
                if (items.length) songs.deletePressed(items)
                event.accepted = true
            } else if (event.matches(StandardKey.SelectAll)) {
                songs.selectAll()
                event.accepted = true
            } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                var first = songs.firstSelected()
                if (first >= 0) songs.activated(first)
                event.accepted = true
            }
        }

        delegate: Rectangle {
            id: row
            required property var modelData
            required property int index
            readonly property bool isPlaying: songs.playingPath !== "" && modelData.path === songs.playingPath
            readonly property bool isSelected: songs.selected[index] === true
            readonly property color fg: isPlaying ? theme.accent : theme.text

            width: list.width
            height: 28
            color: isSelected ? theme.faint : (area.containsMouse ? theme.hover : "transparent")

            Row {
                x: 4
                anchors.verticalCenter: parent.verticalCenter
                opacity: row.modelData.deleted === true ? 0.4 : 1   // e.g. a friend's song you deleted
                Repeater {
                    model: songs.custom ? songs.orderedColumns : []
                    delegate: Text {
                        required property var modelData
                        required property int index
                        width: songs.colWidth(modelData) - (index === 0 ? 4 : 0)
                        rightPadding: modelData.align === "right" ? 4 : 8
                        text: row.modelData[modelData.key] !== undefined ? String(row.modelData[modelData.key]) : ""
                        horizontalAlignment: modelData.align === "right" ? Text.AlignRight : Text.AlignLeft
                        elide: Text.ElideRight
                        color: modelData.key === "title" ? row.fg : theme.dim
                        font.pixelSize: 14
                    }
                }
                Text {
                    width: songs.titleW - 4
                    visible: !songs.custom
                    text: row.modelData.title
                    elide: Text.ElideRight
                    color: row.fg
                    font.pixelSize: 14
                }
                Text {
                    width: songs.artistW
                    visible: songs.showArtist && !songs.custom
                    text: row.modelData.artist
                    elide: Text.ElideRight
                    color: theme.dim
                    font.pixelSize: 14
                }
                Text {
                    width: songs.albumW
                    visible: songs.showAlbum && !songs.custom
                    text: row.modelData.album
                    elide: Text.ElideRight
                    color: theme.dim
                    font.pixelSize: 14
                }
                Text {
                    width: songs.ratingW
                    visible: songs.showRating && !songs.custom
                    horizontalAlignment: Text.AlignHCenter
                    text: row.modelData.rating === 8 ? "♥" : (row.modelData.rating === 3 ? "💔" : "")
                    color: theme.accent
                    font.pixelSize: 13
                }
                Text {
                    width: songs.lengthW
                    visible: !songs.custom
                    text: row.modelData.length
                    horizontalAlignment: Text.AlignRight
                    color: theme.dim
                    font.pixelSize: 14
                }
            }
            MouseArea {
                id: area
                anchors.fill: parent
                hoverEnabled: true
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                onClicked: (mouse) => {
                    list.forceActiveFocus()
                    if (mouse.button === Qt.RightButton) {
                        if (!row.isSelected)
                            songs.clickRow(row.index, 0)
                        var p = row.mapToItem(null, mouse.x, mouse.y)
                        songs.contextMenu(songs.selectedEntries(), p.x, p.y)
                    } else {
                        songs.clickRow(row.index, mouse.modifiers)
                    }
                }
                onDoubleClicked: (mouse) => {
                    if (mouse.button === Qt.LeftButton)
                        songs.activated(row.index)
                }
            }
        }
    }
    Text {
        anchors.centerIn: list
        width: Math.min(list.width, 520)
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.WordWrap
        visible: songs.entries.length === 0
        text: songs.emptyText
        color: theme.dim
        font.pixelSize: 15
    }
}
