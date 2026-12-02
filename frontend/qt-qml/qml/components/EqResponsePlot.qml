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
                const zeroY = plot.yAt(0)
                ctx.beginPath()
                ctx.moveTo(plot.plotLeft, zeroY)
                for (let i = 0; i < plot.response.length; ++i)
                    ctx.lineTo(plot.plotLeft + plot.plotWidth * i / (plot.response.length - 1), plot.yAt(plot.response[i]))
                ctx.lineTo(plot.plotLeft + plot.plotWidth, zeroY)
                ctx.closePath()
                ctx.fillStyle = Qt.rgba(curveColor.r, curveColor.g, curveColor.b, 0.12)
                ctx.fill()

                ctx.beginPath()
                ctx.strokeStyle = curveColor
                ctx.lineWidth = 2
                ctx.moveTo(plot.plotLeft, plot.yAt(plot.response[0]))
                for (let i = 1; i < plot.response.length; ++i)
                    ctx.lineTo(plot.plotLeft + plot.plotWidth * i / (plot.response.length - 1), plot.yAt(plot.response[i]))
                ctx.stroke()
            }
            const drawNode = (i, selected) => {
                const band = plot.bands[i]
                const x = plot.xAt(band.frequency_hz)
                const y = plot.yAt(plot.hasGain(band.type) ? band.gain_db : 0)
                const radius = selected ? 9.5 : 7.5
                ctx.fillStyle = selected ? curveColor : plot.color
                ctx.strokeStyle = selected ? textColor : (band.enabled ? curveColor : axisColor)
                ctx.lineWidth = selected ? 2 : 1
                ctx.beginPath()
                ctx.arc(x, y, radius, 0, Math.PI * 2)
                ctx.fill()
                ctx.stroke()
                ctx.font = Math.max(9, Theme.fontCaption - 2) + "px sans-serif"
                ctx.textAlign = "center"
                ctx.textBaseline = "middle"
                ctx.fillStyle = selected ? Theme.textOnAccent : (band.enabled ? textColor : axisColor)
                ctx.fillText(i + 1, x, y)
            }
            for (let i = 0; i < plot.bands.length; ++i) {
                if (i !== plot.selectedBand)
                    drawNode(i, false)
            }
            if (plot.selectedBand >= 0 && plot.selectedBand < plot.bands.length) {
                drawNode(plot.selectedBand, true)
                const active = plot.bands[plot.selectedBand]
                const hz = Number(active.frequency_hz)
                const freqText = hz < 1000
                    ? Number(hz.toFixed(1)) + " Hz"
                    : Number((hz / 1000).toFixed(2)) + " kHz"
                const qText = "Q " + Number(Number(active.q).toFixed(2))
                const gainText = plot.hasGain(active.type)
                    ? " · " + (active.gain_db > 0 ? "+" : "") + Number(active.gain_db).toFixed(1) + " dB"
                    : ""
                ctx.font = Theme.fontCaption + "px sans-serif"
                ctx.textAlign = "left"
                ctx.textBaseline = "top"
                ctx.fillStyle = axisColor
                ctx.fillText("#" + (plot.selectedBand + 1) + " · " + freqText + " · " + qText + gainText,
                             plot.plotLeft + 8, plot.plotTop + 4)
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
