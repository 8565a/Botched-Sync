// collection > videos | podcasts | audiobooks
// Groups come from the first folder level (show name, book name, video folder).
import QtQuick

Item {
    id: media
    property string kind: "videos"
    property string group: ""
    readonly property int rev: library.revision

    onKindChanged: group = ""

    readonly property var groups: rev >= 0 ? library.mediaGroups(kind) : []
    readonly property var items: {
        if (rev < 0) return []
        var all = library.mediaItems(kind)
        if (group === "") return all
        return Array.prototype.filter.call(all, function(it) { return it.group === media.group })
    }
    readonly property string folder: kind === "videos" ? library.videoFolder
                                   : kind === "podcasts" ? library.podcastFolder
                                   : library.audiobookFolder

    Row {
        anchors.fill: parent
        spacing: 28
        NameList {
            id: groupCol
            width: 260
            height: parent.height
            label: media.kind === "videos" ? "FOLDER" : media.kind === "podcasts" ? "SHOW" : "BOOK"
            entries: media.groups
            current: media.group
            allText: "all"
            onPicked: (name) => media.group = name
        }
        SongList {
            width: parent.width - groupCol.width - 28
            height: parent.height
            entries: media.items
            header: media.kind === "videos" ? "VIDEO" : media.kind === "podcasts" ? "EPISODE" : "PART"
            artistHeader: groupCol.label
            showArtist: media.group === ""
            emptyText: library.scanning ? "scanning..."
                     : "nothing in " + media.folder + " yet. pick a different folder in settings."
            showRating: false
            onContextMenu: (picked, x, y) => root.showMenu(root.mediaMenu(picked, media.kind), x, y)
            onDeletePressed: (picked) => root.confirmDeleteFiles(picked)
            onActivated: (i) => {
                if (media.kind === "videos")
                    root.playVideo(media.items[i])
                else
                    root.playList(media.items, i)
            }
        }
    }
}
