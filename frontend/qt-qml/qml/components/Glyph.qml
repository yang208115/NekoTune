import QtQuick

Canvas {
    id: glyph
    property string kind: "dot"
    property color color: Theme.textMuted
    property real size: 18
    implicitWidth: size
    implicitHeight: size
    antialiasing: true
    onColorChanged: requestPaint()
    onKindChanged: requestPaint()
    onWidthChanged: requestPaint()

    onPaint: {
        const ctx = getContext("2d")
        ctx.reset()
        const col = glyph.color
        ctx.strokeStyle = col
        ctx.fillStyle = col
        ctx.lineWidth = 1.8
        ctx.lineCap = "round"
        ctx.lineJoin = "round"

        const w = width
        const h = height
        const k = glyph.kind

        if (k === "history") {
            ctx.beginPath(); ctx.arc(w * .5, h * .5, w * .33, 0, Math.PI * 2); ctx.stroke()
            ctx.beginPath(); ctx.moveTo(w * .5, h * .28); ctx.lineTo(w * .5, h * .5)
            ctx.lineTo(w * .66, h * .59); ctx.stroke()
        } else if (k === "mini" || k === "expand") {
            ctx.strokeRect(w * .16, h * .2, w * .68, h * .6)
            if (k === "mini") ctx.fillRect(w * .48, h * .48, w * .28, h * .23)
            else {
                ctx.beginPath(); ctx.moveTo(w * .35, h * .4); ctx.lineTo(w * .65, h * .4)
                ctx.lineTo(w * .65, h * .65); ctx.stroke()
            }
        } else if (k === "pin") {
            ctx.beginPath(); ctx.moveTo(w * .32, h * .18); ctx.lineTo(w * .68, h * .18)
            ctx.lineTo(w * .62, h * .48); ctx.lineTo(w * .78, h * .62)
            ctx.lineTo(w * .22, h * .62); ctx.lineTo(w * .38, h * .48); ctx.closePath(); ctx.stroke()
            ctx.beginPath(); ctx.moveTo(w * .5, h * .62); ctx.lineTo(w * .5, h * .88); ctx.stroke()
        } else if (k === "lock") {
            ctx.strokeRect(w * .25, h * .44, w * .5, h * .4)
            ctx.beginPath(); ctx.arc(w * .5, h * .42, w * .18, Math.PI, 0); ctx.stroke()
        } else if (k === "audio_output") {
            ctx.beginPath()
            ctx.arc(w * .5, h * .48, w * .32, Math.PI, 0)
            ctx.moveTo(w * .18, h * .48); ctx.lineTo(w * .18, h * .78)
            ctx.lineTo(w * .32, h * .78); ctx.lineTo(w * .32, h * .52)
            ctx.moveTo(w * .82, h * .48); ctx.lineTo(w * .82, h * .78)
            ctx.lineTo(w * .68, h * .78); ctx.lineTo(w * .68, h * .52)
            ctx.stroke()
        } else if (k === "play") {
            // Play triangle (optical center shifted slightly right)
            ctx.beginPath()
            ctx.moveTo(w * 0.36, h * 0.22)
            ctx.lineTo(w * 0.76, h * 0.5)
            ctx.lineTo(w * 0.36, h * 0.78)
            ctx.closePath()
            ctx.fill()
        } else if (k === "pause") {
            const barW = w * 0.2
            const barH = h * 0.56
            const y = (h - barH) / 2
            ctx.fillRect(w * 0.24, y, barW, barH)
            ctx.fillRect(w * 0.56, y, barW, barH)
        } else if (k === "previous" || k === "back") {
            // Standard Media Previous: bar + left triangle |◀
            const barW = 2
            const barH = h * 0.52
            const y = (h - barH) / 2
            ctx.fillRect(w * 0.2, y, barW, barH)

            ctx.beginPath()
            ctx.moveTo(w * 0.78, h * 0.24)
            ctx.lineTo(w * 0.32, h * 0.5)
            ctx.lineTo(w * 0.78, h * 0.76)
            ctx.closePath()
            ctx.fill()
        } else if (k === "next" || k === "chevron") {
            // Standard Media Next: right triangle + bar ▶|
            const barW = 2
            const barH = h * 0.52
            const y = (h - barH) / 2
            ctx.fillRect(w * 0.76, y, barW, barH)

            ctx.beginPath()
            ctx.moveTo(w * 0.22, h * 0.24)
            ctx.lineTo(w * 0.68, h * 0.5)
            ctx.lineTo(w * 0.22, h * 0.76)
            ctx.closePath()
            ctx.fill()
        } else if (k === "return") {
            ctx.beginPath()
            ctx.moveTo(w * .65, h * .2); ctx.lineTo(w * .35, h * .5); ctx.lineTo(w * .65, h * .8)
            ctx.stroke()
        } else if (k === "sequential") {
            for (let i = 0; i < 3; ++i) {
                const y = h * (.25 + i * .25)
                ctx.beginPath(); ctx.moveTo(w * .15, y); ctx.lineTo(w * .6, y); ctx.stroke()
            }
            ctx.beginPath(); ctx.moveTo(w * .78, h * .2); ctx.lineTo(w * .78, h * .8)
            ctx.moveTo(w * .65, h * .65); ctx.lineTo(w * .78, h * .8); ctx.lineTo(w * .91, h * .65); ctx.stroke()
        } else if (k === "repeat_one" || k === "repeat_all") {
            ctx.beginPath(); ctx.moveTo(w * .2, h * .55); ctx.lineTo(w * .2, h * .3)
            ctx.lineTo(w * .8, h * .3); ctx.moveTo(w * .65, h * .15)
            ctx.lineTo(w * .8, h * .3); ctx.lineTo(w * .65, h * .45)
            ctx.moveTo(w * .8, h * .45); ctx.lineTo(w * .8, h * .7); ctx.lineTo(w * .2, h * .7)
            ctx.moveTo(w * .35, h * .55); ctx.lineTo(w * .2, h * .7); ctx.lineTo(w * .35, h * .85); ctx.stroke()
            if (k === "repeat_one") {
                ctx.font = "bold " + Math.round(h * .38) + "px sans-serif"
                ctx.textAlign = "center"; ctx.textBaseline = "middle"; ctx.fillText("1", w * .5, h * .51)
            }
        } else if (k === "shuffle") {
            ctx.beginPath(); ctx.moveTo(w * .12, h * .25); ctx.lineTo(w * .32, h * .25)
            ctx.lineTo(w * .68, h * .75); ctx.lineTo(w * .88, h * .75)
            ctx.moveTo(w * .12, h * .75); ctx.lineTo(w * .32, h * .75)
            ctx.lineTo(w * .68, h * .25); ctx.lineTo(w * .88, h * .25)
            ctx.moveTo(w * .75, h * .12); ctx.lineTo(w * .88, h * .25); ctx.lineTo(w * .75, h * .38)
            ctx.moveTo(w * .75, h * .62); ctx.lineTo(w * .88, h * .75); ctx.lineTo(w * .75, h * .88); ctx.stroke()
        } else if (k === "locate") {
            ctx.beginPath(); ctx.arc(w * .5, h * .5, w * .25, 0, Math.PI * 2)
            ctx.moveTo(w * .5, h * .1); ctx.lineTo(w * .5, h * .35)
            ctx.moveTo(w * .5, h * .65); ctx.lineTo(w * .5, h * .9)
            ctx.moveTo(w * .1, h * .5); ctx.lineTo(w * .35, h * .5)
            ctx.moveTo(w * .65, h * .5); ctx.lineTo(w * .9, h * .5); ctx.stroke()
        } else if (k === "close") {
            ctx.beginPath()
            ctx.moveTo(w * 0.28, h * 0.28)
            ctx.lineTo(w * 0.72, h * 0.72)
            ctx.moveTo(w * 0.72, h * 0.28)
            ctx.lineTo(w * 0.28, h * 0.72)
            ctx.stroke()
        } else if (k === "plus") {
            ctx.beginPath()
            ctx.moveTo(w * 0.5, h * 0.24)
            ctx.lineTo(w * 0.5, h * 0.76)
            ctx.moveTo(w * 0.24, h * 0.5)
            ctx.lineTo(w * 0.76, h * 0.5)
            ctx.stroke()
        } else if (k === "music") {
            ctx.beginPath()
            ctx.moveTo(w * 0.65, h * 0.2)
            ctx.lineTo(w * 0.65, h * 0.66)
            ctx.moveTo(w * 0.65, h * 0.26)
            ctx.lineTo(w * 0.85, h * 0.2)
            ctx.arc(w * 0.44, h * 0.7, w * 0.2, 0, Math.PI * 2)
            ctx.stroke()
        } else if (k === "search") {
            ctx.beginPath()
            ctx.arc(w * 0.42, h * 0.42, w * 0.24, 0, Math.PI * 2)
            ctx.moveTo(w * 0.6, h * 0.6)
            ctx.lineTo(w * 0.82, h * 0.82)
            ctx.stroke()
        } else if (k === "edit") {
            ctx.beginPath()
            ctx.moveTo(w * 0.22, h * 0.78)
            ctx.lineTo(w * 0.34, h * 0.76)
            ctx.lineTo(w * 0.76, h * 0.34)
            ctx.lineTo(w * 0.66, h * 0.24)
            ctx.lineTo(w * 0.24, h * 0.66)
            ctx.closePath()
            ctx.stroke()
        } else if (k === "trash") {
            ctx.beginPath()
            ctx.moveTo(w * 0.24, h * 0.32)
            ctx.lineTo(w * 0.76, h * 0.32)
            ctx.moveTo(w * 0.38, h * 0.32)
            ctx.lineTo(w * 0.38, h * 0.22)
            ctx.lineTo(w * 0.62, h * 0.22)
            ctx.lineTo(w * 0.62, h * 0.32)
            ctx.moveTo(w * 0.3, h * 0.32)
            ctx.lineTo(w * 0.34, h * 0.8)
            ctx.lineTo(w * 0.66, h * 0.8)
            ctx.lineTo(w * 0.7, h * 0.32)
            ctx.stroke()
        } else if (k === "more") {
            ctx.beginPath()
            ctx.arc(w * 0.25, h * 0.5, 1.5, 0, Math.PI * 2)
            ctx.arc(w * 0.5, h * 0.5, 1.5, 0, Math.PI * 2)
            ctx.arc(w * 0.75, h * 0.5, 1.5, 0, Math.PI * 2)
            ctx.fill()
        } else if (k === "move") {
            ctx.beginPath()
            ctx.moveTo(w * 0.22, h * 0.4)
            ctx.lineTo(w * 0.54, h * 0.4)
            ctx.lineTo(w * 0.54, h * 0.24)
            ctx.lineTo(w * 0.82, h * 0.5)
            ctx.lineTo(w * 0.54, h * 0.76)
            ctx.lineTo(w * 0.54, h * 0.6)
            ctx.lineTo(w * 0.22, h * 0.6)
            ctx.closePath()
            ctx.stroke()
        } else if (k === "volume" || k === "mute") {
            ctx.beginPath()
            ctx.moveTo(w * 0.2, h * 0.4)
            ctx.lineTo(w * 0.36, h * 0.4)
            ctx.lineTo(w * 0.55, h * 0.24)
            ctx.lineTo(w * 0.55, h * 0.76)
            ctx.lineTo(w * 0.36, h * 0.6)
            ctx.lineTo(w * 0.2, h * 0.6)
            ctx.closePath()
            ctx.fill()
            ctx.beginPath()
            if (k === "mute") {
                ctx.moveTo(w * .66, h * .35); ctx.lineTo(w * .9, h * .65)
                ctx.moveTo(w * .9, h * .35); ctx.lineTo(w * .66, h * .65)
            } else ctx.arc(w * 0.52, h * 0.5, w * 0.22, -Math.PI * 0.3, Math.PI * 0.3)
            ctx.stroke()
        } else if (k === "lyrics") {
            // Speech bubble with two text lines
            ctx.beginPath()
            ctx.moveTo(w * 0.2, h * 0.22); ctx.lineTo(w * 0.8, h * 0.22)
            ctx.lineTo(w * 0.8, h * 0.66); ctx.lineTo(w * 0.46, h * 0.66)
            ctx.lineTo(w * 0.3, h * 0.82); ctx.lineTo(w * 0.3, h * 0.66)
            ctx.lineTo(w * 0.2, h * 0.66); ctx.closePath()
            ctx.moveTo(w * 0.34, h * 0.38); ctx.lineTo(w * 0.66, h * 0.38)
            ctx.moveTo(w * 0.34, h * 0.52); ctx.lineTo(w * 0.54, h * 0.52)
            ctx.stroke()
        } else if (k === "queue" || k === "playlist") {
            // Three lines with a note: a list of music
            ctx.beginPath()
            ctx.moveTo(w * 0.14, h * 0.3); ctx.lineTo(w * 0.62, h * 0.3)
            ctx.moveTo(w * 0.14, h * 0.5); ctx.lineTo(w * 0.62, h * 0.5)
            ctx.moveTo(w * 0.14, h * 0.7); ctx.lineTo(w * 0.46, h * 0.7)
            ctx.moveTo(w * 0.82, h * 0.34); ctx.lineTo(w * 0.82, h * 0.7)
            ctx.moveTo(w * 0.82, h * 0.34); ctx.lineTo(w * 0.94, h * 0.4)
            ctx.stroke()
            ctx.beginPath(); ctx.arc(w * 0.72, h * 0.72, w * 0.1, 0, Math.PI * 2); ctx.fill()
        } else if (k === "home") {
            ctx.beginPath()
            ctx.moveTo(w * 0.16, h * 0.48); ctx.lineTo(w * 0.5, h * 0.2); ctx.lineTo(w * 0.84, h * 0.48)
            ctx.moveTo(w * 0.26, h * 0.42); ctx.lineTo(w * 0.26, h * 0.8)
            ctx.lineTo(w * 0.74, h * 0.8); ctx.lineTo(w * 0.74, h * 0.42)
            ctx.stroke()
        } else if (k === "settings") {
            ctx.beginPath()
            ctx.moveTo(w * 0.18, h * 0.3); ctx.lineTo(w * 0.82, h * 0.3)
            ctx.moveTo(w * 0.18, h * 0.7); ctx.lineTo(w * 0.82, h * 0.7)
            ctx.stroke()
            ctx.beginPath(); ctx.arc(w * 0.38, h * 0.3, w * 0.11, 0, Math.PI * 2); ctx.fill()
            ctx.beginPath(); ctx.arc(w * 0.64, h * 0.7, w * 0.11, 0, Math.PI * 2); ctx.fill()
        } else if (k === "extension") {
            // 2x2 grid of rounded squares
            for (const [x, y] of [[0.18, 0.18], [0.54, 0.18], [0.18, 0.54], [0.54, 0.54]]) {
                ctx.beginPath()
                ctx.roundedRect(w * x, h * y, w * 0.28, h * 0.28, 2, 2)
                ctx.stroke()
            }
        } else if (k === "cloud") {
            ctx.beginPath()
            ctx.moveTo(w * 0.28, h * 0.74)
            ctx.arc(w * 0.28, h * 0.58, w * 0.16, Math.PI * 0.5, Math.PI * 1.5)
            ctx.arc(w * 0.5, h * 0.4, w * 0.2, Math.PI * 1.05, Math.PI * 1.95)
            ctx.arc(w * 0.72, h * 0.58, w * 0.16, Math.PI * 1.5, Math.PI * 0.5)
            ctx.closePath()
            ctx.stroke()
        } else if (k === "chevron_down") {
            ctx.beginPath()
            ctx.moveTo(w * 0.28, h * 0.4); ctx.lineTo(w * 0.5, h * 0.62); ctx.lineTo(w * 0.72, h * 0.4)
            ctx.stroke()
        } else if (k === "audio_engine") {
            const xs = [0.25, 0.5, 0.75]
            const ys = [0.36, 0.64, 0.44]
            for (let i = 0; i < 3; ++i) {
                ctx.beginPath()
                ctx.moveTo(w * xs[i], h * 0.18); ctx.lineTo(w * xs[i], h * 0.82)
                ctx.stroke()
                ctx.beginPath()
                ctx.arc(w * xs[i], h * ys[i], w * 0.085, 0, Math.PI * 2)
                ctx.fill()
            }
        } else if (k === "dsp_rack") {
            const nodes = [[0.24, 0.26], [0.76, 0.5], [0.24, 0.74]]
            ctx.beginPath()
            ctx.moveTo(w * 0.33, h * 0.30); ctx.lineTo(w * 0.67, h * 0.46)
            ctx.moveTo(w * 0.67, h * 0.54); ctx.lineTo(w * 0.33, h * 0.70)
            ctx.stroke()
            for (const [nx, ny] of nodes) {
                ctx.beginPath()
                ctx.arc(w * nx, h * ny, w * 0.10, 0, Math.PI * 2)
                ctx.stroke()
            }
        } else if (k === "signal_path") {
            ctx.beginPath()
            ctx.moveTo(w * 0.12, h * 0.54)
            ctx.lineTo(w * 0.30, h * 0.54)
            ctx.lineTo(w * 0.42, h * 0.24)
            ctx.lineTo(w * 0.58, h * 0.76)
            ctx.lineTo(w * 0.70, h * 0.44)
            ctx.lineTo(w * 0.88, h * 0.44)
            ctx.stroke()
        } else if (k === "replay_gain") {
            ctx.beginPath()
            ctx.arc(w * 0.5, h * 0.64, w * 0.34, Math.PI, 0)
            ctx.stroke()
            ctx.beginPath()
            ctx.moveTo(w * 0.5, h * 0.64); ctx.lineTo(w * 0.69, h * 0.42)
            ctx.stroke()
            ctx.beginPath()
            ctx.arc(w * 0.5, h * 0.64, w * 0.06, 0, Math.PI * 2)
            ctx.fill()
        } else if (k === "playback_rate") {
            ctx.beginPath()
            ctx.moveTo(w * 0.18, h * 0.28); ctx.lineTo(w * 0.48, h * 0.5); ctx.lineTo(w * 0.18, h * 0.72)
            ctx.moveTo(w * 0.52, h * 0.28); ctx.lineTo(w * 0.82, h * 0.5); ctx.lineTo(w * 0.52, h * 0.72)
            ctx.stroke()
        } else if (k === "stereo_field") {
            for (const baseY of [0.3, 0.5, 0.7]) {
                ctx.beginPath()
                ctx.moveTo(w * 0.16, h * baseY)
                ctx.quadraticCurveTo(w * 0.33, h * (baseY - 0.1), w * 0.5, h * baseY)
                ctx.quadraticCurveTo(w * 0.67, h * (baseY + 0.1), w * 0.84, h * baseY)
                ctx.stroke()
            }
        } else if (k === "channel_matrix") {
            ctx.beginPath()
            ctx.moveTo(w * 0.18, h * 0.32); ctx.lineTo(w * 0.38, h * 0.32)
            ctx.lineTo(w * 0.62, h * 0.68); ctx.lineTo(w * 0.82, h * 0.68)
            ctx.moveTo(w * 0.18, h * 0.68); ctx.lineTo(w * 0.38, h * 0.68)
            ctx.lineTo(w * 0.62, h * 0.32); ctx.lineTo(w * 0.82, h * 0.32)
            ctx.stroke()
        } else if (k === "convolution") {
            ctx.beginPath()
            ctx.moveTo(w * 0.16, h * 0.78); ctx.lineTo(w * 0.84, h * 0.78)
            ctx.moveTo(w * 0.28, h * 0.78); ctx.lineTo(w * 0.28, h * 0.24)
            ctx.moveTo(w * 0.50, h * 0.78); ctx.lineTo(w * 0.50, h * 0.38)
            ctx.moveTo(w * 0.72, h * 0.78); ctx.lineTo(w * 0.72, h * 0.54)
            ctx.stroke()
        } else if (k === "drag_handle") {
            for (const x of [0.38, 0.62]) {
                for (const y of [0.28, 0.50, 0.72]) {
                    ctx.beginPath()
                    ctx.arc(w * x, h * y, Math.max(1.2, w * 0.065), 0, Math.PI * 2)
                    ctx.fill()
                }
            }
        } else if (k === "arrow_up") {
            ctx.beginPath()
            ctx.moveTo(w * 0.5, h * 0.24); ctx.lineTo(w * 0.5, h * 0.78)
            ctx.moveTo(w * 0.28, h * 0.44); ctx.lineTo(w * 0.5, h * 0.22); ctx.lineTo(w * 0.72, h * 0.44)
            ctx.stroke()
        } else if (k === "arrow_down") {
            ctx.beginPath()
            ctx.moveTo(w * 0.5, h * 0.22); ctx.lineTo(w * 0.5, h * 0.76)
            ctx.moveTo(w * 0.28, h * 0.56); ctx.lineTo(w * 0.5, h * 0.78); ctx.lineTo(w * 0.72, h * 0.56)
            ctx.stroke()
        } else if (k === "reset") {
            ctx.beginPath()
            ctx.arc(w * 0.5, h * 0.52, w * 0.28, Math.PI * 1.15, Math.PI * 2.85)
            ctx.stroke()
            ctx.beginPath()
            ctx.moveTo(w * 0.24, h * 0.24); ctx.lineTo(w * 0.24, h * 0.44); ctx.lineTo(w * 0.44, h * 0.44)
            ctx.stroke()
        } else if (k === "navidrome") {
            ctx.beginPath(); ctx.arc(w * 0.5, h * 0.5, w * 0.34, 0, Math.PI * 2); ctx.stroke()
            ctx.beginPath(); ctx.arc(w * 0.5, h * 0.5, w * 0.14, 0, Math.PI * 2); ctx.stroke()
            ctx.beginPath(); ctx.arc(w * 0.5, h * 0.5, w * 0.04, 0, Math.PI * 2); ctx.fill()
        } else if (k === "heart" || k === "heart_filled") {
            ctx.beginPath()
            ctx.moveTo(w * 0.5, h * 0.80)
            ctx.bezierCurveTo(w * 0.16, h * 0.58, w * 0.14, h * 0.28, w * 0.34, h * 0.24)
            ctx.bezierCurveTo(w * 0.44, h * 0.22, w * 0.5, h * 0.31, w * 0.5, h * 0.36)
            ctx.bezierCurveTo(w * 0.5, h * 0.31, w * 0.56, h * 0.22, w * 0.66, h * 0.24)
            ctx.bezierCurveTo(w * 0.86, h * 0.28, w * 0.84, h * 0.58, w * 0.5, h * 0.80)
            if (k === "heart_filled") ctx.fill()
            else ctx.stroke()
        } else {
            ctx.beginPath()
            ctx.arc(w / 2, h / 2, 2, 0, Math.PI * 2)
            ctx.fill()
        }
    }
}
