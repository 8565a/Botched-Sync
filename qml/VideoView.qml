// Full-window video player (mpv). Controls fade out while playing and come
// back when the mouse moves. Click = pause/play, double-click = full screen.
// Keys: space pause, left/right skip 10 s, F full screen, Esc back.
// Picks up where you left off: Jellyfin keeps the spot on the server (shared
// with your other Jellyfin apps), your own videos keep it on this computer.
import QtQuick
import BotchedSync 1.0

Rectangle {
    id: vv
    color: "#000000"
    visible: root.videoItem !== null
    property bool controlsShown: true
    property var current: null        // the item playing now
    property double resumedFrom: 0    // > 0 while the "start over" offer shows

    function startPoint(item) {
        if (item.jellyfin) return item.played ? 0 : (item.positionMs || 0)
        return item.path ? library.resumeFor(item.path) : 0
    }
    // startMs: start right there (a watch party joining in partway).
    function open(item, fromStart, startMs) {
        finish()
        current = item
        const exact = startMs !== undefined && startMs !== null && startMs >= 0
        const start = exact ? startMs : fromStart ? 0 : startPoint(item)
        video.setStartAt(exact ? start : start > 60000 ? start : 0)
        resumedFrom = !exact && start > 60000 ? start : 0
        if (resumedFrom > 0) resumeOffer.restart()
        video.source = item.url
        video.play()
        jellyfin.reportStart(item, resumedFrom)
        watchParty.setItem(item)   // hosting a watch party: everyone else gets it too
        showControls()
    }
    // Save the spot of whatever is playing (before closing or moving on).
    function finish() {
        if (!current) return
        const pos = video.position, dur = video.duration
        if (current.jellyfin) jellyfin.reportStopped(current, pos)
        else if (current.path) library.saveResume(current.path, pos, dur)
        current = null
    }
    function startOver() {
        resumedFrom = 0
        seekTo(0)
        showControls()
    }
    // In a watch party your buttons go to everyone.
    function seekTo(ms) {
        if (watchParty.active) watchParty.control("seek", ms)
        else video.setPosition(ms)
    }
    function close() {
        watchParty.videoClosed()   // the host ends the party, a guest leaves it
        finish()
        video.stop()
        if (root.visibility === Window.FullScreen)
            root.toggleFullScreen()
        root.videoItem = null
    }
    function togglePlay() {
        if (watchParty.active) watchParty.control(video.playing ? "pause" : "play", video.position)
        else if (video.playing) video.pause(); else video.play()
        showControls()
    }
    function skip(seconds) {
        seekTo(Math.max(0, Math.min(video.duration, video.position + seconds * 1000)))
        showControls()
    }
    function showControls() {
        controlsShown = true
        hideTimer.restart()
    }
    function fmt(ms) {
        var s = Math.floor((ms || 0) / 1000)
        var h = Math.floor(s / 3600), m = Math.floor((s % 3600) / 60), sec = s % 60
        return (h > 0 ? h + ":" + ("0" + m).slice(-2) : m) + ":" + ("0" + sec).slice(-2)
    }

    MpvVideo {
        id: video
        anchors.fill: parent
        volume: player.volume
        muted: player.muted
        onEndOfMedia: {
            const it = vv.current
            if (it && it.jellyfin) {
                // Finished: the server marks it played, so it leaves continue watching.
                jellyfin.reportStopped(it, it.runtimeMs || video.duration)
                jellyfin.markPlayed(it.id, true)
            } else if (it && it.path) {
                library.saveResume(it.path, 0, 0)   // forget the spot
                // for "your year" (Jellyfin keeps its own history, fetched from the server)
                if (it.kind === "tv" || it.kind === "movie")
                    playStats.recordListen(it.kind, it.kind === "tv" && it.episode > 0 ? it.title + " " + it.season + "x" + it.episode : it.title,
                                           it.show || "", video.duration)
            }
            vv.current = null
            // a guest in a watch party waits for the host to put on the next one
            if ((watchParty.active && !watchParty.hosting) || !root.playNextVideo()) vv.showControls()
        }
        onPlayingChanged: vv.saveSpot()   // pausing saves the exact spot
        onFailed: (message) => root.showMessage("couldn't play this video", message)
        Component.onCompleted: watchParty.setVideo(video)
    }

    function saveSpot() {
        if (!current || video.duration <= 0) return
        if (current.jellyfin) jellyfin.reportProgress(current, video.position, !video.playing)
        else if (current.path) library.saveResume(current.path, video.position, video.duration)
    }
    Timer {   // keep the server (or this computer) up to date while watching
        interval: 10000
        repeat: true
        running: vv.current !== null && video.playing
        onTriggered: vv.saveSpot()
    }
    Timer {
        id: resumeOffer
        interval: 8000
        onTriggered: vv.resumedFrom = 0
    }

    Timer {
        id: hideTimer
        interval: 2500
        onTriggered: if (video.playing) vv.controlsShown = false
    }

    MouseArea {
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: vv.controlsShown ? Qt.ArrowCursor : Qt.BlankCursor
        onPositionChanged: vv.showControls()
        onClicked: vv.togglePlay()
        onDoubleClicked: root.toggleFullScreen()
    }

    // ---- top: back + title ----
    Rectangle {
        anchors { left: parent.left; right: parent.right; top: parent.top }
        height: 96
        opacity: vv.controlsShown ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: 250 } }
        gradient: Gradient {
            GradientStop { position: 0.0; color: "#CC000000" }
            GradientStop { position: 1.0; color: "#00000000" }
        }
        Text {
            id: back
            x: 36; y: 22
            text: "‹ back"
            color: backArea.containsMouse ? theme.accent : "#FFFFFF"
            font.pixelSize: 20
            font.weight: Font.Light
            MouseArea {
                id: backArea
                anchors { fill: parent; margins: -6 }
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: vv.close()
            }
        }
        // watch party: start one with this, or who you're watching with
        Text {
            id: partyLink
            anchors { right: parent.right; rightMargin: 36; baseline: back.baseline }
            visible: vv.current !== null && (watchParty.active || vv.current.jellyfin === true)
            text: watchParty.active
                  ? (watchParty.members.length > 1 ? "watching with " + watchParty.members.filter(function(n) { return n !== friends.myName }).join(", ")
                                                   : watchParty.hosting ? "watch party: waiting for friends" : watchParty.status)
                    + (watchParty.hosting ? "  ·  end party" : "  ·  leave")
                  : "watch with friends"
            color: partyArea.containsMouse ? theme.accent : "#FFFFFF"
            font.pixelSize: 15
            MouseArea {
                id: partyArea
                anchors { fill: parent; margins: -6 }
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: {
                    if (watchParty.active) { watchParty.leave(); return }
                    watchParty.host()
                    if (watchParty.hosting) watchParty.setItem(vv.current)
                    else root.showMessage("watch party", watchParty.status)
                }
            }
        }
        Text {
            anchors { left: back.right; leftMargin: 32; right: partyLink.visible ? partyLink.left : parent.right
                      rightMargin: partyLink.visible ? 28 : 36; baseline: back.baseline }
            elide: Text.ElideRight
            text: root.videoItem ? String(root.videoItem.title).toLowerCase() : ""
            color: "#FFFFFF"
            font.pixelSize: 28
            font.weight: Font.Light
        }
    }

    // "resumed from 12:34 · start over" for a few seconds after picking up mid-way
    Row {
        anchors { left: parent.left; leftMargin: 36; top: parent.top; topMargin: 70 }
        visible: vv.resumedFrom > 0
        spacing: 14
        Text {
            text: "resumed from " + vv.fmt(vv.resumedFrom)
            color: "#FFFFFF"
            font.pixelSize: 15
        }
        Text {
            text: "start over"
            color: overArea.containsMouse ? "#FFFFFF" : theme.accent
            font.pixelSize: 15
            MouseArea {
                id: overArea
                anchors { fill: parent; margins: -6 }
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: vv.startOver()
            }
        }
    }

    // ---- bottom: controls ----
    Rectangle {
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
        height: 120
        opacity: vv.controlsShown ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: 250 } }
        gradient: Gradient {
            GradientStop { position: 0.0; color: "#00000000" }
            GradientStop { position: 1.0; color: "#DD000000" }
        }

        Item {   // seek bar
            id: seek
            anchors { left: parent.left; right: parent.right; bottom: buttons.top; leftMargin: 36; rightMargin: 36; bottomMargin: 14 }
            height: 16
            Text {
                id: pos
                anchors { left: parent.left; verticalCenter: parent.verticalCenter }
                text: vv.fmt(video.position)
                color: "#DDDDDD"
                font.pixelSize: 12
            }
            Text {
                id: dur
                anchors { right: parent.right; verticalCenter: parent.verticalCenter }
                text: vv.fmt(video.duration)
                color: "#DDDDDD"
                font.pixelSize: 12
            }
            Rectangle {
                id: bar
                anchors { left: pos.right; right: dur.left; leftMargin: 12; rightMargin: 12; verticalCenter: parent.verticalCenter }
                height: 4
                color: "#55FFFFFF"
                Rectangle {
                    height: parent.height
                    width: video.duration > 0 ? parent.width * video.position / video.duration : 0
                    color: theme.accent
                }
                MouseArea {
                    anchors { fill: parent; topMargin: -8; bottomMargin: -8 }
                    enabled: video.duration > 0
                    cursorShape: Qt.PointingHandCursor
                    onClicked: (mouse) => {
                        vv.seekTo(video.duration * Math.max(0, Math.min(1, mouse.x / width)))
                        vv.showControls()
                    }
                }
            }
        }

        Row {
            id: buttons
            anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.bottom; bottomMargin: 18 }
            spacing: 18
            ZuneButton {
                anchors.verticalCenter: playButton.verticalCenter
                size: 34; glyph: "−10"; glyphSize: 10; fg: "#FFFFFF"
                onClicked: vv.skip(-10)
            }
            ZuneButton {
                id: playButton
                size: 46; glyph: video.playing ? "❚❚" : "▶"; glyphSize: 15; fg: "#FFFFFF"
                onClicked: vv.togglePlay()
            }
            ZuneButton {
                anchors.verticalCenter: playButton.verticalCenter
                size: 34; glyph: "+10"; glyphSize: 10; fg: "#FFFFFF"
                onClicked: vv.skip(10)
            }
        }

        VolumeControl {
            anchors { left: parent.left; leftMargin: 36; verticalCenter: buttons.verticalCenter }
            width: 130
            fg: "#FFFFFF"
        }
        // Pick another language / audio track (only when the file has more than one).
        Text {
            id: audioLink
            anchors { right: nextLink.visible ? nextLink.left : fsLink.left; rightMargin: 28; verticalCenter: buttons.verticalCenter }
            visible: video.audioTracks.length > 1
            text: "audio ▾"
            color: audioArea.containsMouse ? theme.accent : "#FFFFFF"
            font.pixelSize: 14
            MouseArea {
                id: audioArea
                anchors { fill: parent; margins: -6 }
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: {
                    var items = video.audioTracks.map(function(t) {
                        return { text: (t.id === video.audioTrack ? "✓  " : "     ") + t.label,
                                 action: function() { video.setAudioTrack(t.id) } }
                    })
                    var p = audioLink.mapToItem(null, 0, -items.length * 32 - 12)
                    root.showMenu(items, p.x, Math.max(0, p.y))
                    vv.showControls()
                }
            }
        }
        Text {
            id: nextLink
            anchors { right: fsLink.left; rightMargin: 28; verticalCenter: buttons.verticalCenter }
            visible: root.nextVideo !== null && (!watchParty.active || watchParty.hosting)
            text: "next episode ›"
            color: nextArea.containsMouse ? theme.accent : "#FFFFFF"
            font.pixelSize: 14
            MouseArea {
                id: nextArea
                anchors { fill: parent; margins: -6 }
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: root.playNextVideo()
            }
        }
        Text {
            id: fsLink
            anchors { right: parent.right; rightMargin: 36; verticalCenter: buttons.verticalCenter }
            text: root.visibility === Window.FullScreen ? "exit full screen" : "full screen"
            color: fsArea.containsMouse ? theme.accent : "#FFFFFF"
            font.pixelSize: 14
            MouseArea {
                id: fsArea
                anchors { fill: parent; margins: -6 }
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: root.toggleFullScreen()
            }
        }
    }
}
