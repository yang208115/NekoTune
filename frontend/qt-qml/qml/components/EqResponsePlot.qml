pragma ComponentBehavior: Bound
import QtQuick

Rectangle {
    id: plot
    implicitHeight: 248
    radius: frameless ? 0 : Theme.glassRadiusMd
    color: frameless ? "transparent" : Qt.rgba(0.05, 0.05, 0.08, Theme.isDark ? 0.48 : 0.04)
    border.width: frameless ? 0 : 1
    border.color: frameless ? "transparent" : Theme.glassBorder

    required property var bands
    required property var response
    required property real topFrequency
    required property int selectedBand

    property bool interactive: true
    property bool showNodes: true
    property bool frameless: false
    property bool compactAxis: false
    property real minGainDb: -15
    property real maxGainDb: 15
    property bool frequencyLocked: false
    property string lockedHintText: "Freq locked"

    signal bandPressed(int index)
    signal bandMoved(real frequency, real gain)
    signal bandReleased(bool cancelled)
    signal bandDoubleClicked(int index)
    signal canvasDoubleClicked(real frequency, real gain)
    signal bandQWheeled(int index, real factor)
    signal bandContextRequested(int index, real x, real y)

    readonly property real plotLeft: compactAxis ? 42 : 49
    readonly property real plotTop: compactAxis ? 10 : 14
    readonly property real plotWidth: Math.max(1, width - plotLeft - (compactAxis ? 26 : 35))
    readonly property real plotHeight: Math.max(1, height - plotTop - (compactAxis ? 20 : 28))

    function xAt(frequency) {
        const clamped = Math.max(20, Math.min(topFrequency, Number(frequency) || 20))
        return plotLeft + plotWidth * Math.log(clamped / 20) / Math.log(topFrequency / 20)
    }
    function yAt(gain) {
        const span = Math.max(1, maxGainDb - minGainDb)
        const clamped = Math.max(minGainDb, Math.min(maxGainDb, Number(gain) || 0))
        return plotTop + plotHeight * (maxGainDb - clamped) / span
    }
    function freqAt(x) {
        const fraction = Math.max(0, Math.min(1, (x - plotLeft) / plotWidth))
        return 20 * Math.pow(topFrequency / 20, fraction)
    }
    function gainAt(y) {
        const span = Math.max(1, maxGainDb - minGainDb)
        return maxGainDb - span * (y - plotTop) / plotHeight
    }
    function hasGain(type) { return type === "peaking" || type === "low_shelf" || type === "high_shelf" }
    function nearest(x, y) {
        if (!showNodes || !bands)
            return -1
        let candidate = -1, distance = 17 * 17
        for (let i = 0; i < bands.length; ++i) {
            const band = bands[i]
            const dx = x - xAt(band.frequency_hz)
            const dy = y - yAt(hasGain(band.type) ? band.gain_db : 0)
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
    onShowNodesChanged: grid.requestPaint()
    onFrequencyLockedChanged: grid.requestPaint()
    onMinGainDbChanged: grid.requestPaint()
    onMaxGainDbChanged: grid.requestPaint()
    onCompactAxisChanged: grid.requestPaint()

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
            ctx.font = Math.max(10, Theme.fontCaption - 1) + "px sans-serif"
            ctx.fillStyle = Qt.rgba(axisColor.r, axisColor.g, axisColor.b, 0.72)
            ctx.lineWidth = 1
            ctx.textAlign = "right"
            ctx.textBaseline = "middle"

            const dbTicks = plot.compactAxis ? [12, 0, -12]
                : ((plot.maxGainDb - plot.minGainDb) <= 32 ? [12, 6, 0, -6, -12] : [24, 12, 0, -12, -24])
            for (const db of dbTicks) {
                const y = plot.yAt(db)
                ctx.strokeStyle = db === 0
                    ? Qt.rgba(axisColor.r, axisColor.g, axisColor.b, 0.50)
                    : Qt.rgba(gridColor.r, gridColor.g, gridColor.b, 0.42)
                ctx.beginPath()
                ctx.moveTo(plot.plotLeft, y)
                ctx.lineTo(plot.plotLeft + plot.plotWidth, y)
                ctx.stroke()
                ctx.fillText((db > 0 ? "+" : "") + db + (plot.compactAxis ? "" : " dB"), plot.plotLeft - 7, y)
            }

            ctx.textAlign = "center"
            const ticks = [20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000]
            let priorX = -100
            const freqY = height - (plot.compactAxis ? 9 : 12)
            for (const hz of ticks) {
                if (hz > plot.topFrequency)
                    continue
                const x = plot.xAt(hz)
                ctx.strokeStyle = Qt.rgba(gridColor.r, gridColor.g, gridColor.b, 0.35)
                ctx.beginPath()
                ctx.moveTo(x, plot.plotTop)
                ctx.lineTo(x, plot.plotTop + plot.plotHeight)
                ctx.stroke()
                if (x - priorX >= 32) {
                    ctx.fillText(hz < 1000 ? hz : hz / 1000 + "k", x, freqY)
                    priorX = x
                }
            }
            ctx.textAlign = "right"
            ctx.fillText("Hz", width - 6, freqY)

            if (plot.response && plot.response.length > 1) {
                const zeroY = plot.yAt(0)
                const grad = ctx.createLinearGradient(0, plot.plotTop, 0, plot.plotTop + plot.plotHeight)
                grad.addColorStop(0, Qt.rgba(curveColor.r, curveColor.g, curveColor.b, 0.28))
                grad.addColorStop(0.5, Qt.rgba(curveColor.r, curveColor.g, curveColor.b, 0.04))
                grad.addColorStop(1, Qt.rgba(curveColor.r, curveColor.g, curveColor.b, 0.22))

                ctx.beginPath()
                ctx.moveTo(plot.plotLeft, zeroY)
                for (let i = 0; i < plot.response.length; ++i)
                    ctx.lineTo(plot.plotLeft + plot.plotWidth * i / (plot.response.length - 1), plot.yAt(plot.response[i]))
                ctx.lineTo(plot.plotLeft + plot.plotWidth, zeroY)
                ctx.closePath()
                ctx.fillStyle = grad
                ctx.fill()

                // Soft glow under the main curve
                ctx.beginPath()
                ctx.strokeStyle = Qt.rgba(curveColor.r, curveColor.g, curveColor.b, 0.20)
                ctx.lineWidth = 5
                ctx.lineCap = "round"
                ctx.lineJoin = "round"
                ctx.moveTo(plot.plotLeft, plot.yAt(plot.response[0]))
                for (let i = 1; i < plot.response.length; ++i)
                    ctx.lineTo(plot.plotLeft + plot.plotWidth * i / (plot.response.length - 1), plot.yAt(plot.response[i]))
                ctx.stroke()

                // Crisp main response curve
                ctx.beginPath()
                ctx.strokeStyle = curveColor
                ctx.lineWidth = 2
                ctx.moveTo(plot.plotLeft, plot.yAt(plot.response[0]))
                for (let i = 1; i < plot.response.length; ++i)
                    ctx.lineTo(plot.plotLeft + plot.plotWidth * i / (plot.response.length - 1), plot.yAt(plot.response[i]))
                ctx.stroke()
            }

            if (!plot.showNodes || !plot.bands)
                return

            const drawNode = (i, selected) => {
                const band = plot.bands[i]
                const x = plot.xAt(band.frequency_hz)
                const y = plot.yAt(plot.hasGain(band.type) ? band.gain_db : 0)
                const radius = selected ? 9.5 : 7.5
                if (selected) {
                    ctx.fillStyle = Qt.rgba(curveColor.r, curveColor.g, curveColor.b, 0.22)
                    ctx.beginPath()
                    ctx.arc(x, y, radius + 4.5, 0, Math.PI * 2)
                    ctx.fill()
                }
                ctx.fillStyle = selected ? curveColor : Qt.rgba(0.08, 0.08, 0.12, Theme.isDark ? 0.85 : 0.72)
                ctx.strokeStyle = selected ? textColor : (band.enabled ? curveColor : axisColor)
                ctx.lineWidth = selected ? 2 : 1.25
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
                const active = plot.bands[plot.selectedBand]
                if (plot.frequencyLocked) {
                    const lockX = plot.xAt(active.frequency_hz)
                    ctx.save()
                    ctx.strokeStyle = Qt.rgba(curveColor.r, curveColor.g, curveColor.b, 0.55)
                    ctx.lineWidth = 1
                    ctx.setLineDash([4, 3])
                    ctx.beginPath()
                    ctx.moveTo(lockX, plot.plotTop)
                    ctx.lineTo(lockX, plot.plotTop + plot.plotHeight)
                    ctx.stroke()
                    ctx.restore()
                }
                drawNode(plot.selectedBand, true)
                const hz = Number(active.frequency_hz)
                const freqText = hz < 1000
                    ? Number(hz.toFixed(1)) + " Hz"
                    : Number((hz / 1000).toFixed(2)) + " kHz"
                const qText = "Q " + Number(Number(active.q).toFixed(2))
                const gainText = plot.hasGain(active.type)
                    ? " · " + (active.gain_db > 0 ? "+" : "") + Number(active.gain_db).toFixed(1) + " dB"
                    : ""
                const lockBadge = plot.frequencyLocked ? (" · [" + plot.lockedHintText + "]") : ""
                const hudText = "#" + (plot.selectedBand + 1) + " · " + freqText + " · " + qText + gainText + lockBadge
                ctx.font = Theme.fontCaption + "px sans-serif"
                const tw = ctx.measureText(hudText).width
                const bx = plot.plotLeft + 8
                const by = plot.plotTop + 4
                ctx.fillStyle = Qt.rgba(0, 0, 0, Theme.isDark ? 0.36 : 0.08)
                ctx.beginPath()
                ctx.roundedRect(bx - 5, by - 2, tw + 10, 18, 5, 5)
                ctx.fill()
                ctx.textAlign = "left"
                ctx.textBaseline = "top"
                ctx.fillStyle = plot.frequencyLocked ? curveColor : textColor
                ctx.fillText(hudText, bx, by + 1)
            }
        }
    }

    MouseArea {
        id: gesture
        objectName: "parametricEqGesture"
        anchors.fill: parent
        enabled: plot.interactive
        visible: plot.interactive
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        hoverEnabled: true
        preventStealing: selected
        cursorShape: pressed && selected ? Qt.ClosedHandCursor
                     : plot.nearest(mouseX, mouseY) >= 0 ? Qt.OpenHandCursor : Qt.ArrowCursor
        property bool selected: false
        property real offsetX: 0
        property real offsetY: 0
        property real startFreq: 1000
        property real startGain: 0
        property point pressedAt
        property bool dragging: false
        property bool doubleClickHandled: false

        function updateAt(x, y, modifiers) {
            if (!dragging && Math.hypot(x - pressedAt.x, y - pressedAt.y) < 2)
                return
            dragging = true
            const shiftHeld = Boolean(modifiers & Qt.ShiftModifier)
            const ctrlHeld = Boolean(modifiers & Qt.ControlModifier)
            plot.frequencyLocked = shiftHeld

            let targetX = x - offsetX
            let targetY = y - offsetY
            if (ctrlHeld) {
                targetX = (pressedAt.x - offsetX) + (x - pressedAt.x) * 0.25
                targetY = (pressedAt.y - offsetY) + (y - pressedAt.y) * 0.25
            }
            const freq = shiftHeld ? startFreq : plot.freqAt(targetX)
            const gain = Math.max(-12, Math.min(12, plot.gainAt(targetY)))
            plot.bandMoved(freq, gain)
        }

        onPressed: mouse => {
            doubleClickHandled = false
            if (mouse.button === Qt.RightButton) {
                const idx = plot.nearest(mouse.x, mouse.y)
                if (idx >= 0) {
                    mouse.accepted = true
                    plot.bandContextRequested(idx, mouse.x, mouse.y)
                } else {
                    mouse.accepted = false
                }
                return
            }
            const index = plot.nearest(mouse.x, mouse.y)
            selected = index >= 0
            if (!selected)
                return
            pressedAt = Qt.point(mouse.x, mouse.y)
            dragging = false
            plot.frequencyLocked = false
            const band = plot.bands[index]
            startFreq = Number(band.frequency_hz)
            startGain = plot.hasGain(band.type) ? Number(band.gain_db) : 0
            offsetX = mouse.x - plot.xAt(band.frequency_hz)
            offsetY = mouse.y - plot.yAt(startGain)
            plot.bandPressed(index)
        }
        onPositionChanged: mouse => {
            if (pressed && selected)
                updateAt(mouse.x, mouse.y, mouse.modifiers)
        }
        onReleased: mouse => {
            if (doubleClickHandled) {
                doubleClickHandled = false
                plot.frequencyLocked = false
                if (selected)
                    plot.bandReleased(true)
                selected = false
                return
            }
            if (selected) {
                updateAt(mouse.x, mouse.y, mouse.modifiers)
                plot.frequencyLocked = false
                plot.bandReleased(false)
            }
            selected = false
        }
        onCanceled: {
            doubleClickHandled = false
            plot.frequencyLocked = false
            if (selected)
                plot.bandReleased(true)
            selected = false
        }
        onDoubleClicked: mouse => {
            if (mouse.button !== Qt.LeftButton)
                return
            doubleClickHandled = true
            const index = plot.nearest(mouse.x, mouse.y)
            if (index >= 0) {
                plot.bandDoubleClicked(index)
                return
            }
            if (mouse.x >= plot.plotLeft && mouse.x <= plot.plotLeft + plot.plotWidth &&
                mouse.y >= plot.plotTop && mouse.y <= plot.plotTop + plot.plotHeight) {
                const freq = Math.round(plot.freqAt(mouse.x) * 100) / 100
                const gain = Math.round(Math.max(-12, Math.min(12, plot.gainAt(mouse.y))) * 100) / 100
                plot.canvasDoubleClicked(freq, gain)
            }
        }
        onWheel: wheel => {
            const hovered = plot.nearest(wheel.x, wheel.y)
            if (hovered < 0 || wheel.angleDelta.y === 0) {
                wheel.accepted = false
                return
            }
            wheel.accepted = true
            const factor = wheel.angleDelta.y > 0 ? 1.12 : (1 / 1.12)
            plot.bandQWheeled(hovered, factor)
        }
    }
}
