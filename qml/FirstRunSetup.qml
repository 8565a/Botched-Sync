// First-time setup: walks a new user through everything the app needs, in
// order: library folders, friend sync (skippable), cover database keys,
// podcast import, Jellyfin (skippable), and light or dark. Shown until it's
// finished once (library.setupDone); settings > about can run it again.
import QtQuick
import QtQuick.Dialogs

Rectangle {
    id: setup
    color: theme.bg
    signal finished()

    readonly property bool windows: Qt.platform.os === "windows"
    readonly property var steps: [
        { key: "folders",  title: "your libraries",      skip: false },
        { key: "driver",   title: "zune driver",         skip: true,  windowsOnly: true },
        { key: "access",   title: "zune access",         skip: true,  linuxAccess: true },
        { key: "sync",     title: "friend sync",         skip: true },
        { key: "keys",     title: "cover databases",     skip: true },
        { key: "podcasts", title: "podcasts",            skip: true },
        { key: "jellyfin", title: "jellyfin",            skip: true },
        { key: "theme",    title: "light or dark",       skip: false }
    ]
    // (the driver step only exists on Windows)
    // (the access step only when this Linux doesn't have the Zune USB rule yet: AppImage installs)
    readonly property bool needsAccess: Qt.platform.os === "linux" && !library.zuneAccessReady()
    readonly property var shownSteps: steps.filter(function(s) {
        return (!s.windowsOnly || setup.windows) && (!s.linuxAccess || setup.needsAccess)
    })
    property string accessNote: ""
    Connections {
        target: library
        function onZuneAccessResult(ok, message) { setup.accessNote = message }
    }
    property int step: 0
    readonly property string current: shownSteps[step].key
    readonly property bool last: step === shownSteps.length - 1
    property string note: ""          // a message under the current step (errors, results)

    function next(save) {
        note = ""
        if (save && !saveStep()) return
        if (last) {
            library.markSetupDone(true)
            library.rescan()
            setup.finished()
            return
        }
        step = step + 1
    }
    function back() { note = ""; if (step > 0) step = step - 1 }

    // Saves what's on the current page. Returns false (and says why) to stay on it.
    function saveStep() {
        if (current === "folders") {
            library.musicFolder = musicBox.text.trim()
            library.videoFolder = videoBox.text.trim()
            library.podcastFolder = podcastBox.text.trim()
            library.audiobookFolder = audiobookBox.text.trim()
        } else if (current === "sync") {
            const anything = nameBox.text.trim() !== "" || groupBox.text.trim() !== ""
            if (!anything) return true                 // nothing filled in: same as skipping
            if (nameBox.text.trim() === "" || serverBox.text.trim() === "" || groupBox.text.trim() === "") {
                note = "Friend sync needs your name, the server address and a group code. Fill those in, or skip."
                return false
            }
            friends.configure(true, serverBox.text.trim(), passwordBox.text, groupBox.text.trim(),
                              nameBox.text.trim(), matrixBox.text.trim())
        } else if (current === "keys") {
            library.tmdbKey = tmdbBox.text.trim()
            library.tvdbKey = tvdbBox.text.trim()
        } else if (current === "jellyfin") {
            if (!jellyfin.signedIn && jfServer.text.trim() !== "") {
                note = "Press \"sign in\" first, or skip if you don't use Jellyfin."
                return false
            }
        }
        return true
    }

    function browse(box, what) {
        folderDialog.box = box
        folderDialog.title = "choose your " + what + " folder"
        folderDialog.currentFolder = library.urlFromPath(box.text)
        folderDialog.open()
    }

    FolderDialog {
        id: folderDialog
        property var box: null
        onAccepted: if (box) box.text = library.pathFromUrl(selectedFolder)
    }
    FileDialog {
        id: pictureDialog
        title: "choose your picture"
        nameFilters: ["Images (*.jpg *.jpeg *.png *.webp *.bmp)"]
        onAccepted: if (!friends.setMyPicture(selectedFile)) setup.note = "The app couldn't read that file as a picture."
    }
    FileDialog {
        id: opmlDialog
        title: "import a podcast list"
        nameFilters: ["Podcast lists (*.opml *.xml *.txt)", "All files (*)"]
        onAccepted: {
            var n = podcasts.importOpml(selectedFile)
            setup.note = n < 0 ? "The app couldn't open that file."
                       : n === 0 ? "That list has no podcasts you aren't already subscribed to."
                       : "Adding " + n + (n === 1 ? " podcast" : " podcasts") + ". The newest three episodes of each will download."
        }
    }

    MouseArea { anchors.fill: parent }   // nothing behind gets clicks while setting up

    // ---- left: logo and the list of steps ----
    Column {
        id: side
        x: 48; y: 44
        width: 240
        spacing: 10
        Image {
            source: "qrc:/assets/botched-mark.png"
            height: 96
            width: Math.round(height * 400 / 444)
            smooth: true
            mipmap: true
        }
        Wordmark { size: 26 }
        Item { width: 1; height: 18 }
        Repeater {
            model: setup.shownSteps
            delegate: Text {
                required property var modelData
                required property int index
                text: (index + 1) + "  " + modelData.title
                font.pixelSize: 17
                color: index === setup.step ? theme.accent : index < setup.step ? theme.text : theme.dim
            }
        }
    }

    // ---- right: the current step ----
    Flickable {
        id: page
        anchors { left: side.right; leftMargin: 56; right: parent.right; rightMargin: 48; top: parent.top; topMargin: 44; bottom: buttons.top; bottomMargin: 16 }
        contentHeight: body.height
        clip: true
        boundsBehavior: Flickable.StopAtBounds

        Column {
            id: body
            width: Math.min(page.width, 640)
            spacing: 14

            Text {
                text: setup.step === 0 ? "welcome to botched sync" : setup.shownSteps[setup.step].title
                font.pixelSize: 34
                font.weight: Font.Light
                color: theme.text
            }

            // 1. folders
            Column {
                visible: setup.current === "folders"
                width: parent.width
                spacing: 14
                Text {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    color: theme.dim
                    font.pixelSize: 14
                    text: "First, where do you keep your media? Pick the folder for each kind. Anything copied from your "
                          + "Zune, friends or downloads goes into these too."
                }
                Repeater {
                    model: [
                        { label: "music", value: library.musicFolder },
                        { label: "videos", value: library.videoFolder },
                        { label: "podcasts", value: library.podcastFolder },
                        { label: "audiobooks", value: library.audiobookFolder }
                    ]
                    delegate: Row {
                        id: folderRow
                        required property var modelData
                        required property int index
                        spacing: 14
                        EditField {
                            id: box
                            width: 500
                            label: folderRow.modelData.label
                            text: folderRow.modelData.value
                            Component.onCompleted: {
                                if (folderRow.index === 0) musicBox.target = box
                                else if (folderRow.index === 1) videoBox.target = box
                                else if (folderRow.index === 2) podcastBox.target = box
                                else audiobookBox.target = box
                            }
                        }
                        LinkText {
                            anchors.bottom: parent.bottom
                            anchors.bottomMargin: 7
                            text: "browse"
                            font.pixelSize: 15
                            onClicked: setup.browse(box, folderRow.modelData.label)
                        }
                    }
                }
            }

            // Windows only: the Zune needs the WinUSB driver (Zadig sets it up once).
            Column {
                visible: setup.current === "driver"
                width: parent.width
                spacing: 12
                Text {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    color: theme.dim
                    font.pixelSize: 14
                    text: "On Windows the Zune needs a different USB driver (WinUSB) before Botched Sync can talk to it. "
                          + "You only do this once per computer:\n\n"
                          + "1. Plug in your Zune.\n"
                          + "2. Open Zadig (below). In its Options menu, tick \"List All Devices\".\n"
                          + "3. Pick your Zune from the list (it may show as \"Zune\" or by its name).\n"
                          + "4. Make sure the box to the right of the green arrow says WinUSB, then press \"Replace Driver\" "
                          + "(or \"Install Driver\") and wait for it to finish.\n"
                          + "5. Unplug the Zune and plug it back in.\n\n"
                          + "Note: after this, Microsoft's old Zune software won't see the Zune on this computer. To undo it, "
                          + "open Device Manager, right-click the Zune and choose Uninstall device (tick \"delete the driver\"), then replug."
                }
                LinkText {
                    text: library.bundledTool("zadig.exe") !== "" ? "open Zadig" : "download Zadig (zadig.akeo.ie)"
                    color: theme.accent
                    font.pixelSize: 17
                    onClicked: Qt.openUrlExternally(library.bundledTool("zadig.exe") !== ""
                                                    ? library.bundledTool("zadig.exe") : "https://zadig.akeo.ie/")
                }
            }

            // Linux without the USB rule (the AppImage can't install it by itself).
            Column {
                visible: setup.current === "access"
                width: parent.width
                spacing: 12
                Text {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    color: theme.dim
                    font.pixelSize: 14
                    text: "Linux only lets programs talk to a Zune once a small USB rule is installed. It needs your "
                          + "password once; after that, plug the Zune in again. Skip this if you won't use a Zune on this computer."
                }
                LinkText {
                    text: library.zuneAccessReady() && setup.accessNote !== "" ? "done" : "set it up"
                    color: theme.accent
                    font.pixelSize: 17
                    onClicked: { setup.accessNote = "Waiting for your password…"; library.setUpZuneAccess() }
                }
                Text {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    visible: setup.accessNote !== ""
                    text: setup.accessNote
                    color: theme.text
                    font.pixelSize: 14
                }
            }

            // 2. friend sync
            Column {
                visible: setup.current === "sync"
                width: parent.width
                spacing: 12
                Text {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    color: theme.dim
                    font.pixelSize: 14
                    text: "Friend sync shares music with your friends through a small server, and lets you ask for albums "
                          + "on the requests tab. Everyone in your group uses the same server and group code. "
                          + "Not using it? Skip this; you can turn it on later in settings > music."
                }
                Row {
                    spacing: 16
                    Rectangle {
                        width: 72; height: 72; radius: 36
                        color: theme.faint
                        clip: true
                        Image {
                            anchors.fill: parent
                            source: friends.myPicture
                            fillMode: Image.PreserveAspectCrop
                            visible: friends.myPicture !== ""
                        }
                        Text {
                            anchors.centerIn: parent
                            visible: friends.myPicture === ""
                            text: nameBox.text.trim() !== "" ? nameBox.text.trim().charAt(0).toUpperCase() : "?"
                            color: theme.dim
                            font.pixelSize: 28
                        }
                    }
                    LinkText {
                        anchors.verticalCenter: parent.verticalCenter
                        text: friends.myPicture === "" ? "choose your picture" : "change picture"
                        font.pixelSize: 15
                        onClicked: pictureDialog.open()
                    }
                }
                EditField { id: nameField; width: 420; label: "your name (what friends see)"; text: friends.myName }
                EditField { id: matrixField; width: 420; label: "your Matrix ID (optional, for the @music bot)"; placeholder: "@you:example.com"; text: friends.matrixId }
                EditField { id: serverField; width: 420; label: "server address"; placeholder: "wss://sync.example.com"
                            text: friends.server }
                EditField { id: passwordField; width: 420; label: "server password (if it has one)"; text: friends.password
                            Component.onCompleted: input.echoMode = TextInput.Password }
                Row {
                    spacing: 14
                    EditField { id: groupField; width: 420; label: "group code (ask whoever set up your group)"; text: friends.group }
                    LinkText {
                        anchors.bottom: parent.bottom
                        anchors.bottomMargin: 7
                        text: "make a new one"
                        font.pixelSize: 14
                        onClicked: groupField.text = friends.newGroupCode()
                    }
                }
            }

            // 3. cover database keys
            Column {
                visible: setup.current === "keys"
                width: parent.width
                spacing: 12
                Text {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    color: theme.dim
                    font.pixelSize: 14
                    text: "Movie and TV posters and proper episode names come from The Movie Database and TheTVDB. "
                          + "Each needs a free key from your own account. One is enough; skip if you don't have them yet."
                }
                Row {
                    spacing: 14
                    EditField { id: tmdbField; width: 460; label: "The Movie Database (API key or read access token)"; text: library.tmdbKey }
                    LinkText { anchors.bottom: parent.bottom; anchors.bottomMargin: 7; text: "get one"; font.pixelSize: 14
                               onClicked: Qt.openUrlExternally("https://www.themoviedb.org/settings/api") }
                }
                Row {
                    spacing: 14
                    EditField { id: tvdbField; width: 460; label: "TheTVDB (API key)"; text: library.tvdbKey }
                    LinkText { anchors.bottom: parent.bottom; anchors.bottomMargin: 7; text: "get one"; font.pixelSize: 14
                               onClicked: Qt.openUrlExternally("https://thetvdb.com/api-information") }
                }
            }

            // 4. podcasts
            Column {
                visible: setup.current === "podcasts"
                width: parent.width
                spacing: 12
                Text {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    color: theme.dim
                    font.pixelSize: 14
                    text: "Coming from another podcast app? Export your list from it (an OPML file) and bring it in here. "
                          + "You can also search for shows later on the podcasts tab."
                }
                LinkText {
                    text: "import a podcast list"
                    color: theme.accent
                    font.pixelSize: 17
                    onClicked: opmlDialog.open()
                }
            }

            // 5. jellyfin
            Column {
                visible: setup.current === "jellyfin"
                width: parent.width
                spacing: 12
                Text {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    color: theme.dim
                    font.pixelSize: 14
                    text: jellyfin.signedIn
                          ? "Signed in as " + jellyfin.user + " on " + jellyfin.server + ". Your movies and TV shows are on the jellyfin tab."
                          : "Have a Jellyfin server? Sign in to watch its movies and TV shows here, pick up where you left off, "
                            + "and download them. No Jellyfin? Skip this."
                }
                EditField { id: jfServer; width: 460; visible: !jellyfin.signedIn; label: "server address"; text: jellyfin.server
                            placeholder: "https://jellyfin.example.com or http://192.168.1.20:8096" }
                EditField { id: jfUser; width: 460; visible: !jellyfin.signedIn; label: "username" }
                EditField { id: jfPass; width: 460; visible: !jellyfin.signedIn; label: "password (not saved; only a sign-in token is)"
                            Component.onCompleted: input.echoMode = TextInput.Password
                            onSubmitted: jellyfin.signIn(jfServer.text.trim(), jfUser.text.trim(), jfPass.text) }
                Row {
                    spacing: 18
                    visible: !jellyfin.signedIn
                    LinkText { text: "sign in"; color: theme.accent; font.pixelSize: 16
                               onClicked: jellyfin.signIn(jfServer.text.trim(), jfUser.text.trim(), jfPass.text) }
                    Text { text: jellyfin.status; color: theme.dim; font.pixelSize: 13; anchors.verticalCenter: parent.verticalCenter }
                }
            }

            // 6. theme
            Column {
                visible: setup.current === "theme"
                width: parent.width
                spacing: 16
                Text {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    color: theme.dim
                    font.pixelSize: 14
                    text: "Last one. Light or dark? You can switch any time in settings > appearance."
                }
                Pivot {
                    items: ["light", "dark"]
                    current: library.darkTheme ? "dark" : "light"
                    size: 30
                    weight: Font.Light
                    onPicked: (name) => library.darkTheme = (name === "dark")
                }
            }

            Text {
                width: parent.width
                wrapMode: Text.WordWrap
                visible: setup.note !== ""
                text: setup.note
                color: theme.accent
                font.pixelSize: 14
            }
        }
    }

    // Handles so saveStep can read the boxes (the folder boxes live in a Repeater).
    QtObject { id: musicBox; property var target: null; readonly property string text: target ? target.text : "" }
    QtObject { id: videoBox; property var target: null; readonly property string text: target ? target.text : "" }
    QtObject { id: podcastBox; property var target: null; readonly property string text: target ? target.text : "" }
    QtObject { id: audiobookBox; property var target: null; readonly property string text: target ? target.text : "" }
    QtObject { id: nameBox; readonly property string text: nameField.text }
    QtObject { id: matrixBox; readonly property string text: matrixField.text }
    QtObject { id: serverBox; readonly property string text: serverField.text }
    QtObject { id: passwordBox; readonly property string text: passwordField.text }
    QtObject { id: groupBox; readonly property string text: groupField.text }
    QtObject { id: tmdbBox; readonly property string text: tmdbField.text }
    QtObject { id: tvdbBox; readonly property string text: tvdbField.text }

    // ---- bottom: back / skip / next ----
    Row {
        id: buttons
        anchors { right: parent.right; rightMargin: 48; bottom: parent.bottom; bottomMargin: 36 }
        spacing: 28
        LinkText {
            visible: setup.step > 0
            text: "back"
            font.pixelSize: 18
            onClicked: setup.back()
        }
        LinkText {
            visible: setup.shownSteps[setup.step].skip
            text: "skip"
            font.pixelSize: 18
            onClicked: setup.next(false)
        }
        LinkText {
            text: setup.last ? "finish" : "next"
            color: theme.accent
            font.pixelSize: 18
            onClicked: setup.next(true)
        }
    }
}
