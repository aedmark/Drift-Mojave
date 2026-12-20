import QtQuick
import Drift

// Interactive 3-band EQ frequency-response graph matching JUCE ThreeBandEqProcessor:
// low shelf 110 Hz (Q=0.707), mid peak 1000 Hz (Q=1.2), high shelf 8000 Hz (Q=0.707).
Item {
    id: root

    property real lowDb: 0.0
    property real midDb: 0.0
    property real highDb: 0.0
    property bool interactive: true
    property bool eqEnabled: true

    signal bandPreviewed(string key, real value)
    signal bandCommitted(string key, real value)

    readonly property real minFreq: 20.0
    readonly property real maxFreq: 20000.0
    readonly property real minDb: -12.0
    readonly property real maxDb: 12.0
    readonly property real sampleRate: 48000.0
    readonly property real padL: 24
    readonly property real padR: 8
    readonly property real padT: 8
    readonly property real padB: 16

    readonly property var bands: [
        { key: "low", label: "Low", freq: 110.0, q: 0.707, db: root.lowDb },
        { key: "mid", label: "Mid", freq: 1000.0, q: 1.2, db: root.midDb },
        { key: "high", label: "High", freq: 8000.0, q: 0.707, db: root.highDb }
    ]

    property int activeBand: -1
    property int hoverBand: -1
    property real dragDb: 0.0

    implicitWidth: 240
    implicitHeight: 96
    opacity: eqEnabled ? 1.0 : 0.45

    function plotW(): real { return Math.max(1, width - padL - padR) }
    function plotH(): real { return Math.max(1, height - padT - padB) }

    function freqToX(freq): real {
        const t = Math.log(freq / minFreq) / Math.log(maxFreq / minFreq)
        return padL + t * plotW()
    }

    function dbToY(db): real {
        const t = (maxDb - db) / (maxDb - minDb)
        return padT + t * plotH()
    }

    function yToDb(y): real {
        const t = (y - padT) / plotH()
        let db = maxDb - t * (maxDb - minDb)
        db = Math.max(minDb, Math.min(maxDb, db))
        if (Math.abs(db) < 0.4)
            db = 0.0
        return Math.round(db * 10.0) / 10.0
    }

    function biquadMagDb(b0, b1, b2, a0, a1, a2, w): real {
        const cw = Math.cos(w)
        const sw = Math.sin(w)
        const c2 = Math.cos(2.0 * w)
        const s2 = Math.sin(2.0 * w)
        const nr = b0 + b1 * cw + b2 * c2
        const ni = -(b1 * sw + b2 * s2)
        const dr = a0 + a1 * cw + a2 * c2
        const di = -(a1 * sw + a2 * s2)
        const num = nr * nr + ni * ni
        const den = Math.max(1e-18, dr * dr + di * di)
        return 10.0 * Math.log(num / den) / Math.LN10
    }

    function shelfLowDb(freq, f0, q, gainDb): real {
        if (Math.abs(gainDb) < 1e-4)
            return 0.0
        const A = Math.pow(10.0, gainDb / 40.0)
        const w0 = 2.0 * Math.PI * f0 / sampleRate
        const cosw = Math.cos(w0)
        const sinw = Math.sin(w0)
        const alpha = sinw / (2.0 * q)
        const twoSqrtA = 2.0 * Math.sqrt(A) * alpha
        const b0 = A * ((A + 1.0) - (A - 1.0) * cosw + twoSqrtA)
        const b1 = 2.0 * A * ((A - 1.0) - (A + 1.0) * cosw)
        const b2 = A * ((A + 1.0) - (A - 1.0) * cosw - twoSqrtA)
        const a0 = (A + 1.0) + (A - 1.0) * cosw + twoSqrtA
        const a1 = -2.0 * ((A - 1.0) + (A + 1.0) * cosw)
        const a2 = (A + 1.0) + (A - 1.0) * cosw - twoSqrtA
        return biquadMagDb(b0, b1, b2, a0, a1, a2, 2.0 * Math.PI * freq / sampleRate)
    }

    function shelfHighDb(freq, f0, q, gainDb): real {
        if (Math.abs(gainDb) < 1e-4)
            return 0.0
        const A = Math.pow(10.0, gainDb / 40.0)
        const w0 = 2.0 * Math.PI * f0 / sampleRate
        const cosw = Math.cos(w0)
        const sinw = Math.sin(w0)
        const alpha = sinw / (2.0 * q)
        const twoSqrtA = 2.0 * Math.sqrt(A) * alpha
        const b0 = A * ((A + 1.0) + (A - 1.0) * cosw + twoSqrtA)
        const b1 = -2.0 * A * ((A - 1.0) + (A + 1.0) * cosw)
        const b2 = A * ((A + 1.0) + (A - 1.0) * cosw - twoSqrtA)
        const a0 = (A + 1.0) - (A - 1.0) * cosw + twoSqrtA
        const a1 = 2.0 * ((A - 1.0) - (A + 1.0) * cosw)
        const a2 = (A + 1.0) - (A - 1.0) * cosw - twoSqrtA
        return biquadMagDb(b0, b1, b2, a0, a1, a2, 2.0 * Math.PI * freq / sampleRate)
    }

    function peakDb(freq, f0, q, gainDb): real {
        if (Math.abs(gainDb) < 1e-4)
            return 0.0
        const A = Math.pow(10.0, gainDb / 40.0)
        const w0 = 2.0 * Math.PI * f0 / sampleRate
        const cosw = Math.cos(w0)
        const sinw = Math.sin(w0)
        const alpha = sinw / (2.0 * q)
        const b0 = 1.0 + alpha * A
        const b1 = -2.0 * cosw
        const b2 = 1.0 - alpha * A
        const a0 = 1.0 + alpha / A
        const a1 = -2.0 * cosw
        const a2 = 1.0 - alpha / A
        return biquadMagDb(b0, b1, b2, a0, a1, a2, 2.0 * Math.PI * freq / sampleRate)
    }

    function totalDbAt(freq): real {
        const l = activeBand === 0 ? dragDb : lowDb
        const m = activeBand === 1 ? dragDb : midDb
        const h = activeBand === 2 ? dragDb : highDb
        return shelfLowDb(freq, 110.0, 0.707, l)
             + peakDb(freq, 1000.0, 1.2, m)
             + shelfHighDb(freq, 8000.0, 0.707, h)
    }

    function bandDb(index): real {
        if (activeBand === index)
            return dragDb
        return index === 0 ? lowDb : (index === 1 ? midDb : highDb)
    }

    function hitBand(mx, my): int {
        let best = -1
        let bestDist = 18.0
        for (let i = 0; i < bands.length; ++i) {
            const dx = mx - freqToX(bands[i].freq)
            const dy = my - dbToY(bandDb(i))
            const dist = Math.sqrt(dx * dx + dy * dy)
            if (dist < bestDist) {
                bestDist = dist
                best = i
            }
        }
        return best
    }

    onLowDbChanged: canvas.requestPaint()
    onMidDbChanged: canvas.requestPaint()
    onHighDbChanged: canvas.requestPaint()
    onActiveBandChanged: canvas.requestPaint()
    onHoverBandChanged: canvas.requestPaint()
    onDragDbChanged: canvas.requestPaint()
    onWidthChanged: canvas.requestPaint()
    onHeightChanged: canvas.requestPaint()

    Rectangle {
        anchors.fill: parent
        radius: Theme.radiusSm
        color: Theme.c.timelineToolbar.background
        border.width: 1
        border.color: Theme.c.timelineToolbar.border
    }

    Canvas {
        id: canvas
        anchors.fill: parent

        onPaint: {
            const ctx = getContext("2d")
            ctx.clearRect(0, 0, width, height)

            const gridColor = Theme.c.timelineToolbar.border
            const labelColor = Theme.c.audioEffectsInspector.foregroundMuted
            const curveColor = Theme.c.mixerStripToggle.activeForeground
            const fillBase = Theme.c.mixerStripToggle.activeBorder

            const w = root.plotW()
            const zeroY = root.dbToY(0.0)

            // Horizontal dB gridlines (-12, 0, +12)
            ctx.font = "9px " + Theme.fontFamily
            ctx.textAlign = "right"
            ctx.textBaseline = "middle"
            const dbMarks = [12, 0, -12]
            for (let di = 0; di < dbMarks.length; ++di) {
                const db = dbMarks[di]
                const y = Math.round(root.dbToY(db)) + 0.5
                ctx.beginPath()
                ctx.strokeStyle = gridColor
                ctx.globalAlpha = db === 0 ? 0.85 : 0.4
                ctx.lineWidth = 1
                ctx.moveTo(root.padL, y)
                ctx.lineTo(root.width - root.padR, y)
                ctx.stroke()

                ctx.globalAlpha = 0.8
                ctx.fillStyle = labelColor
                ctx.fillText(db > 0 ? "+" + db : "" + db, root.padL - 4, y)
            }

            // Vertical log-frequency gridlines (100, 1k, 10k)
            ctx.textAlign = "center"
            ctx.textBaseline = "top"
            const freqMarks = [
                { f: 100, lbl: "100" },
                { f: 1000, lbl: "1k" },
                { f: 10000, lbl: "10k" }
            ]
            for (let fi = 0; fi < freqMarks.length; ++fi) {
                const x = Math.round(root.freqToX(freqMarks[fi].f)) + 0.5
                ctx.beginPath()
                ctx.strokeStyle = gridColor
                ctx.globalAlpha = 0.35
                ctx.lineWidth = 1
                ctx.moveTo(x, root.padT)
                ctx.lineTo(x, root.height - root.padB)
                ctx.stroke()

                ctx.globalAlpha = 0.8
                ctx.fillStyle = labelColor
                ctx.fillText(freqMarks[fi].lbl, x, root.height - root.padB + 3)
            }

            // Response curve fill + stroke
            const steps = Math.max(48, Math.floor(w / 2))
            ctx.beginPath()
            for (let s = 0; s <= steps; ++s) {
                const t = s / steps
                const freq = root.minFreq * Math.pow(root.maxFreq / root.minFreq, t)
                const x = root.padL + t * w
                const clampedDb = Math.max(root.minDb - 1.5, Math.min(root.maxDb + 1.5, root.totalDbAt(freq)))
                const y = Math.max(root.padT, Math.min(root.height - root.padB, root.dbToY(clampedDb)))
                if (s === 0)
                    ctx.moveTo(x, y)
                else
                    ctx.lineTo(x, y)
            }
            ctx.globalAlpha = 1.0
            ctx.strokeStyle = curveColor
            ctx.lineWidth = 1.75
            ctx.stroke()

            ctx.lineTo(root.padL + w, zeroY)
            ctx.lineTo(root.padL, zeroY)
            ctx.closePath()
            ctx.globalAlpha = 0.22
            ctx.fillStyle = fillBase
            ctx.fill()

            // Interactive band handles
            ctx.globalAlpha = 1.0
            for (let bi = 0; bi < root.bands.length; ++bi) {
                const bx = root.freqToX(root.bands[bi].freq)
                const by = root.dbToY(root.bandDb(bi))
                const hot = (root.activeBand === bi || root.hoverBand === bi)
                ctx.beginPath()
                ctx.arc(bx, by, hot ? 5.0 : 3.5, 0, Math.PI * 2)
                ctx.fillStyle = hot ? curveColor : Theme.c.timelineToolbar.background
                ctx.fill()
                ctx.lineWidth = 1.5
                ctx.strokeStyle = curveColor
                ctx.stroke()

                if (root.activeBand === bi) {
                    const val = root.dragDb
                    const txt = (val > 0 ? "+" : "") + val.toFixed(1) + " dB"
                    ctx.font = "bold 9px " + Theme.fontFamily
                    ctx.fillStyle = curveColor
                    ctx.textAlign = bi === 0 ? "left" : (bi === 2 ? "right" : "center")
                    ctx.textBaseline = by > root.padT + 14 ? "bottom" : "top"
                    ctx.fillText(txt, bx, by > root.padT + 14 ? by - 7 : by + 7)
                }
            }
        }
    }

    MouseArea {
        anchors.fill: parent
        enabled: root.interactive && root.eqEnabled
        hoverEnabled: true
        cursorShape: (root.activeBand >= 0 || root.hoverBand >= 0) ? Qt.SizeVerCursor : Qt.ArrowCursor

        onPositionChanged: (mouse) => {
            if (root.activeBand >= 0) {
                const db = root.yToDb(mouse.y)
                if (Math.abs(db - root.dragDb) > 1e-3) {
                    root.dragDb = db
                    root.bandPreviewed(root.bands[root.activeBand].key, db)
                }
            } else {
                root.hoverBand = root.hitBand(mouse.x, mouse.y)
            }
        }

        onExited: {
            if (root.activeBand < 0)
                root.hoverBand = -1
        }

        onPressed: (mouse) => {
            const idx = root.hitBand(mouse.x, mouse.y)
            if (idx >= 0) {
                root.activeBand = idx
                root.dragDb = root.bandDb(idx)
            }
        }

        onReleased: {
            if (root.activeBand >= 0) {
                const key = root.bands[root.activeBand].key
                const val = root.dragDb
                root.activeBand = -1
                root.bandCommitted(key, val)
            }
        }

        onDoubleClicked: (mouse) => {
            const idx = root.hitBand(mouse.x, mouse.y)
            if (idx >= 0) {
                root.activeBand = -1
                root.bandCommitted(root.bands[idx].key, 0.0)
            }
        }
    }
}
