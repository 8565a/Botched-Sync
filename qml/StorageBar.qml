// Zune storage bar: colored segments for each kind of media, grey for the rest.
import QtQuick

Item {
    id: bar
    property var info: ({})
    readonly property double capacity: (info && info.capacity) ? info.capacity : 0
    readonly property var segments: {
        if (capacity <= 0)
            return []
        var used = Math.max(0, capacity - (info.free || 0))
        var list = [
            { label: "music", bytes: info.musicBytes || 0, color: theme.accent },
            { label: "videos", bytes: info.videoBytes || 0, color: theme.accent2 },
            { label: "podcasts", bytes: info.podcastBytes || 0, color: "#8C4FD1" },
            { label: "audiobooks", bytes: info.audiobookBytes || 0, color: "#2E9BD6" },
            { label: "photos", bytes: info.photoBytes || 0, color: "#6CB33F" }
        ]
        var known = 0
        for (var i = 0; i < list.length; i++)
            known += list[i].bytes
        list.push({ label: "other", bytes: Math.max(0, used - known), color: theme.dim })
        return list
    }

    clip: true
    Rectangle {
        anchors.fill: parent
        color: theme.faint
    }
    Row {
        anchors.fill: parent
        Repeater {
            model: bar.segments
            Rectangle {
                required property var modelData
                height: bar.height
                width: bar.capacity > 0 ? bar.width * modelData.bytes / bar.capacity : 0
                color: modelData.color
            }
        }
    }
}
