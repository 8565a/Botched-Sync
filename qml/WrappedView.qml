// "your year": what you listened to and watched, December 1 to November 30
// (ready on November 30). Songs from this app and the Zune, podcasts, and
// TV and movies from Jellyfin (any app on the account) and local videos.
import QtQuick

Item {
    id: wv
    readonly property int rev: playStats.revision
    property int year: playStats.currentYear()
    readonly property var years: rev >= 0 ? playStats.years() : []
    readonly property var w: rev >= 0 ? playStats.wrapped(year) : ({})
    readonly property var monthNames: ["dec", "jan", "feb", "mar", "apr", "may", "jun", "jul", "aug", "sep", "oct", "nov"]
    readonly property int maxMonth: {
        var m = 0
        const ms = w.months || []
        for (var i = 0; i < ms.length; i++) m = Math.max(m, ms[i])
        return m
    }
    readonly property bool anything: (w.plays || 0) + (w.podcastEpisodes || 0) + (w.episodes || 0) + (w.movies || 0)
                                     + (w.audiobookMinutes || 0) > 0

    Component.onCompleted: if (jellyfin.signedIn) jellyfin.fetchWatchHistory()

    function n(x) { return Number(x || 0).toLocaleString(Qt.locale(), "f", 0) }
    function hours(min) { return min >= 120 ? n(Math.round(min / 60)) + " hours" : n(min) + " minutes" }

    // A big number with a label under it.
    component Stat: Column {
        property string value: ""
        property string label: ""
        spacing: 0
        Text { text: parent.value; color: theme.text; font.pixelSize: 34; font.weight: Font.Light }
        Text { text: parent.label; color: theme.dim; font.pixelSize: 13 }
    }
    // Numbered list: [{ main, sub, right }]
    component Ranked: Column {
        id: ranked
        property string title: ""
        property var rows: []
        property int width0: 380
        width: width0
        spacing: 4
        ColumnHeader { text: ranked.title }
        Repeater {
            model: ranked.rows
            Row {
                required property var modelData
                required property int index
                spacing: 12
                Text {
                    width: 28
                    text: String(index + 1)
                    color: index === 0 ? theme.accent : theme.dim
                    font.pixelSize: index === 0 ? 26 : 18
                    font.weight: Font.Light
                    horizontalAlignment: Text.AlignRight
                }
                Column {
                    width: ranked.width0 - 40 - rightText.width
                    anchors.verticalCenter: parent.verticalCenter
                    Text { width: parent.width; elide: Text.ElideRight; text: modelData.main; color: theme.text; font.pixelSize: index === 0 ? 17 : 15 }
                    Text { width: parent.width; elide: Text.ElideRight; visible: text !== ""; text: modelData.sub || ""; color: theme.dim; font.pixelSize: 12 }
                }
                Text {
                    id: rightText
                    anchors.verticalCenter: parent.verticalCenter
                    text: modelData.right || ""
                    color: theme.dim
                    font.pixelSize: 12
                }
            }
        }
        Text { visible: ranked.rows.length === 0; text: "nothing yet"; color: theme.dim; font.pixelSize: 13 }
    }

    Flickable {
        anchors.fill: parent
        contentHeight: body.height + 40
        clip: true
        boundsBehavior: Flickable.StopAtBounds

        Column {
            id: body
            width: parent.width
            spacing: 26

            Pivot {
                items: wv.years.map(function(y) { return String(y) })
                current: String(wv.year)
                size: 40
                onPicked: (y) => wv.year = parseInt(y)
            }
            Text {
                width: parent.width
                wrapMode: Text.WordWrap
                text: (wv.w.ready ? "your " + wv.year + ", " : "your " + wv.year + " so far, ")
                      + wv.w.from + " to " + wv.w.to + (wv.w.ready ? "." : ". it's all here on november 30.")
                      + (wv.w.tracking ? "  counting since " + wv.w.tracking + "." : "")
                color: theme.dim
                font.pixelSize: 14
            }

            Text {
                visible: !wv.anything
                width: Math.min(parent.width, 620)
                wrapMode: Text.WordWrap
                text: "Nothing counted for this year yet. Songs count once they've played 30 seconds here, and every time "
                      + "your Zune connects, the plays it counted since the last time are added (the first time only "
                      + "remembers where its counts are, since older plays have no date). Podcasts you finish count too, "
                      + "audiobooks count by the time you listen (here, or parts played on the Zune), "
                      + "and so does everything you've watched on Jellyfin, in any app."
                color: theme.dim
                font.pixelSize: 14
                lineHeight: 1.25
            }

            // ---- music ----
            Column {
                visible: (wv.w.plays || 0) > 0
                spacing: 18
                width: parent.width
                Row {
                    spacing: 18
                    Text {
                        text: wv.n(wv.w.minutes)
                        color: theme.accent
                        font.pixelSize: 84
                        font.weight: Font.Light
                    }
                    Text {
                        anchors.baseline: parent.children[0].baseline
                        text: "minutes of music"
                        color: theme.text
                        font.pixelSize: 24
                        font.weight: Font.Light
                    }
                }
                Flow {
                    width: parent.width
                    spacing: 40
                    Stat { value: wv.n(wv.w.plays); label: "plays" }
                    Stat { value: wv.n(wv.w.songs); label: "different songs" }
                    Stat { value: wv.n(wv.w.artists); label: "artists" }
                    Stat { visible: !!wv.w.topMonth; value: wv.w.topMonth || ""; label: "your biggest month" }
                    Stat { visible: !!wv.w.busiestDay; value: wv.w.busiestDay || ""; label: wv.n(wv.w.busiestDayPlays) + " plays in one day" }
                }
                Text {
                    text: "on your zune: " + wv.n(wv.w.zunePlays) + " plays   ·   on this computer: " + wv.n(wv.w.computerPlays) + " plays"
                    color: theme.dim
                    font.pixelSize: 13
                }
                Flow {
                    width: parent.width
                    spacing: 40
                    Ranked {
                        title: "TOP SONGS"
                        width0: 420
                        rows: (wv.w.topSongs || []).map(function(s) {
                            return { main: s.title, sub: s.artist, right: wv.n(s.plays) + (s.plays === 1 ? " play" : " plays") } })
                    }
                    Column {
                        spacing: 28
                        Ranked {
                            title: "TOP ARTISTS"
                            rows: (wv.w.topArtists || []).map(function(a) {
                                return { main: a.name, sub: "", right: wv.hours(a.minutes) } })
                        }
                        Ranked {
                            title: "TOP ALBUMS"
                            rows: (wv.w.topAlbums || []).map(function(a) {
                                return { main: a.album, sub: a.artist, right: wv.n(a.plays) + " plays" } })
                        }
                    }
                }
                // plays by month, December first
                Column {
                    spacing: 6
                    ColumnHeader { text: "BY MONTH" }
                    Row {
                        spacing: 10
                        Repeater {
                            model: wv.w.months || []
                            Column {
                                required property var modelData
                                required property int index
                                spacing: 4
                                Item {
                                    width: 30
                                    height: 110
                                    Rectangle {
                                        anchors.bottom: parent.bottom
                                        width: parent.width
                                        height: wv.maxMonth > 0 ? Math.max(modelData > 0 ? 3 : 1, 110 * modelData / wv.maxMonth) : 1
                                        color: modelData === wv.maxMonth && modelData > 0 ? theme.accent : theme.dim
                                        opacity: modelData > 0 ? 1 : 0.3
                                    }
                                }
                                Text {
                                    width: 30
                                    horizontalAlignment: Text.AlignHCenter
                                    text: wv.monthNames[index]
                                    color: theme.dim
                                    font.pixelSize: 11
                                }
                            }
                        }
                    }
                }
            }

            // ---- podcasts ----
            Column {
                visible: (wv.w.podcastEpisodes || 0) > 0
                spacing: 14
                width: parent.width
                Row {
                    spacing: 14
                    Text { text: wv.hours(wv.w.podcastMinutes); color: theme.accent; font.pixelSize: 48; font.weight: Font.Light }
                    Text {
                        anchors.baseline: parent.children[0].baseline
                        text: "of podcasts, " + wv.n(wv.w.podcastEpisodes) + " episodes"
                        color: theme.text; font.pixelSize: 20; font.weight: Font.Light
                    }
                }
                Ranked {
                    title: "TOP PODCASTS"
                    width0: 420
                    rows: (wv.w.topPodcasts || []).map(function(p) {
                        return { main: p.name, sub: wv.n(p.episodes) + (p.episodes === 1 ? " episode" : " episodes"), right: wv.hours(p.minutes) } })
                }
            }

            // ---- audiobooks ----
            Column {
                visible: (wv.w.audiobookMinutes || 0) > 0
                spacing: 14
                width: parent.width
                Row {
                    spacing: 14
                    Text { text: wv.hours(wv.w.audiobookMinutes); color: theme.accent; font.pixelSize: 48; font.weight: Font.Light }
                    Text {
                        anchors.baseline: parent.children[0].baseline
                        text: "of audiobooks, " + wv.n(wv.w.audiobooks) + (wv.w.audiobooks === 1 ? " book" : " books")
                        color: theme.text; font.pixelSize: 20; font.weight: Font.Light
                    }
                }
                Ranked {
                    title: "TOP BOOKS"
                    width0: 420
                    rows: (wv.w.topBooks || []).map(function(b) {
                        return { main: b.name, sub: b.author || "", right: wv.hours(b.minutes) } })
                }
            }

            // ---- tv and movies ----
            Column {
                visible: (wv.w.episodes || 0) + (wv.w.movies || 0) > 0
                spacing: 14
                width: parent.width
                Row {
                    spacing: 14
                    Text { text: wv.hours(wv.w.watchMinutes); color: theme.accent; font.pixelSize: 48; font.weight: Font.Light }
                    Text {
                        anchors.baseline: parent.children[0].baseline
                        text: "of watching, " + wv.n(wv.w.episodes) + " episodes and " + wv.n(wv.w.movies) + (wv.w.movies === 1 ? " movie" : " movies")
                        color: theme.text; font.pixelSize: 20; font.weight: Font.Light
                    }
                }
                Flow {
                    width: parent.width
                    spacing: 40
                    Ranked {
                        title: "TOP SHOWS"
                        rows: (wv.w.topShows || []).map(function(s) {
                            return { main: s.name, sub: wv.n(s.episodes) + (s.episodes === 1 ? " episode" : " episodes"), right: wv.hours(s.minutes) } })
                    }
                    Ranked {
                        title: "TOP MOVIES"
                        rows: (wv.w.topMovies || []).map(function(m) {
                            return { main: m.title, sub: m.plays > 1 ? "watched " + m.plays + " times" : "", right: wv.hours(m.minutes) } })
                    }
                }
                Text {
                    visible: jellyfin.signedIn
                    text: "includes everything watched on your Jellyfin account, in any app"
                    color: theme.dim
                    font.pixelSize: 12
                }
            }
        }
    }
}
