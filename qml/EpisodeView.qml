// A podcast episode's page, with its Podcasting 2.0 extras when the feed has them:
// chapters (click to jump, chapter art), a transcript that follows along,
// the people on the episode, the show's support links, and the show notes.
import QtQuick

Rectangle {
    id: ev
    color: theme.bg
    property var episode: null

    readonly property var ex: episode && root.extras[episode.guid] ? root.extras[episode.guid]
                                                                    : ({ chapters: [], transcript: [], loading: false })
    readonly property bool isNow: root.isPlayingEpisode(episode)
    readonly property real pos: isNow ? player.position : -1
    readonly property var tabs: {
        var t = []
        if (!episode) return t
        if (episode.chaptersUrl) t.push("chapters")
        if (episode.transcriptUrl) t.push("transcript")
        if (episode.description) t.push("notes")
        return t
    }
    property string tab: ""
    // Lightning boosts (Podcasting 2.0 value): only when the show has set them up.
    readonly property bool canBoost: episode !== null && episode.value !== undefined && episode.value.length > 0
    property bool boostOpen: false
    property string boostResult: ""
    readonly property int boostSats: Math.max(0, parseInt(boostAmount.text) || 0)
    Connections {
        target: wallet
        function onBoostFinished(ok, message) {
            ev.boostResult = message
            if (ok) { boostMessage.text = ""; ev.boostOpen = false }
        }
    }
    onEpisodeChanged: { tab = tabs.length > 0 ? tabs[0] : ""; boostOpen = false; boostResult = "" }

    // Index of the item whose start time we've reached (list sorted by start).
    function indexAt(list, ms) {
        if (ms < 0 || !list || list.length === 0 || list[0].start < 0) return -1
        var lo = 0, hi = list.length - 1, found = -1
        while (lo <= hi) {
            var mid = (lo + hi) >> 1
            if (list[mid].start <= ms + 250) { found = mid; lo = mid + 1 } else hi = mid - 1
        }
        return found
    }
    readonly property int chapterIndex: indexAt(ex.chapters, pos)
    readonly property int lineIndex: indexAt(ex.transcript, pos)
    readonly property var chapter: chapterIndex >= 0 ? ex.chapters[chapterIndex] : null

    function fmt(ms) {
        var s = Math.floor((ms || 0) / 1000)
        var h = Math.floor(s / 3600), m = Math.floor((s % 3600) / 60), sec = s % 60
        return (h > 0 ? h + ":" + ("0" + m).slice(-2) : m) + ":" + ("0" + sec).slice(-2)
    }
    function playOrPause() {
        if (isNow) { if (player.playing) player.pause(); else player.play() }
        else root.seekEpisode(episode, 0)
    }

    // Wheel/drag stops here; clicks don't fall through to the page underneath.
    MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onWheel: (w) => w.accepted = true }

    LinkText {
        id: back
        text: "‹ back"
        font.pixelSize: 15
        onClicked: root.episodeItem = null
    }

    // ---- header ----
    AlbumArt {
        id: art
        anchors { top: back.bottom; topMargin: 14 }
        width: 150
        height: 150
        // Chapter art replaces the cover while that chapter plays.
        source: ev.chapter && ev.chapter.img ? ev.chapter.img : (ev.episode ? (ev.episode.art || "") : "")
        title: ev.episode ? ev.episode.show : ""
    }
    Column {
        id: info
        anchors { left: art.right; leftMargin: 24; right: parent.right; top: art.top }
        spacing: 6
        Text {
            width: parent.width
            wrapMode: Text.WordWrap
            maximumLineCount: 2
            elide: Text.ElideRight
            text: ev.episode ? String(ev.episode.title).toLowerCase() : ""
            color: theme.text
            font.pixelSize: 26
            font.weight: Font.Light
        }
        Text {
            width: parent.width
            elide: Text.ElideRight
            text: {
                if (!ev.episode) return ""
                var bits = [ev.episode.show]
                if (ev.episode.season > 0 && ev.episode.number > 0) bits.push("season " + ev.episode.season + " · episode " + ev.episode.number)
                else if (ev.episode.number > 0) bits.push("episode " + ev.episode.number)
                if (ev.episode.date) bits.push(ev.episode.date)
                if (ev.episode.length) bits.push(ev.episode.length)
                return bits.join("  ·  ")
            }
            color: theme.dim
            font.pixelSize: 13
        }
        Row {
            spacing: 22
            topPadding: 4
            LinkText {
                text: ev.isNow && player.playing ? "pause" : ev.isNow ? "resume" : "play"
                color: theme.accent
                font.pixelSize: 17
                onClicked: ev.playOrPause()
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                visible: ev.chapter !== null
                text: ev.chapter ? "now: " + ev.chapter.title : ""
                color: theme.dim
                font.pixelSize: 13
                elide: Text.ElideRight
                width: Math.min(implicitWidth, info.width - 140)
            }
        }
        // People on the episode (podcast:person)
        Flow {
            width: parent.width
            spacing: 14
            visible: ev.episode && ev.episode.persons && ev.episode.persons.length > 0
            Repeater {
                model: ev.episode && ev.episode.persons ? ev.episode.persons : []
                delegate: Row {
                    id: person
                    required property var modelData
                    spacing: 6
                    AlbumArt {
                        visible: person.modelData.img !== ""
                        width: 26; height: 26
                        source: person.modelData.img
                        title: ""
                    }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: person.modelData.name + "  <font color='" + theme.dim + "'>" + person.modelData.role + "</font>"
                        textFormat: Text.StyledText
                        color: personArea.containsMouse && person.modelData.href ? theme.accent : theme.text
                        font.pixelSize: 13
                        MouseArea {
                            id: personArea
                            anchors.fill: parent
                            hoverEnabled: true
                            enabled: person.modelData.href !== ""
                            cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                            onClicked: Qt.openUrlExternally(person.modelData.href)
                        }
                    }
                }
            }
        }
        // Support the show (podcast:funding)
        Flow {
            width: parent.width
            spacing: 18
            visible: ev.episode && ev.episode.funding && ev.episode.funding.length > 0
            Repeater {
                model: ev.episode && ev.episode.funding ? ev.episode.funding : []
                delegate: LinkText {
                    required property var modelData
                    text: "♥ " + String(modelData.text).toLowerCase()
                    font.pixelSize: 13
                    onClicked: Qt.openUrlExternally(modelData.url)
                }
            }
        }
        // ⚡ boost
        Row {
            visible: ev.canBoost
            spacing: 18
            LinkText {
                text: wallet.connected ? "⚡ boost" : "⚡ boost  (connect a wallet in settings)"
                color: theme.accent
                font.pixelSize: 15
                onClicked: {
                    if (!wallet.connected) { root.openSettings("podcasts"); return }
                    ev.boostOpen = !ev.boostOpen
                    if (ev.boostOpen) { boostAmount.text = String(wallet.defaultBoost); ev.boostResult = "" }
                }
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                visible: text !== ""
                text: wallet.busy ? wallet.status : ev.boostResult
                color: theme.dim
                font.pixelSize: 13
            }
        }
        Column {
            visible: ev.boostOpen && ev.canBoost
            width: parent.width
            spacing: 8
            Row {
                spacing: 16
                Repeater {
                    model: [100, 500, 1000, 5000, 10000]
                    delegate: LinkText {
                        required property int modelData
                        text: Number(modelData).toLocaleString(Qt.locale(), "f", 0)
                        font.pixelSize: 14
                        onClicked: boostAmount.text = String(modelData)
                    }
                }
            }
            Row {
                spacing: 14
                EditField {
                    id: boostAmount
                    width: 130
                    label: "sats"
                }
                EditField {
                    id: boostMessage
                    width: Math.min(420, info.width - 160)
                    label: "message (optional)"
                    onSubmitted: sendBoost.send()
                }
            }
            Text {
                width: parent.width
                wrapMode: Text.WordWrap
                text: {
                    var parts = wallet.previewSplit(ev.episode ? ev.episode.value : [], ev.boostSats)
                    return parts.length === 0 ? "" : "goes to: " + parts.map(function(p) {
                        return p.name + " " + Number(p.sats).toLocaleString(Qt.locale(), "f", 0)
                    }).join("  ·  ")
                }
                color: theme.dim
                font.pixelSize: 12
            }
            LinkText {
                id: sendBoost
                enabled: ev.boostSats > 0 && !wallet.busy
                text: "send ⚡ " + Number(ev.boostSats).toLocaleString(Qt.locale(), "f", 0) + " sats"
                color: enabled ? theme.accent : theme.dim
                font.pixelSize: 16
                function send() {
                    if (!enabled) return
                    wallet.boost(ev.episode, ev.boostSats, boostMessage.text,
                                 ev.isNow ? player.position / 1000 : -1)
                }
                onClicked: send()
            }
        }
    }

    // ---- chapters | transcript | notes ----
    Pivot {
        id: tabBar
        anchors { top: info.y + info.height > art.y + art.height ? info.bottom : art.bottom; topMargin: 20 }
        visible: ev.tabs.length > 0
        items: ev.tabs
        current: ev.tab
        size: 18
        weight: Font.Normal
        onPicked: (name) => ev.tab = name
    }
    Item {
        id: body
        anchors { left: parent.left; right: parent.right; top: tabBar.bottom; topMargin: 10; bottom: parent.bottom }

        Text {
            anchors.centerIn: parent
            visible: ev.tabs.length === 0
            text: "this episode has no chapters, transcript or notes"
            color: theme.dim
            font.pixelSize: 15
        }

        // chapters
        ListView {
            id: chapterList
            anchors.fill: parent
            visible: ev.tab === "chapters"
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            model: ev.ex.chapters
            delegate: Rectangle {
                id: ch
                required property var modelData
                required property int index
                width: chapterList.width
                height: 46
                color: chArea.containsMouse ? theme.hover : "transparent"
                readonly property bool current: ch.index === ev.chapterIndex
                Text {
                    id: chTime
                    x: 8
                    width: 64
                    anchors.verticalCenter: parent.verticalCenter
                    text: ev.fmt(ch.modelData.start)
                    color: ch.current ? theme.accent : theme.dim
                    font.pixelSize: 13
                }
                AlbumArt {
                    id: chImg
                    anchors { left: chTime.right; verticalCenter: parent.verticalCenter }
                    visible: ch.modelData.img !== ""
                    width: visible ? 36 : 0
                    height: 36
                    source: ch.modelData.img
                    title: ""
                }
                Text {
                    anchors { left: chImg.right; leftMargin: chImg.visible ? 12 : 0; right: chLink.left; rightMargin: 12; verticalCenter: parent.verticalCenter }
                    elide: Text.ElideRight
                    text: ch.modelData.title
                    color: ch.current ? theme.accent : theme.text
                    font.pixelSize: 15
                }
                MouseArea {
                    id: chArea
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.seekEpisode(ev.episode, ch.modelData.start)
                }
                LinkText {   // chapter link (after the MouseArea so it gets its own clicks)
                    id: chLink
                    anchors { right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter }
                    visible: ch.modelData.url !== ""
                    text: "link ↗"
                    font.pixelSize: 13
                    onClicked: Qt.openUrlExternally(ch.modelData.url)
                }
            }
            Text {
                anchors.centerIn: parent
                visible: chapterList.count === 0
                text: ev.ex.loading ? "loading chapters..." : "the chapters didn't load"
                color: theme.dim
                font.pixelSize: 15
            }
        }

        // transcript, following along while the episode plays
        ListView {
            id: lines
            anchors.fill: parent
            visible: ev.tab === "transcript"
            clip: true
            spacing: 8
            boundsBehavior: Flickable.StopAtBounds
            model: ev.ex.transcript
            // Follow the voice unless you've just scrolled yourself.
            Timer { id: handsOff; interval: 6000 }
            onMovementStarted: handsOff.restart()
            Connections {
                target: ev
                function onLineIndexChanged() {
                    if (lines.visible && ev.lineIndex >= 0 && !handsOff.running && !lines.moving)
                        lines.positionViewAtIndex(ev.lineIndex, ListView.Center)
                }
            }
            delegate: Item {
                id: ln
                required property var modelData
                required property int index
                width: lines.width
                height: lnCol.height
                readonly property bool current: ln.index === ev.lineIndex
                readonly property bool newSpeaker: ln.modelData.speaker !== ""
                    && (ln.index === 0 || ev.ex.transcript[ln.index - 1].speaker !== ln.modelData.speaker)
                Column {
                    id: lnCol
                    width: parent.width - 24
                    x: 8
                    spacing: 2
                    Text {
                        visible: ln.newSpeaker
                        text: String(ln.modelData.speaker).toLowerCase()
                        color: theme.dim
                        font.pixelSize: 12
                        font.weight: Font.DemiBold
                        topPadding: 6
                    }
                    Text {
                        width: parent.width
                        wrapMode: Text.WordWrap
                        text: ln.modelData.text
                        color: ln.current ? theme.accent : lnArea.containsMouse && ln.modelData.start >= 0 ? theme.text : (ev.isNow && ev.lineIndex >= 0 && ln.index < ev.lineIndex ? theme.dim : theme.text)
                        font.pixelSize: 16
                        lineHeight: 1.15
                    }
                }
                MouseArea {
                    id: lnArea
                    anchors.fill: parent
                    hoverEnabled: true
                    enabled: ln.modelData.start >= 0
                    cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                    onClicked: { handsOff.stop(); root.seekEpisode(ev.episode, ln.modelData.start) }
                }
            }
            Text {
                anchors.centerIn: parent
                visible: lines.count === 0
                text: ev.ex.loading ? "loading the transcript..." : "the transcript didn't load"
                color: theme.dim
                font.pixelSize: 15
            }
        }

        // show notes
        Flickable {
            id: notes
            anchors.fill: parent
            visible: ev.tab === "notes"
            clip: true
            contentHeight: notesText.height + 20
            boundsBehavior: Flickable.StopAtBounds
            Text {
                id: notesText
                width: Math.min(notes.width - 16, 760)
                wrapMode: Text.WordWrap
                textFormat: Text.StyledText
                text: ev.episode ? (ev.episode.description || "") : ""
                color: theme.text
                linkColor: theme.accent
                font.pixelSize: 15
                lineHeight: 1.2
                onLinkActivated: (link) => Qt.openUrlExternally(link)
                MouseArea {
                    anchors.fill: parent
                    acceptedButtons: Qt.NoButton
                    cursorShape: parent.hoveredLink ? Qt.PointingHandCursor : Qt.ArrowCursor
                }
            }
        }
    }
}
