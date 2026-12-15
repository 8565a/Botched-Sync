// Grid of album covers. Click selects, double-click plays.
// Keyboard: arrow keys move a highlight, Enter opens/plays the highlighted one.
import QtQuick

Item {
    id: grid
    property var albums: []
    property string selectedArtist: ""
    property string selectedAlbum: ""
    property string header: "ALBUM"
    property int tile: 132
    property string emptyText: "no albums"
    property real aspect: 1.0      // cover height / width (1.5 for posters)
    // Optional strip above the covers that scrolls away with them
    // (Jellyfin's continue watching). The column title then scrolls too.
    property Component topStrip: null
    // Take the keyboard when shown, so the arrow keys work straight away.
    property bool autoFocus: true
    // Optional: works out a cover per album as it comes into view (friends' albums).
    property var artFor: null
    function takeFocus() { view.forceActiveFocus() }
    onVisibleChanged: if (visible && autoFocus) Qt.callLater(takeFocus)
    signal picked(var album)
    signal activated(var album)
    signal contextMenu(var album, real x, real y)
    // Picking several (music tab): Ctrl-click adds or removes one, Shift-click
    // takes everything from the last one clicked. Right-click on them: contextMenuMany.
    property bool multiSelect: false
    property var multi: ({})             // "artist\u001ftitle" -> true
    property int anchorIndex: -1
    signal contextMenuMany(var albums, real x, real y)
    function keyOfItem(a) { return (a.artist || "") + "\u001f" + (a.title || "") }
    function selectedItems() { return grid.shown.filter(function(a) { return grid.multi[grid.keyOfItem(a)] === true }) }
    function pickedIndex() {
        for (var i = 0; i < grid.shown.length; i++)
            if (grid.shown[i].title === grid.selectedAlbum && grid.shown[i].artist === grid.selectedArtist) return i
        return -1
    }
    function clickCell(i, modifiers) {
        if (!multiSelect || !(modifiers & (Qt.ControlModifier | Qt.ShiftModifier))) {
            multi = ({})
            anchorIndex = i
            picked(shown[i])
            return
        }
        var m = {}
        if (modifiers & Qt.ShiftModifier) {
            var from = anchorIndex >= 0 ? anchorIndex : (pickedIndex() >= 0 ? pickedIndex() : i)
            var a = Math.min(from, i), b = Math.max(from, i)
            for (var k = a; k <= b; k++) m[keyOfItem(shown[k])] = true
        } else {
            m = Object.assign({}, multi)
            if (Object.keys(m).length === 0 && pickedIndex() >= 0) m[keyOfItem(shown[pickedIndex()])] = true
            const key = keyOfItem(shown[i])
            if (m[key]) delete m[key]; else m[key] = true
            anchorIndex = i
        }
        multi = m
    }

    // Keep the scroll position when the same list is refreshed (new cover,
    // edit...). A different list (another artist) starts at the top.
    property var shown: []
    property string firstKey: ""
    function keyOf(list) { return list && list.length ? list[0].title + "\u001f" + list[0].artist : "" }
    Component.onCompleted: {
        shown = albums
        firstKey = keyOf(albums)
        if (visible && autoFocus) Qt.callLater(takeFocus)
    }
    onAlbumsChanged: {
        const k = keyOf(albums)
        const keep = k !== "" && k === firstKey
        const y = view.contentY
        firstKey = k
        shown = albums
        if (keep) {
            view.forceLayout()
            view.contentY = Math.max(view.originY, Math.min(y, view.originY + view.contentHeight - view.height))
        }
    }

    ColumnHeader {
        id: hdr
        width: parent.width
        visible: grid.topStrip === null
        height: visible ? implicitHeight : 0
        text: grid.header
    }
    GridView {
        id: view
        anchors { top: hdr.bottom; topMargin: grid.topStrip === null ? 10 : 0; left: parent.left; right: parent.right; bottom: parent.bottom }
        header: grid.topStrip === null ? null : scrollingTop
        Component {
            id: scrollingTop
            Column {
                width: view.width
                spacing: 0
                Loader { width: view.width; sourceComponent: grid.topStrip }
                Item { width: 1; height: 18 }
                ColumnHeader { width: view.width; text: grid.header }
                Item { width: 1; height: 10 }
            }
        }
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        cellWidth: grid.tile + 18
        cellHeight: Math.round(grid.tile * grid.aspect) + 52
        model: grid.shown
        keyNavigationEnabled: true
        // Keep the highlighted cover in view; Up on the top row shows what's above (continue watching).
        onCurrentIndexChanged: if (activeFocus) positionViewAtIndex(currentIndex, GridView.Contain)
        // Keys do nothing to the grid while a video, menu or dialog is in front of it.
        readonly property bool covered: root.videoItem !== null || root.dialog !== null || root.menuItems.length > 0 || root.showSetup
        Keys.priority: Keys.BeforeItem
        Keys.onPressed: (event) => {
            if (view.covered) { event.accepted = true; return }
            if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                if (view.currentIndex >= 0 && view.currentIndex < grid.shown.length)
                    grid.activated(grid.shown[view.currentIndex])
                event.accepted = true
            } else if (event.key === Qt.Key_Up && view.currentIndex < Math.max(1, Math.floor(view.width / view.cellWidth))) {
                view.positionViewAtBeginning()
                event.accepted = true
            } else if (event.key === Qt.Key_Menu && view.currentItem) {
                var p = view.currentItem.mapToItem(null, view.currentItem.width / 2, 40)
                grid.contextMenu(grid.shown[view.currentIndex], p.x, p.y)
                event.accepted = true
            }
        }
        delegate: Item {
            id: cell
            required property var modelData
            required property int index
            readonly property bool isSelected: (modelData.title === grid.selectedAlbum
                                                && modelData.artist === grid.selectedArtist)
                                               || (view.activeFocus && index === view.currentIndex)
                                               || grid.multi[grid.keyOfItem(modelData)] === true
            width: view.cellWidth
            height: view.cellHeight

            AlbumArt {
                id: cover
                width: grid.tile
                height: Math.round(grid.tile * grid.aspect)
                source: grid.artFor ? grid.artFor(cell.modelData) : (cell.modelData.art || "")
                title: cell.modelData.title
                selected: cell.isSelected
            }
            // Watch progress (Jellyfin and videos): a bar while partway, a check once watched.
            Rectangle {
                anchors { left: cover.left; right: cover.right; bottom: cover.bottom }
                visible: !cell.modelData.played && (cell.modelData.progress || 0) > 0.01
                height: 4
                color: "#99000000"
                Rectangle {
                    height: parent.height
                    width: parent.width * (cell.modelData.progress || 0)
                    color: theme.accent
                }
            }
            Rectangle {
                anchors { right: cover.right; top: cover.top; margins: 6 }
                visible: cell.modelData.played === true
                width: 24; height: 24; radius: 12
                color: theme.accent
                Text { anchors.centerIn: parent; text: "\u2713"; color: "#FFFFFF"; font.pixelSize: 14; font.bold: true }
            }
            Text {
                anchors { top: cover.bottom; topMargin: 6 }
                width: grid.tile
                text: cell.modelData.title
                elide: Text.ElideRight
                color: cell.isSelected ? theme.accent : theme.text
                font.pixelSize: 13
            }
            Text {
                anchors { top: cover.bottom; topMargin: 24 }
                width: grid.tile
                text: cell.modelData.artist
                elide: Text.ElideRight
                color: theme.dim
                font.pixelSize: 12
            }
            MouseArea {
                anchors.fill: parent
                cursorShape: Qt.PointingHandCursor
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                onClicked: (mouse) => {
                    view.currentIndex = cell.index
                    view.forceActiveFocus()
                    if (mouse.button === Qt.RightButton) {
                        var p = cell.mapToItem(null, mouse.x, mouse.y)
                        if (Object.keys(grid.multi).length > 1 && grid.multi[grid.keyOfItem(cell.modelData)] === true) {
                            grid.contextMenuMany(grid.selectedItems(), p.x, p.y)
                        } else {
                            grid.multi = ({})
                            grid.contextMenu(cell.modelData, p.x, p.y)
                        }
                    } else {
                        grid.clickCell(cell.index, mouse.modifiers)
                    }
                }
                onDoubleClicked: (mouse) => {
                    if (mouse.button === Qt.LeftButton)
                        grid.activated(cell.modelData)
                }
            }
        }
    }
    Text {
        anchors.centerIn: view
        visible: grid.albums.length === 0
        text: grid.emptyText
        width: Math.min(view.width, 480)
        wrapMode: Text.WordWrap
        horizontalAlignment: Text.AlignHCenter
        color: theme.dim
        font.pixelSize: 15
    }
}
