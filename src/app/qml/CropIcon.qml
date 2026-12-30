import QtQuick

// The icon of the button that selects an area of the picture (F-40): scissors on the border of a dashed square.
Canvas {
    id: icon

    property color color: "#111111"

    implicitWidth: 20
    implicitHeight: 20

    onColorChanged: requestPaint()

    onPaint: {
        const context = getContext("2d")

        context.reset()
        context.scale(width / 20, height / 20)
        context.strokeStyle = icon.color
        context.lineCap = "round"

        // The square, open at the lower right corner, where the scissors are.
        context.lineWidth = 1.5

        for (const [x1, y1, x2, y2] of [[2, 2, 5, 2], [8, 2, 11, 2], [14, 2, 17, 2], [2, 5, 2, 8], [2, 11, 2, 14],
                                        [17, 5, 17, 6], [2, 17, 5, 17]]) {
            context.beginPath()
            context.moveTo(x1, y1)
            context.lineTo(x2, y2)
            context.stroke()
        }

        // The scissors: two blades that cross, with a ring at the end of each.
        context.lineWidth = 1.6
        context.beginPath()
        context.moveTo(7, 6.5)
        context.lineTo(14.6, 14.4)
        context.moveTo(17.5, 9)
        context.lineTo(9.6, 14.6)
        context.stroke()

        for (const [x, y] of [[16, 16], [8, 16]]) {
            context.beginPath()
            context.arc(x, y, 2.1, 0, 2 * Math.PI)
            context.stroke()
        }
    }
}
