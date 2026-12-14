// A Smart DJ mix on quickplay: gradient tile with the mix name.
// Click plays it; right-click for more.
import QtQuick

Rectangle {
    id: tile
    property var mix: ({})
    property int hue: 0
    signal clicked()
    signal contextMenu(real x, real y)

    width: 190
    height: 110
    radius: 4
    // Each mix gets its own shade along the Botched pink-to-orange range.
    gradient: Gradient {
        orientation: Gradient.Horizontal
        GradientStop { position: 0.0; color: Qt.hsla((0.92 + tile.hue * 0.035) % 1.0, 0.85, area.containsMouse ? 0.52 : 0.46, 1) }
        GradientStop { position: 1.0; color: Qt.hsla((0.98 + tile.hue * 0.035) % 1.0, 0.85, area.containsMouse ? 0.58 : 0.52, 1) }
    }

    Text {
        anchors { left: parent.left; right: parent.right; bottom: count.top; margins: 12; bottomMargin: 2 }
        text: String(tile.mix.name || "").toLowerCase()
        wrapMode: Text.WordWrap
        maximumLineCount: 2
        elide: Text.ElideRight
        color: "#FFFFFF"
        font.pixelSize: 20
        font.weight: Font.Light
    }
    Text {
        id: count
        anchors { left: parent.left; bottom: parent.bottom; margins: 12 }
        text: (tile.mix.count || 0) + " songs"
        color: "#CCFFFFFF"   // white, slightly see-through (ARGB)
        font.pixelSize: 12
    }
    MouseArea {
        id: area
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        onClicked: (mouse) => {
            if (mouse.button === Qt.RightButton) {
                var p = tile.mapToItem(null, mouse.x, mouse.y)
                tile.contextMenu(p.x, p.y)
            } else {
                tile.clicked()
            }
        }
    }
}
