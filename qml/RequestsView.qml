// collection > requests: albums people in the friend group are looking for.
// Same list as the @music Matrix bot's. Ask for an album here or in the
// Music Requests room; it's checked against everyone's libraries first.
// "artist <name>" asks for an artist (anything by them). +1 a request you
// want too: the most +1s go to the top (the relay keeps it sorted).
import QtQuick

Item {
    id: rv
    property string result: ""
    property bool resultGood: false

    readonly property var items: friends.requests
    readonly property var looking: items.filter(function(r) { return r.status === "open" })
    readonly property var found: items.filter(function(r) { return r.status === "found" })

    function same(a, b) { return String(a || "").trim().toLowerCase() === String(b || "").trim().toLowerCase() }
    function mine(r) { return rv.same(r.by, friends.myName) }
    function plussed(r) { return (r.plus || []).some(function(p) { return rv.same(p, friends.myName) }) }
    function nameOf(r) {
        if (r.kind === "artist") return "anything by " + r.artist
        if (r.either) return r.text || (r.artist + " - " + r.album)
        return r.album + (r.artist ? " by " + r.artist : "")
    }
    function when(sec) {
        var d = new Date(sec * 1000)
        return d.toLocaleDateString(Qt.locale(), Locale.ShortFormat)
    }
    function send() {
        if (input.text.trim() === "") return
        rv.result = "checking everyone's libraries..."
        rv.resultGood = false
        friends.addRequest(input.text)
    }
    Connections {
        target: friends
        function onRequestResult(message, collected) {
            rv.result = message
            rv.resultGood = collected
            if (message.indexOf("Added") >= 0 || collected) input.text = ""
        }
    }

    Column {
        id: top
        width: Math.min(parent.width, 760)
        spacing: 12
        Text { text: "requests"; font.pixelSize: 26; font.weight: Font.Light; color: theme.text }
        Text {
            width: parent.width
            wrapMode: Text.WordWrap
            text: !friends.enabled
                  ? "Requests need friend sync. Turn it on in settings > music > friend sync."
                  : "Ask for an album, or an artist (\"artist AC/DC\"), and it's checked against everyone's libraries. "
                    + "If nobody has it, it goes on this list, the same one the @music bot shows in the Music Requests "
                    + "room on Matrix. +1 what you want too: the most wanted go to the top."
            color: theme.dim
            font.pixelSize: 13
        }
        Row {
            spacing: 14
            visible: friends.enabled
            EditField {
                id: input
                width: 420
                label: "album (Back in Black by AC/DC), or an artist (artist AC/DC)"
                onSubmitted: rv.send()
            }
            LinkText {
                anchors.bottom: parent.bottom
                anchors.bottomMargin: 7
                text: "request"
                color: theme.accent
                font.pixelSize: 16
                onClicked: rv.send()
            }
        }
        Text {
            width: parent.width
            wrapMode: Text.WordWrap
            visible: rv.result !== ""
            text: (rv.resultGood ? "✓ " : "") + rv.result
            color: rv.resultGood ? theme.accent : theme.text
            font.pixelSize: 14
        }
    }

    ListView {
        id: list
        anchors { top: top.bottom; topMargin: 20; left: parent.left; right: parent.right; bottom: parent.bottom }
        visible: friends.enabled
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        // headings are rows of their own: { head: "LOOKING FOR" }
        model: (rv.looking.length > 0 ? [{ head: "LOOKING FOR" }].concat(rv.looking) : [])
               .concat(rv.found.length > 0 ? [{ head: "COLLECTED THIS WEEK" }].concat(rv.found) : [])
        delegate: Rectangle {
            id: row
            required property var modelData
            readonly property bool isHead: modelData.head !== undefined
            width: list.width
            height: isHead ? 34 : 62
            color: !isHead && rowArea.containsMouse ? theme.hover : "transparent"
            ColumnHeader {
                visible: row.isHead
                anchors.bottom: parent.bottom
                width: parent.width
                text: row.isHead ? row.modelData.head : ""
            }
            Text {
                id: num
                visible: !row.isHead
                x: 8
                width: 44
                anchors.verticalCenter: parent.verticalCenter
                text: "#" + row.modelData.id
                color: theme.dim
                font.pixelSize: 13
            }
            // The album's cover from MusicBrainz / the Cover Art Archive
            AlbumArt {
                id: reqCover
                visible: !row.isHead
                anchors { left: num.right; verticalCenter: parent.verticalCenter }
                width: 52
                height: 52
                source: row.isHead ? ""
                        : row.modelData.kind === "artist"
                          ? (artFinder.requestCoverRev >= 0 ? artFinder.artistPicture(row.modelData.artist, row.modelData.picture || "") : "")
                        : artFinder.requestCoverRev >= 0
                          ? artFinder.requestCover(row.modelData.artist, row.modelData.album, row.modelData.either === true) : ""
                title: row.isHead ? "" : row.modelData.kind === "artist" ? row.modelData.artist : row.modelData.album
            }
            Column {
                visible: !row.isHead
                anchors { left: reqCover.right; leftMargin: 14; right: plusLink.left; rightMargin: 16; verticalCenter: parent.verticalCenter }
                spacing: 2
                Text {
                    width: parent.width
                    elide: Text.ElideRight
                    text: rv.nameOf(row.modelData)
                    color: row.modelData.status === "found" ? theme.accent : theme.text
                    font.pixelSize: 16
                }
                Text {
                    width: parent.width
                    elide: Text.ElideRight
                    text: row.modelData.status === "found"
                          ? "in " + (row.modelData.foundIn || []).join(" and ") + "'s library  ·  asked by " + row.modelData.by
                          : "asked by " + row.modelData.by + "  ·  " + rv.when(row.modelData.at)
                            + ((row.modelData.plus || []).length > 0
                               ? "  ·  +" + row.modelData.plus.length + " " + row.modelData.plus.join(", ") : "")
                    color: theme.dim
                    font.pixelSize: 12
                }
            }
            MouseArea {
                id: rowArea
                anchors.fill: parent
                enabled: !row.isHead
                hoverEnabled: true
                acceptedButtons: Qt.RightButton
                onClicked: (mouse) => {
                    var p = row.mapToItem(null, mouse.x, mouse.y)
                    var r = row.modelData, id = r.id
                    var items = []
                    if (r.status === "open" && !rv.mine(r))
                        items.push(rv.plussed(r) ? { text: "Take back my +1", action: function() { friends.plusOne(id, false) } }
                                                 : { text: "+1 (I want this too)", action: function() { friends.plusOne(id, true) } })
                    items.push({ text: "Take off the list", action: function() { friends.closeRequest(id) } })
                    root.showMenu(items, p.x, p.y)
                }
            }
            // +1: you want it too. Shows how many already have; yours is highlighted.
            Rectangle {
                id: plusLink
                visible: !row.isHead && row.modelData.status === "open"
                anchors { right: closeLink.left; rightMargin: 18; verticalCenter: parent.verticalCenter }
                readonly property int count: row.isHead ? 0 : (row.modelData.plus || []).length
                readonly property bool own: !row.isHead && rv.mine(row.modelData)
                readonly property bool on: !row.isHead && rv.plussed(row.modelData)
                width: visible ? plusText.implicitWidth + 20 : 0
                height: 26
                radius: 13
                color: on ? theme.accent : "transparent"
                border.width: 1
                border.color: on ? theme.accent : (plusArea.containsMouse && !own ? theme.accent : theme.faint)
                opacity: own && count === 0 ? 0.5 : 1
                Text {
                    id: plusText
                    anchors.centerIn: parent
                    text: "+1" + (plusLink.count > 0 ? "  " + plusLink.count : "")
                    color: plusLink.on ? "#FFFFFF" : theme.text
                    font.pixelSize: 13
                    font.bold: plusLink.on
                }
                MouseArea {
                    id: plusArea
                    anchors.fill: parent
                    hoverEnabled: true
                    enabled: !plusLink.own   // your own request already counts
                    cursorShape: Qt.PointingHandCursor
                    onClicked: friends.plusOne(row.modelData.id, !plusLink.on)
                }
            }
            LinkText {
                id: closeLink
                visible: !row.isHead
                anchors { right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter }
                text: row.modelData.status === "found" ? "clear" : "done"
                font.pixelSize: 13
                onClicked: friends.closeRequest(row.modelData.id)
            }
        }
        Text {
            anchors.centerIn: parent
            visible: rv.items.length === 0
            text: friends.online ? "nobody is looking for anything right now" : "connecting to the friend sync server..."
            color: theme.dim
            font.pixelSize: 15
        }
    }
}
