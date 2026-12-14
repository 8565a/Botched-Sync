// Podcast search results. dialogData: { term, results: [{title, author, feedUrl, image, subscribed}] }
import QtQuick

Column {
    id: dlg
    readonly property var d: root.dialogData || ({})
    readonly property var results: d.results || []
    width: parent ? parent.width : 520
    spacing: 14

    Text {
        width: parent.width
        wrapMode: Text.WordWrap
        text: "podcasts matching \"" + (dlg.d.term || "") + "\""
        color: theme.text
        font.pixelSize: 26
        font.weight: Font.Light
    }
    Text {
        width: parent.width
        wrapMode: Text.WordWrap
        visible: dlg.results.length === 0
        text: "Nothing found. Try other words, or paste the show's RSS feed address instead."
        color: theme.text
        font.pixelSize: 14
    }
    ListView {
        id: list
        width: parent.width
        height: Math.min(380, dlg.results.length * 58)
        visible: dlg.results.length > 0
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        model: dlg.results
        delegate: Rectangle {
            id: row
            required property var modelData
            width: list.width
            height: 58
            color: area.containsMouse && !modelData.subscribed ? theme.hover : "transparent"
            AlbumArt {
                id: art
                x: 4
                anchors.verticalCenter: parent.verticalCenter
                width: 46
                height: 46
                source: row.modelData.image
                title: ""
            }
            Column {
                anchors { left: art.right; leftMargin: 12; right: parent.right; rightMargin: 8; verticalCenter: parent.verticalCenter }
                Text {
                    width: parent.width
                    elide: Text.ElideRight
                    text: row.modelData.title
                    color: area.containsMouse && !row.modelData.subscribed ? theme.accent : theme.text
                    font.pixelSize: 15
                }
                Text {
                    width: parent.width
                    elide: Text.ElideRight
                    text: row.modelData.subscribed ? "subscribed" : row.modelData.author
                    color: theme.dim
                    font.pixelSize: 12
                }
            }
            MouseArea {
                id: area
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: row.modelData.subscribed ? Qt.ArrowCursor : Qt.PointingHandCursor
                onClicked: {
                    if (row.modelData.subscribed) return
                    var feed = row.modelData.feedUrl
                    root.closeDialog()
                    podcasts.subscribe(feed)
                }
            }
        }
    }
    Text {
        width: parent.width
        wrapMode: Text.WordWrap
        visible: dlg.results.length > 0
        text: "Click a show to subscribe. Its newest episode downloads right away, and new episodes download as they come out."
        color: theme.dim
        font.pixelSize: 12
    }
    DialogButton {
        anchors.right: parent.right
        text: "close"
        onClicked: root.closeDialog()
    }
}
