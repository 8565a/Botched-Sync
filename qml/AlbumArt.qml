// Square album cover; shows the album title on a grey tile when there's no art.
import QtQuick

Rectangle {
    id: art
    property string source: ""
    property string title: ""
    property bool selected: false

    color: theme.faint

    Text {
        anchors { fill: parent; margins: 8 }
        visible: img.status !== Image.Ready
        text: art.title
        wrapMode: Text.WordWrap
        maximumLineCount: 4
        elide: Text.ElideRight
        verticalAlignment: Text.AlignBottom
        color: theme.dim
        font.pixelSize: 12
    }
    Image {
        id: img
        anchors.fill: parent
        source: art.source
        asynchronous: true
        cache: false   // covers can be replaced in place ("Find album art")
        fillMode: Image.PreserveAspectCrop
        sourceSize.width: 320
        sourceSize.height: 320
        visible: status === Image.Ready
    }
    Rectangle {
        anchors.fill: parent
        color: "transparent"
        border.width: art.selected ? 3 : 0
        border.color: theme.accent
    }
}
