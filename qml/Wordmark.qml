// "BOTCHED SYNC" in Oswald Bold with the logo's pink-to-orange gradient.
// Drawn on a Canvas because plain Text can't fill letters with a gradient.
import QtQuick

Canvas {
    id: mark
    property int size: 20
    property string text: "BOTCHED SYNC"
    readonly property string family: Qt.fontFamilies().indexOf("Oswald") >= 0 ? "Oswald"
                                   : Qt.fontFamilies().indexOf("Anton") >= 0 ? "Anton" : "sans-serif"
    readonly property real spacing: size * 0.08

    TextMetrics {
        id: metrics
        font.family: mark.family
        font.weight: Font.Bold
        font.pixelSize: mark.size
        text: mark.text
    }

    width: Math.ceil(metrics.advanceWidth + spacing * (text.length - 1)) + 2
    height: Math.ceil(size * 1.25)

    onSizeChanged: requestPaint()
    onTextChanged: requestPaint()
    onFamilyChanged: requestPaint()
    onWidthChanged: requestPaint()

    onPaint: {
        var ctx = getContext("2d")
        ctx.reset()
        var g = ctx.createLinearGradient(0, 0, width, height)
        g.addColorStop(0, "#FF2E88")
        g.addColorStop(0.55, "#FF5A4E")
        g.addColorStop(1, "#FF9A1F")
        ctx.fillStyle = g
        ctx.font = "bold " + size + "px \"" + family + "\""
        ctx.textBaseline = "middle"
        var x = 0
        for (var i = 0; i < text.length; i++) {
            ctx.fillText(text[i], x, height / 2)
            x += ctx.measureText(text[i]).width + spacing
        }
    }
}
