// Right-click menu layer: covers the window, closes on any click outside.
import QtQuick

Item {
    id: menu
    anchors.fill: parent
    visible: root.menuItems.length > 0

    property var sub: []
    property real subY: 0

    Connections {
        target: root
        function onMenuItemsChanged() { menu.sub = [] }
    }

    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
        onPressed: root.closeMenu()
        onWheel: (wheel) => root.closeMenu()
    }

    MenuPanel {
        id: mainPanel
        entries: root.menuItems
        x: Math.max(4, Math.min(root.menuX, menu.width - width - 4))
        y: Math.max(4, Math.min(root.menuY, menu.height - height - 4))
        onSubRequested: (submenu, atY) => { menu.sub = submenu; menu.subY = atY }
        onSubClosed: menu.sub = []
    }

    MenuPanel {
        visible: menu.sub.length > 0
        entries: menu.sub
        x: (mainPanel.x + mainPanel.width + width > menu.width)
           ? mainPanel.x - width + 2
           : mainPanel.x + mainPanel.width - 2
        y: Math.max(4, Math.min(mainPanel.y + menu.subY - 6, menu.height - height - 4))
    }
}
