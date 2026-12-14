// One panel of the right-click menu. Entries are objects:
//   { text, action, enabled, submenu: [...] }  or  { separator: true }
import QtQuick

Rectangle {
    id: panel
    property var entries: []
    signal subRequested(var submenu, real atY)
    signal subClosed()

    width: 250
    height: col.height + 12
    color: theme.dark ? "#1E1E1E" : "#FFFFFF"
    border.color: theme.dark ? "#3A3A3A" : "#D2D2D2"
    border.width: 1

    Column {
        id: col
        y: 6
        width: parent.width

        Repeater {
            model: panel.entries
            Item {
                id: entry
                required property var modelData
                readonly property bool isSeparator: modelData.separator === true
                readonly property bool isEnabled: modelData.enabled !== false
                readonly property bool hasSub: modelData.submenu !== undefined

                width: col.width
                height: isSeparator ? 9 : 28

                Rectangle {
                    visible: entry.isSeparator
                    anchors.verticalCenter: parent.verticalCenter
                    x: 12
                    width: parent.width - 24
                    height: 1
                    color: theme.faint
                }
                Rectangle {
                    anchors.fill: parent
                    visible: !entry.isSeparator && entry.isEnabled && area.containsMouse
                    color: theme.hover
                }
                Text {
                    visible: !entry.isSeparator
                    x: 16
                    anchors.verticalCenter: parent.verticalCenter
                    width: parent.width - 44
                    elide: Text.ElideRight
                    text: entry.modelData.text || ""
                    color: !entry.isEnabled ? theme.dim : (area.containsMouse ? theme.accent : theme.text)
                    font.pixelSize: 14
                }
                Text {
                    visible: entry.hasSub
                    anchors { right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter }
                    text: "›"
                    color: theme.dim
                    font.pixelSize: 17
                }
                MouseArea {
                    id: area
                    anchors.fill: parent
                    enabled: !entry.isSeparator
                    hoverEnabled: true
                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                    onEntered: {
                        if (entry.hasSub && entry.isEnabled)
                            panel.subRequested(entry.modelData.submenu, entry.y + col.y)
                        else
                            panel.subClosed()
                    }
                    onClicked: {
                        if (entry.isEnabled && !entry.hasSub)
                            root.activateMenuItem(entry.modelData)
                    }
                }
            }
        }
    }
}
