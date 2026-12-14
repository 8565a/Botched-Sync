// A plain list of names (artists, genres, shows) with an optional "all" row.
import QtQuick

Item {
    id: names
    property string label: ""
    property var entries: []
    property string current: ""
    property string allText: ""
    signal picked(string name)
    signal contextMenu(string name, real x, real y)
    // Picking several: Ctrl-click adds or removes one, Shift-click takes the
    // range from the last one clicked. Right-click on them: contextMenuMany.
    property var multi: ({})             // name -> true
    property int anchorIndex: -1
    signal contextMenuMany(var names, real x, real y)
    function selectedNames() { return Array.prototype.slice.call(entries).filter(function(n) { return names.multi[n] === true }) }
    function clickRow(i, value, modifiers) {
        if (value === "" || !(modifiers & (Qt.ControlModifier | Qt.ShiftModifier))) {
            multi = ({})
            anchorIndex = i
            picked(value)
            return
        }
        var m = {}
        if (modifiers & Qt.ShiftModifier) {
            var from = anchorIndex
            if (from < 0) from = shown.indexOf(current)
            if (from < 0) from = i
            var a = Math.min(from, i), b = Math.max(from, i)
            for (var k = a; k <= b; k++) {
                const v = (allText !== "" && k === 0) ? "" : String(shown[k])
                if (v !== "") m[v] = true
            }
        } else {
            m = Object.assign({}, multi)
            if (Object.keys(m).length === 0 && current !== "") m[current] = true
            if (m[value]) delete m[value]; else m[value] = true
            anchorIndex = i
        }
        multi = m
    }

    readonly property var rows: allText !== ""
        ? [allText].concat(Array.prototype.slice.call(entries))
        : Array.prototype.slice.call(entries)

    // Keep the scroll position when the same list is refreshed.
    property var shown: []
    property string firstKey: ""
    Component.onCompleted: { shown = rows; firstKey = rows.length ? String(rows[0]) + "\u001f" + rows.length : "" }
    onRowsChanged: {
        const k = rows.length ? String(rows[0]) + "\u001f" + rows.length : ""
        const keep = k !== "" && k === firstKey
        const y = list.contentY
        firstKey = k
        shown = rows
        if (keep) {
            list.forceLayout()
            list.contentY = Math.max(0, Math.min(y, list.contentHeight - list.height))
        }
    }

    ColumnHeader {
        id: hdr
        width: parent.width
        text: names.label
    }
    ListView {
        id: list
        anchors { top: hdr.bottom; topMargin: 6; left: parent.left; right: parent.right; bottom: parent.bottom }
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        model: names.shown
        delegate: Text {
            id: row
            required property string modelData
            required property int index
            readonly property string value: (names.allText !== "" && index === 0) ? "" : modelData
            readonly property bool isCurrent: value === names.current || (value !== "" && names.multi[value] === true)

            width: list.width
            height: 26
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
            text: modelData
            font.pixelSize: 15
            color: isCurrent ? theme.accent : (ma.containsMouse ? theme.accent2 : theme.text)

            MouseArea {
                id: ma
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                onClicked: (mouse) => {
                    if (mouse.button === Qt.RightButton && row.value !== "") {
                        var p = row.mapToItem(null, mouse.x, mouse.y)
                        if (Object.keys(names.multi).length > 1 && names.multi[row.value] === true) {
                            names.contextMenuMany(names.selectedNames(), p.x, p.y)
                        } else {
                            names.multi = ({})
                            names.picked(row.value)
                            names.contextMenu(row.value, p.x, p.y)
                        }
                        return
                    }
                    names.clickRow(row.index, row.value, mouse.modifiers)
                }
            }
        }
    }
}
