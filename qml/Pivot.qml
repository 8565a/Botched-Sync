// A row of lowercase Zune pivot words; the current one is bold-colored.
import QtQuick

Row {
    id: pivot
    property var items: []
    property string current: ""
    property int size: 40
    property int weight: Font.Light
    property var labels: ({})   // item -> what's shown, when it differs
    signal picked(string name)

    spacing: Math.round(size * 0.55)

    Repeater {
        model: pivot.items
        Text {
            required property string modelData
            text: pivot.labels[modelData] || modelData
            font.pixelSize: pivot.size
            font.weight: pivot.weight
            color: modelData === pivot.current ? theme.text : (ma.containsMouse ? theme.accent : theme.dim)
            MouseArea {
                id: ma
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: pivot.picked(parent.modelData)
            }
        }
    }
}
