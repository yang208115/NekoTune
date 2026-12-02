pragma ComponentBehavior: Bound
import QtQuick

Rectangle {
    id: plot
    implicitHeight: 218
    radius: Theme.glassRadiusMd
    color: Theme.glassIsland
    border.color: Theme.glassBorder
    required property var bands
    required property var response
    required property real topFrequency
    required property int selectedBand
    signal bandPressed(int index)
    signal bandMoved(real frequency, real gain)
    signal bandReleased(bool cancelled)
    readonly property real plotLeft: 49
    readonly property real plotTop: 14
    readonly property real plotWidth: Math.max(1, width - plotLeft - 35)
    readonly property real plotHeight: Math.max(1, height - plotTop - 28)

    function xAt(frequency) {
        return plotLeft + plotWidth * Math.log(Math.min(topFrequency, frequency) / 20) / Math.log(topFrequency / 20)
    }
    function yAt(gain) { return plotTop + plotHeight * (24 - Math.max(-24, Math.min(24, gain))) / 48 }
    function hasGain(type) { return type === "peaking" || type === "low_shelf" || type === "high_shelf" }
    function nearest(x, y) {
        let candidate = -1, distance = 17 * 17
        for (let i = 0; i < bands.length; ++i) {
            const band = bands[i]
            const dx = x - xAt(band.frequency_hz), dy = y - yAt(hasGain(band.type) ? band.gain_db : 0)
            const d = dx * dx + dy * dy
            if (d <= distance) {
                distance = d
                candidate = i
            }
        }
        return candidate
    }

    onBandsChanged: grid.requestPaint()
    onResponseChanged: grid.requestPaint()
    onSelectedBandChanged: grid.requestPaint()
    onTopFrequencyChanged: grid.requestPaint()

    Canvas {
        id: grid
        anchors.fill: parent
        readonly property color gridColor: Theme.glassBorder
        readonly property color axisColor: Theme.textSecondary
        readonly property color curveColor: Theme.accentPrimary
        readonly property color textColor: Theme.textPrimary
        onGridColorChanged: requestPaint()
        onAxisColorChanged: requestPaint()
        onCurveColorChanged: requestPaint()
        onTextColorChanged: requestPaint()
        onPaint: {
            const ctx = getContext("2d")
            ctx.reset()
            ctx.clearRect(0, 0, width, height)
            ctx.font = Theme.fontCaption + "px sans-serif"
            ctx.fillStyle = axisColor
            ctx.lineWidth = 1
            ctx.textAlign = "right"
            ctx.textBaseline = "middle"
            for (const db of [24, 12, 0, -12, -24]) {
                const y = plot.yAt(db)
                ctx.strokeStyle = db === 0 ? axisColor : gridColor
                ctx.beginPath()
                ctx.moveTo(plot.plotLeft, y)
                ctx.lineTo(plot.plotLeft + plot.plotWidth, y)
                ctx.stroke()
                ctx.fillText(db + " dB", plot.plotLeft - 7, y)
            }
            ctx.textAlign = "center"
            const ticks = [20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000]
            let priorX = -100
            for (const hz of ticks) {
                if (hz > plot.topFrequency)
                    continue
                const x = plot.xAt(hz)
                ctx.strokeStyle = gridColor
                ctx.beginPath()
                ctx.moveTo(x, plot.plotTop)
                ctx.lineTo(x, plot.plotTop + plot.plotHeight)
                ctx.stroke()
                if (x - priorX >= 30) {
                    ctx.fillText(hz < 1000 ? hz : hz / 1000 + "k", x, height - 12)
                    priorX = x
                }
            }
            ctx.textAlign = "right"
            ctx.fillText("Hz", width - 6, height - 12)

            if (plot.response.length > 1) {
                ctx.beginPath()
                ctx.strokeStyle = curveColor
                ctx.lineWidth = 2
                ctx.moveTo(plot.plotLeft, plot.yAt(plot.response[0]))
                for (let i = 1; i < plot.response.length; ++i)
                    ctx.lineTo(plot.plotLeft + plot.plotWidth * i / (plot.response.length - 1), plot.yAt(plot.response[i]))
                ctx.stroke()
            }
            ctx.textAlign = "center"
            for (let i = 0; i < plot.bands.length; ++i) {
                const band = plot.bands[i]
                const x = plot.xAt(band.frequency_hz)
                const y = plot.yAt(plot.hasGain(band.type) ? band.gain_db : 0)
                ctx.fillStyle = plot.color
                ctx.strokeStyle = band.enabled ? curveColor : axisColor
                ctx.lineWidth = i === plot.selectedBand ? 2.5 : 1
                ctx.beginPath()
                ctx.arc(x, y, 9, 0, Math.PI * 2)
                ctx.fill()
                ctx.stroke()
                ctx.fillStyle = textColor
                ctx.fillText(i + 1, x, y)
            }
        }
    }

    MouseArea {
        id: gesture
        objectName: "parametricEqGesture"
        anchors.fill: parent
        hoverEnabled: true
        preventStealing: selected
        cursorShape: pressed && selected ? Qt.ClosedHandCursor
                     : plot.nearest(mouseX, mouseY) >= 0 ? Qt.OpenHandCursor : Qt.ArrowCursor
        property bool selected: false
        property real offsetX: 0
        property real offsetY: 0
        property point pressedAt
        property bool dragging: false
        function updateAt(x, y) {
            if (!dragging && Math.hypot(x - pressedAt.x, y - pressedAt.y) < 2)
                return
            dragging = true
            const fraction = Math.max(0, Math.min(1, (x - offsetX - plot.plotLeft) / plot.plotWidth))
            const gain = 24 - 48 * (y - offsetY - plot.plotTop) / plot.plotHeight
            plot.bandMoved(20 * Math.pow(plot.topFrequency / 20, fraction), Math.max(-12, Math.min(12, gain)))
        }
        onPressed: mouse => {
            const index = plot.nearest(mouse.x, mouse.y)
            selected = index >= 0
            if (!selected) {
                mouse.accepted = false
                return
            }
            pressedAt = Qt.point(mouse.x, mouse.y)
            dragging = false
            const band = plot.bands[index]
            offsetX = mouse.x - plot.xAt(band.frequency_hz)
            offsetY = mouse.y - plot.yAt(plot.hasGain(band.type) ? band.gain_db : 0)
            plot.bandPressed(index)
        }
        onPositionChanged: mouse => {
            if (pressed && selected)
                updateAt(mouse.x, mouse.y)
        }
        onReleased: mouse => {
            if (selected) {
                updateAt(mouse.x, mouse.y)
                plot.bandReleased(false)
            }
            selected = false
        }
        onCanceled: {
            if (selected) plot.bandReleased(true)
            selected = false
        }
    }
}
