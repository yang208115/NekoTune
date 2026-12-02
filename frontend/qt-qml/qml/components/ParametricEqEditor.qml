pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id: editor
    required property var controller
    required property var translator
    required property var parameters
    required property var presets
    property bool eqEnabled: false
    property var builtinPresets: []
    required property int sampleRate
    property string builtinCategory: "all"
    property var standardFrequencies: [20, 25, 31, 40, 50, 63, 80, 100, 125, 160, 200, 250, 315, 400, 500, 630, 800, 1000, 1250, 1600, 2000, 2500, 3150, 4000, 5000, 6300, 8000, 10000, 12500, 16000, 20000]
    readonly property var tenBandFrequencies: [31, 63, 125, 250, 500, 1000, 2000, 4000, 8000, 16000]
    readonly property var tenBandIndicesIn31: [2, 5, 8, 11, 14, 17, 20, 23, 26, 29]
    readonly property int maxBands: 31
    readonly property real topFrequency: Math.max(20.01, Math.min(20000, (sampleRate || 48000) * .499))

    readonly property var working: draft || parameters || ({bands: [], preamp_db: 0, auto_headroom: true})
    readonly property var selected: working.bands && selectedBand >= 0 && selectedBand < working.bands.length ? working.bands[selectedBand] : null
    readonly property var curve: visible && controller ? controller.equalizerResponse(working, sampleRate || 48000) : []
    readonly property var types: ["peaking", "low_shelf", "high_shelf", "low_pass", "high_pass", "notch"]

    // Unified preset model: saved presets + filtered builtin presets
    readonly property var unifiedPresets: {
        const list = []
        const savedList = presets || []
        const builtins = builtinPresets || []
        if (builtinCategory === "all" || builtinCategory === "saved") {
            for (let i = 0; i < savedList.length; ++i) {
                const p = savedList[i]
                if (p && p.name)
                    list.push({kind: "saved", id: p.name, label: "★ " + p.name, data: p})
            }
        }
        if (builtinCategory !== "saved") {
            for (let i = 0; i < builtins.length; ++i) {
                const b = builtins[i]
                if (b && (builtinCategory === "all" || b.category === builtinCategory))
                    list.push({kind: "builtin", id: b.id, label: builtinPresetLabel(b.id), data: b})
            }
        }
        return list
    }

    // View mode: "graphic10" | "graphic31" | "parametric"
    property string viewMode: "graphic10"
    property bool userChoseMode: false
    property var draft: null
    property var dragStart: null
    property bool previewSent: false
    property bool pending: false
    property int revision: 0
    property var commitCallbacks: ({})
    property int selectedBand: 0
    property int contextBand: -1
    property int activeSlot: 0
    property string activePresetLabel: ""
    property string activePresetKey: ""
    property var presetBaseBands: null
    property real simpleToneIntensity: 1.0
    property bool bypassHeld: false
    property bool chainExpanded: false
    property var slots: [null, null]
    property var undoStacks: [[], []]
    property var redoStacks: [[], []]
    property var beforeImport
    property string deletePresetName: ""
    property string errorText: ""
    property bool sliderDragging: false
    property var sliderDragStart: null
    property bool saveBusy: false
    property string saveErrorText: ""

    spacing: Theme.spaceSm

    function t(key) { return translator.text(key, translator.language) }
    function hasList(value) {
        return Boolean(value && typeof value !== "string" && typeof value.length === "number" && value.length > 0)
    }
    function copy(value) { return JSON.parse(JSON.stringify(value)) }
    function same(left, right) { return JSON.stringify(left) === JSON.stringify(right) }
    function formatDecimal(value, maxDecimals) {
        const n = Number(value)
        if (!Number.isFinite(n))
            return "0"
        const rounded = Number(n.toFixed(maxDecimals))
        return Object.is(rounded, -0) || rounded === 0 ? "0" : String(rounded)
    }
    function formatFrequency(hz) {
        const n = Number(hz)
        if (!Number.isFinite(n))
            return "0 Hz"
        return n < 1000 ? formatDecimal(n, 1) + " Hz" : formatDecimal(n / 1000, 2) + " kHz"
    }
    function formatGain(db) {
        const n = Number(db)
        if (!Number.isFinite(n))
            return "0.0 dB"
        const rounded = Number(n.toFixed(1))
        const fixed = (Object.is(rounded, -0) ? 0 : rounded).toFixed(1)
        return (rounded > 0 ? "+" : "") + fixed + " dB"
    }
    function autoEnableIfNeeded() {
        if (!eqEnabled && controller)
            controller.setEqualizer({enabled: true, mode: "parametric"})
    }

    function isFlatBands(bands) {
        if (!bands || !bands.length)
            return true
        for (let i = 0; i < bands.length; ++i) {
            const b = bands[i]
            if (!b || b.type !== "peaking" || Math.abs(Number(b.gain_db || 0)) > 1e-4)
                return false
        }
        return true
    }

    function matchesFrequencies(bands, freqs) {
        if (!bands || bands.length !== freqs.length)
            return false
        for (let i = 0; i < freqs.length; ++i) {
            const b = bands[i]
            if (!b || b.type !== "peaking")
                return false
            const expected = Math.min(Number(freqs[i]), topFrequency)
            if (Math.abs(Number(b.frequency_hz) - expected) > Math.max(2, expected * 0.03))
                return false
        }
        return true
    }

    function detectViewMode(bands) {
        if (!bands || bands.length === 0)
            return "parametric"
        if (matchesFrequencies(bands, tenBandFrequencies))
            return "graphic10"
        if (matchesFrequencies(bands, standardFrequencies))
            return isFlatBands(bands) ? "graphic10" : "graphic31"
        return "parametric"
    }

    function buildGraphic10FromBands(bands) {
        const rate = sampleRate || 48000
        const result = []
        if (matchesFrequencies(bands, tenBandFrequencies))
            return copy(bands)
        if (matchesFrequencies(bands, standardFrequencies)) {
            for (let i = 0; i < tenBandFrequencies.length; ++i) {
                const hz = Number(tenBandFrequencies[i])
                const src = bands[tenBandIndicesIn31[i]]
                result.push({
                    type: "peaking",
                    frequency_hz: Math.min(hz, topFrequency),
                    q: 1.41,
                    gain_db: src ? Number(src.gain_db || 0) : 0,
                    enabled: hz * 2 < rate
                })
            }
            return result
        }
        for (let i = 0; i < tenBandFrequencies.length; ++i) {
            const hz = Number(tenBandFrequencies[i])
            result.push({
                type: "peaking",
                frequency_hz: Math.min(hz, topFrequency),
                q: 1.41,
                gain_db: 0,
                enabled: hz * 2 < rate
            })
        }
        return result
    }

    function buildGraphic31FromBands(bands) {
        const rate = sampleRate || 48000
        if (matchesFrequencies(bands, standardFrequencies))
            return copy(bands)
        const result = []
        if (matchesFrequencies(bands, tenBandFrequencies)) {
            for (let i = 0; i < standardFrequencies.length; ++i) {
                const hz = Number(standardFrequencies[i])
                let gain = 0
                if (hz <= tenBandFrequencies[0]) {
                    gain = Number(bands[0].gain_db || 0)
                } else if (hz >= tenBandFrequencies[tenBandFrequencies.length - 1]) {
                    gain = Number(bands[bands.length - 1].gain_db || 0)
                } else {
                    for (let j = 0; j + 1 < tenBandFrequencies.length; ++j) {
                        const lo = tenBandFrequencies[j], hi = tenBandFrequencies[j + 1]
                        if (lo <= hz && hz <= hi) {
                            const frac = Math.log(hz / lo) / Math.log(hi / lo)
                            gain = Number(bands[j].gain_db || 0) * (1 - frac) + Number(bands[j + 1].gain_db || 0) * frac
                            break
                        }
                    }
                }
                gain = Math.round(Math.max(-12, Math.min(12, gain)) * 10) / 10
                result.push({
                    type: "peaking",
                    frequency_hz: Math.min(hz, topFrequency),
                    q: 4.32,
                    gain_db: Object.is(gain, -0) ? 0 : gain,
                    enabled: hz * 2 < rate
                })
            }
            return result
        }
        for (let i = 0; i < standardFrequencies.length; ++i) {
            const hz = Number(standardFrequencies[i])
            result.push({
                type: "peaking",
                frequency_hz: Math.min(hz, topFrequency),
                q: 4.32,
                gain_db: 0,
                enabled: hz * 2 < rate
            })
        }
        return result
    }

    function buildFiveBandStarter() {
        return [
            {type: "low_shelf", frequency_hz: 80, q: 0.71, gain_db: 0, enabled: true},
            {type: "peaking", frequency_hz: 250, q: 1.2, gain_db: 0, enabled: true},
            {type: "peaking", frequency_hz: 1000, q: 1.41, gain_db: 0, enabled: true},
            {type: "peaking", frequency_hz: 4000, q: 1.41, gain_db: 0, enabled: true},
            {type: "high_shelf", frequency_hz: Math.min(10000, topFrequency), q: 0.71, gain_db: 0, enabled: true}
        ]
    }

    readonly property var graphicDisplayBands: {
        const b = working.bands || []
        if (viewMode === "graphic10")
            return buildGraphic10FromBands(b)
        if (viewMode === "graphic31")
            return buildGraphic31FromBands(b)
        return b
    }

    function switchViewMode(mode) {
        if (viewMode === mode)
            return
        userChoseMode = true
        viewMode = mode
        const bands = working.bands || []
        if (mode === "graphic10") {
            if (!matchesFrequencies(bands, tenBandFrequencies)) {
                const next = copy(working)
                next.bands = buildGraphic10FromBands(bands)
                selectedBand = 0
                edit(next)
            }
        } else if (mode === "graphic31") {
            if (!matchesFrequencies(bands, standardFrequencies)) {
                const next = copy(working)
                next.bands = buildGraphic31FromBands(bands)
                selectedBand = 0
                edit(next)
            }
        } else if (mode === "parametric") {
            if (isFlatBands(bands) && (matchesFrequencies(bands, tenBandFrequencies) || matchesFrequencies(bands, standardFrequencies) || bands.length === 0)) {
                const next = copy(working)
                next.bands = buildFiveBandStarter()
                selectedBand = 2
                edit(next)
            }
        }
    }

    function submit(next, done) {
        const rev = ++revision
        draft = next
        if (done) {
            const nextMap = Object.assign({}, commitCallbacks)
            nextMap[rev] = done
            commitCallbacks = nextMap
        }
        pending = true
        errorText = ""
        controller.editParametricEqualizer(rev, next)
    }
    function remember(before) {
        const slot = activeSlot
        const nextUndo = undoStacks.slice()
        const nextRedo = redoStacks.slice()
        nextUndo[slot] = nextUndo[slot].concat([before]).slice(-40)
        nextRedo[slot] = []
        undoStacks = nextUndo
        redoStacks = nextRedo
    }
    function edit(next) {
        const before = copy(working)
        if (!same(before, next))
            submit(next, () => editor.remember(before))
    }
    function editBand(key, value) {
        if (!selected)
            return
        autoEnableIfNeeded()
        clearActivePreset()
        let next = copy(working)
        next.bands[selectedBand][key] = value
        edit(next)
    }
    function clearActivePreset() {
        activePresetLabel = ""
        activePresetKey = ""
        presetBaseBands = null
        simpleToneIntensity = 1.0
    }
    function nudgeGain(delta) {
        if (!selected || !plot.hasGain(selected.type))
            return
        const clamped = Math.max(-12, Math.min(12, Math.round((Number(selected.gain_db) + delta) * 100) / 100))
        editBand("gain_db", clamped)
    }
    function resetBandAt(index) {
        if (!working.bands || index < 0 || index >= working.bands.length)
            return
        clearActivePreset()
        let next = copy(working)
        next.bands[index].gain_db = 0
        next.bands[index].enabled = true
        edit(next)
    }
    function resetSelectedBand() {
        resetBandAt(selectedBand)
    }
    function resetAllGains() {
        if (!working.bands.length)
            return
        clearActivePreset()
        activePresetLabel = t("audio_eq_flat")
        let next = copy(working)
        for (let i = 0; i < next.bands.length; ++i)
            next.bands[i].gain_db = 0
        next.preamp_db = 0
        edit(next)
    }
    function resetFiveBands() {
        userChoseMode = true
        viewMode = "parametric"
        clearActivePreset()
        activePresetLabel = t("audio_eq_flat")
        let next = copy(working)
        next.bands = buildFiveBandStarter()
        selectedBand = 2
        edit(next)
    }
    function resetStandardBands() {
        const rate = sampleRate || 48000
        let next = copy(working)
        const nextBands = []
        const count = Math.min(standardFrequencies.length, maxBands)
        for (let i = 0; i < count; ++i) {
            const hz = Number(standardFrequencies[i])
            nextBands.push({
                type: "peaking",
                frequency_hz: Math.min(hz, topFrequency),
                q: 4.32,
                gain_db: 0,
                enabled: hz * 2 < rate
            })
        }
        next.bands = nextBands
        selectedBand = 0
        clearActivePreset()
        activePresetLabel = t("audio_eq_flat")
        edit(next)
    }
    function beginBypassHold() {
        if (!controller || !eqEnabled || dragStart)
            return
        bypassHeld = true
        controller.previewParametricEqualizer({preamp_db: 0, auto_headroom: false, bands: []})
        bypassTimer.start()
    }
    function endBypassHold() {
        if (!bypassHeld)
            return
        bypassHeld = false
        bypassTimer.stop()
        if (controller)
            controller.previewParametricEqualizer(working)
    }
    function builtinPresetLabel(id) {
        if (id === "flat" || id === "bass" || id === "vocal" || id === "bright")
            return t("audio_eq_" + id)
        return t("audio_eq_preset_" + id)
    }
    function scaleBandsByIntensity(baseBands, intensity) {
        const factor = Math.max(0.5, Math.min(1.5, Number(intensity) || 1.0))
        const result = []
        for (let i = 0; i < baseBands.length; ++i) {
            const b = copy(baseBands[i])
            if (plot.hasGain(b.type)) {
                const scaled = Math.round(Number(b.gain_db || 0) * factor * 10) / 10
                b.gain_db = Math.max(-12, Math.min(12, Object.is(scaled, -0) ? 0 : scaled))
            }
            result.push(b)
        }
        return result
    }
    function applyIntensity(intensity, commitChange) {
        if (!presetBaseBands || !presetBaseBands.length)
            return
        autoEnableIfNeeded()
        const safeIntensity = Math.max(0.5, Math.min(1.5, Math.round(intensity * 100) / 100))
        simpleToneIntensity = safeIntensity
        const next = copy(working)
        next.bands = scaleBandsByIntensity(presetBaseBands, safeIntensity)
        if (commitChange) {
            if (sliderDragStart && !same(sliderDragStart, next))
                submit(next, () => editor.remember(sliderDragStart))
            else if (!sliderDragStart)
                edit(next)
        } else {
            draft = next
            if (!sliderPreviewTimer.running)
                sliderPreviewTimer.start()
        }
    }
    function applyUnifiedPreset(entry) {
        if (!entry)
            return
        if (entry.kind === "saved") {
            const preset = entry.data
            autoEnableIfNeeded()
            const nextBands = copy(preset.bands || [])
            const next = {
                bands: nextBands,
                preamp_db: Number(preset.preamp_db || 0),
                auto_headroom: Number(preset.preamp_db || 0) === 0 ? (working.auto_headroom !== false) : false
            }
            userChoseMode = true
            viewMode = detectViewMode(nextBands)
            selectedBand = 0
            activePresetLabel = preset.name
            activePresetKey = "saved:" + preset.name
            presetBaseBands = isFlatBands(nextBands) ? null : copy(nextBands)
            simpleToneIntensity = 1.0
            edit(next)
            return
        }
        applyBuiltinPreset(entry.data)
    }
    function applyBuiltinPreset(preset) {
        if (!preset)
            return
        const rate = sampleRate || 48000
        let nextBands = []
        let targetMode = viewMode
        if (hasList(preset.bands)) {
            const count = Math.min(preset.bands.length, maxBands)
            for (let i = 0; i < count; ++i) {
                const band = preset.bands[i]
                nextBands.push({
                    type: String(band.type),
                    frequency_hz: Math.min(Number(band.frequency_hz), topFrequency),
                    q: Number(band.q),
                    gain_db: Number(band.gain_db),
                    enabled: Boolean(band.enabled)
                })
            }
            targetMode = "parametric"
        } else if (hasList(preset.gains)) {
            if (preset.category === "style" && viewMode === "graphic10" && preset.gains.length >= standardFrequencies.length) {
                for (let i = 0; i < tenBandFrequencies.length; ++i) {
                    const hz = Number(tenBandFrequencies[i])
                    const g = Number(preset.gains[tenBandIndicesIn31[i]] || 0)
                    nextBands.push({
                        type: "peaking",
                        frequency_hz: Math.min(hz, topFrequency),
                        q: 1.41,
                        gain_db: Math.max(-12, Math.min(12, Math.round(g * 10) / 10)),
                        enabled: hz * 2 < rate
                    })
                }
                targetMode = "graphic10"
            } else {
                const count = Math.min(preset.gains.length, standardFrequencies.length, maxBands)
                for (let i = 0; i < count; ++i) {
                    const hz = Number(standardFrequencies[i])
                    nextBands.push({
                        type: "peaking",
                        frequency_hz: Math.min(hz, topFrequency),
                        q: 4.32,
                        gain_db: Number(preset.gains[i]),
                        enabled: hz * 2 < rate
                    })
                }
                if (preset.id === "flat") {
                    if (viewMode === "graphic10") {
                        nextBands = buildGraphic10FromBands(nextBands)
                        targetMode = "graphic10"
                    } else if (viewMode === "parametric") {
                        nextBands = buildFiveBandStarter()
                        targetMode = "parametric"
                    } else {
                        targetMode = "graphic31"
                    }
                } else {
                    targetMode = preset.category === "target" ? "graphic31" : (viewMode === "graphic10" ? "graphic10" : "graphic31")
                }
            }
        }
        if (!nextBands.length)
            return
        if (preset.id !== "flat")
            autoEnableIfNeeded()
        userChoseMode = true
        viewMode = targetMode
        selectedBand = 0
        activePresetLabel = builtinPresetLabel(preset.id)
        activePresetKey = "builtin:" + preset.id
        presetBaseBands = preset.id === "flat" ? null : copy(nextBands)
        simpleToneIntensity = 1.0
        edit({
            preamp_db: 0,
            auto_headroom: true,
            bands: nextBands
        })
    }
    function addBandAt(frequency, gain) {
        if (working.bands.length >= maxBands)
            return
        autoEnableIfNeeded()
        clearActivePreset()
        let next = copy(working)
        next.bands.push({
            type: "peaking",
            frequency_hz: Math.max(20, Math.min(topFrequency, Number(frequency) || 1000)),
            q: 1.41,
            gain_db: Math.max(-12, Math.min(12, Number(gain) || 0)),
            enabled: true
        })
        selectedBand = next.bands.length - 1
        edit(next)
    }
    function addBand() {
        addBandAt(Math.min(1000, topFrequency), 0)
    }
    function removeBandAt(index) {
        if (!working.bands || index < 0 || index >= working.bands.length)
            return
        clearActivePreset()
        let next = copy(working)
        next.bands.splice(index, 1)
        selectedBand = Math.max(0, Math.min(index, next.bands.length - 1))
        edit(next)
    }
    function removeBand() {
        removeBandAt(selectedBand)
    }
    function wheelBandQ(index, factor) {
        if (!working.bands || index < 0 || index >= working.bands.length)
            return
        autoEnableIfNeeded()
        clearActivePreset()
        selectedBand = index
        const before = copy(working)
        const next = copy(working)
        const curQ = Number(next.bands[index].q || 1.0)
        const nextQ = Math.max(0.05, Math.min(30, Math.round(curQ * factor * 100) / 100))
        if (Math.abs(nextQ - curQ) < 1e-4)
            return
        next.bands[index].q = nextQ
        if (!wheelCommitStart)
            wheelCommitStart = before
        draft = next
        if (controller)
            controller.previewParametricEqualizer(next)
        wheelCommitTimer.restart()
    }
    property var wheelCommitStart: null
    Timer {
        id: wheelCommitTimer
        interval: 260
        repeat: false
        onTriggered: {
            if (!editor.wheelCommitStart)
                return
            const before = editor.wheelCommitStart
            const next = editor.copy(editor.working)
            editor.wheelCommitStart = null
            if (!editor.same(before, next))
                editor.submit(next, () => editor.remember(before))
        }
    }

    function recall(undo) {
        const slot = activeSlot
        const from = (undo ? undoStacks : redoStacks).slice()
        const to = (undo ? redoStacks : undoStacks).slice()
        const stack = from[slot].slice()
        if (!stack.length)
            return
        const before = copy(working)
        const next = stack.pop()
        from[slot] = stack
        to[slot] = to[slot].concat([before])
        clearActivePreset()
        submit(next, () => {
            editor.undoStacks = undo ? from : to
            editor.redoStacks = undo ? to : from
        })
    }
    function selectSlot(slot) {
        if (slot === activeSlot)
            return
        const nextSlots = slots.slice()
        nextSlots[activeSlot] = copy(working)
        const next = nextSlots[slot] || copy(working)
        if (same(working, next)) {
            slots = nextSlots
            activeSlot = slot
        } else {
            submit(next, () => {
                editor.slots = nextSlots
                editor.activeSlot = slot
            })
        }
    }
    function finishDrag(cancelled) {
        if (!dragStart)
            return
        throttle.stop()
        const before = dragStart
        const next = copy(working)
        dragStart = null
        if (cancelled || (same(before, next) && !previewSent)) {
            draft = null
            return
        }
        if (!same(before, next))
            clearActivePreset()
        submit(next, () => { if (!editor.same(before, next)) editor.remember(before) })
    }

    onParametersChanged: {
        if (!userChoseMode && parameters && parameters.bands)
            viewMode = detectViewMode(parameters.bands)
    }
    onWorkingChanged: selectedBand = Math.min(selectedBand, Math.max(0, (working.bands ? working.bands.length : 1) - 1))
    onVisibleChanged: if (!visible) endBypassHold()
    onEqEnabledChanged: if (!eqEnabled) endBypassHold()
    Component.onDestruction: endBypassHold()

    Timer {
        id: bypassTimer
        interval: 250
        repeat: true
        onTriggered: if (editor.bypassHeld && editor.controller)
            editor.controller.previewParametricEqualizer({preamp_db: 0, auto_headroom: false, bands: []})
    }

    Timer {
        id: throttle
        interval: 80
        repeat: true
        onTriggered: if (editor.dragStart && editor.controller) {
            editor.previewSent = true
            editor.controller.previewParametricEqualizer(editor.working)
        }
    }

    Timer {
        id: sliderPreviewTimer
        interval: 80
        repeat: false
        onTriggered: if (editor.controller)
            editor.controller.previewParametricEqualizer(editor.working)
    }

    Connections {
        target: editor.controller
        ignoreUnknownSignals: true
        function onEqualizerEditFinished(rev, error) {
            const cb = editor.commitCallbacks[rev]
            if (cb) {
                const nextMap = Object.assign({}, editor.commitCallbacks)
                delete nextMap[rev]
                editor.commitCallbacks = nextMap
            }
            if (error) {
                editor.errorText = error
                if (rev === editor.revision)
                    editor.draft = null
            } else if (cb) {
                cb()
            }
            if (rev === editor.revision) {
                if (!error)
                    editor.draft = null
                editor.pending = false
            }
        }
        function onEqualizerSaveFinished(savedName, error) {
            if (!editor.saveBusy)
                return
            editor.saveBusy = false
            if (error) {
                editor.saveErrorText = error
            } else {
                editor.activePresetLabel = savedName
                editor.activePresetKey = "saved:" + savedName
                saveDialog.close()
            }
        }
    }

    readonly property bool editingTextField: {
        let item = Window.window ? Window.window.activeFocusItem : null
        while (item) {
            if (item instanceof TextInput || item instanceof TextEdit)
                return true
            item = item.parent
        }
        return false
    }
    Shortcut {
        sequence: "Ctrl+Z"
        enabled: editor.visible && editor.enabled && !editor.editingTextField && !saveDialog.visible && !transfer.visible
        onActivated: editor.recall(true)
    }
    Shortcut {
        sequence: "Ctrl+Y"
        enabled: editor.visible && editor.enabled && !editor.editingTextField && !saveDialog.visible && !transfer.visible
        onActivated: editor.recall(false)
    }
    Shortcut {
        sequence: "Ctrl+Shift+Z"
        enabled: editor.visible && editor.enabled && !editor.editingTextField && !saveDialog.visible && !transfer.visible
        onActivated: editor.recall(false)
    }
    Shortcut {
        sequence: "Delete"
        enabled: editor.visible && editor.enabled && editor.viewMode === "parametric" && !!editor.selected && !editor.editingTextField && !saveDialog.visible && !transfer.visible
        onActivated: editor.removeBand()
    }

    // 1. Auto-enable notice banner when EQ is currently off
    Rectangle {
        id: offBanner
        objectName: "parametricEqOffBanner"
        Layout.fillWidth: true
        visible: !editor.eqEnabled
        implicitHeight: offBannerRow.implicitHeight + 12
        radius: 10
        color: Theme.glassSurfaceActive
        border.width: 1
        border.color: Qt.rgba(Theme.accentPrimary.r, Theme.accentPrimary.g, Theme.accentPrimary.b, 0.35)

        RowLayout {
            id: offBannerRow
            anchors.fill: parent
            anchors.leftMargin: 12
            anchors.rightMargin: 10
            anchors.topMargin: 6
            anchors.bottomMargin: 6
            spacing: Theme.spaceSm

            Glyph {
                kind: "audio_engine"
                size: 15
                color: Theme.accentPrimary
            }
            Label {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                text: editor.t("audio_eq_off_banner")
                textFormat: Text.PlainText
                wrapMode: Text.WordWrap
                font.pixelSize: Theme.fontCaption
                color: Theme.textPrimary
            }
            QuietButton {
                objectName: "parametricEqQuickEnable"
                text: editor.t("audio_eq_enable_now")
                accent: true
                bordered: true
                onClicked: editor.autoEnableIfNeeded()
            }
        }
    }

    // 2. Top Studio Header Bar: Segmented Modes + A|B + Quiet Utility Strip
    Flow {
        Layout.fillWidth: true
        spacing: Theme.spaceSm
        enabled: !editor.dragStart

        // Mode segmented track
        Rectangle {
            implicitWidth: modeRow.implicitWidth + 6
            implicitHeight: 32
            radius: 10
            color: Qt.rgba(0, 0, 0, Theme.isDark ? 0.24 : 0.06)
            border.width: 1
            border.color: Theme.glassBorderSubtle

            Row {
                id: modeRow
                anchors.centerIn: parent
                spacing: 2

                Repeater {
                    model: [
                        {id: "graphic10", key: "audio_eq_mode_graphic10"},
                        {id: "graphic31", key: "audio_eq_mode_graphic31"},
                        {id: "parametric", key: "audio_eq_mode_parametric"}
                    ]
                    delegate: SegTab {
                        required property var modelData
                        objectName: "parametricEqMode_" + modelData.id
                        text: editor.t(modelData.key)
                        active: editor.viewMode === modelData.id
                        checkable: true
                        checked: active
                        onClicked: {
                            editor.switchViewMode(modelData.id)
                            checked = Qt.binding(() => editor.viewMode === modelData.id)
                        }
                    }
                }
            }
        }

        // A | B segmented track
        Rectangle {
            implicitWidth: abRow.implicitWidth + 6
            implicitHeight: 32
            radius: 10
            color: Qt.rgba(0, 0, 0, Theme.isDark ? 0.24 : 0.06)
            border.width: 1
            border.color: Theme.glassBorderSubtle

            Row {
                id: abRow
                anchors.centerIn: parent
                spacing: 2

                SegTab {
                    objectName: "parametricEqA"
                    text: "A"
                    active: editor.activeSlot === 0
                    checkable: true
                    checked: active
                    leftPadding: 10; rightPadding: 10
                    Accessible.name: editor.t("audio_eq_compare") + " A"
                    onClicked: { editor.selectSlot(0); checked = Qt.binding(() => editor.activeSlot === 0) }
                }
                SegTab {
                    objectName: "parametricEqB"
                    text: "B"
                    active: editor.activeSlot === 1
                    checkable: true
                    checked: active
                    leftPadding: 10; rightPadding: 10
                    Accessible.name: editor.t("audio_eq_compare") + " B"
                    onClicked: { editor.selectSlot(1); checked = Qt.binding(() => editor.activeSlot === 1) }
                }
            }
        }

        // Quiet action group
        Row {
            spacing: 2
            QuietButton { objectName: "parametricEqUndo"; text: editor.t("audio_eq_undo"); enabled: editor.undoStacks[editor.activeSlot].length > 0; onClicked: editor.recall(true) }
            QuietButton { objectName: "parametricEqRedo"; text: editor.t("audio_eq_redo"); enabled: editor.redoStacks[editor.activeSlot].length > 0; onClicked: editor.recall(false) }
        }

        // Hold for original audition button
        Rectangle {
            id: holdBypassCard
            objectName: "parametricEqHoldBypass"
            implicitWidth: holdBypassRow.implicitWidth + 18
            implicitHeight: 30
            radius: 8
            color: editor.bypassHeld ? Theme.glassSurfaceActive
                 : holdHover.hovered ? Theme.glassSurfaceHover
                 : Theme.glassSurface
            border.width: 1
            border.color: editor.bypassHeld ? Theme.accentPrimary : Theme.glassBorder
            opacity: editor.eqEnabled ? 1.0 : 0.55

            Accessible.role: Accessible.Button
            Accessible.name: editor.t("audio_eq_hold_original")

            RowLayout {
                id: holdBypassRow
                anchors.centerIn: parent
                spacing: 5
                Glyph {
                    kind: "audio_output"
                    size: 13
                    color: editor.bypassHeld ? Theme.accentPrimary : Theme.textSecondary
                }
                Label {
                    text: editor.bypassHeld ? editor.t("audio_eq_hold_original_active")
                        : !editor.eqEnabled ? editor.t("audio_eq_hold_original_off")
                        : editor.t("audio_eq_hold_original")
                    textFormat: Text.PlainText
                    font.pixelSize: Theme.fontCaption
                    font.weight: editor.bypassHeld ? Font.DemiBold : Font.Normal
                    color: editor.bypassHeld ? Theme.accentPrimary : Theme.textSecondary
                }
            }

            HoverHandler { id: holdHover }
            MouseArea {
                anchors.fill: parent
                enabled: editor.eqEnabled
                cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                onPressed: editor.beginBypassHold()
                onReleased: editor.endBypassHold()
                onCanceled: editor.endBypassHold()
            }
            ToolTip.visible: holdHover.hovered
            ToolTip.text: editor.t("audio_eq_hold_original_hint")
            ToolTip.delay: 400
        }

        Row {
            spacing: 2
            QuietButton { objectName: "parametricEqResetGains"; text: editor.t("audio_eq_reset_gains"); enabled: editor.working.bands.length > 0; onClicked: editor.resetAllGains() }
            QuietButton { objectName: "parametricEqImport"; text: editor.t("audio_eq_import"); onClicked: editor.transfer.show(false) }
            QuietButton { objectName: "parametricEqExport"; text: editor.t("audio_eq_export"); onClicked: editor.transfer.show(true) }
        }
    }

    // 3. Compact Preset & Preamp Control Strip
    Rectangle {
        id: presetBar
        objectName: "parametricEqPresetBar"
        Layout.fillWidth: true
        enabled: !editor.dragStart
        implicitHeight: presetCol.implicitHeight + 20
        radius: Theme.glassRadiusMd
        color: Qt.rgba(0, 0, 0, Theme.isDark ? 0.16 : 0.03)
        border.width: 1
        border.color: Theme.glassBorderSubtle

        ColumnLayout {
            id: presetCol
            anchors.fill: parent
            anchors.margins: 10
            spacing: 8

            // Line 1: Category segmented strip + Active preset status tag
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.spaceSm

                Flickable {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    implicitHeight: 28
                    contentWidth: catStrip.implicitWidth
                    contentHeight: 28
                    clip: true
                    interactive: contentWidth > width
                    boundsBehavior: Flickable.StopAtBounds

                    Rectangle {
                        id: catStrip
                        implicitWidth: catRow.implicitWidth + 6
                        implicitHeight: 28
                        radius: 8
                        color: Qt.rgba(0, 0, 0, Theme.isDark ? 0.22 : 0.05)
                        border.width: 1
                        border.color: Theme.glassBorderSubtle

                        Row {
                            id: catRow
                            anchors.centerIn: parent
                            spacing: 2

                            Repeater {
                                model: ["all", "style", "target", "utility", "saved"]
                                delegate: SegTab {
                                    required property string modelData
                                    objectName: "parametricEqBuiltinCat_" + modelData
                                    text: editor.t("audio_eq_cat_" + modelData)
                                    active: editor.builtinCategory === modelData
                                    implicitHeight: 22
                                    leftPadding: 9; rightPadding: 9
                                    radius: 6
                                    onClicked: {
                                        editor.builtinCategory = modelData
                                        builtinPicker.currentIndex = editor.unifiedPresets.length > 0 ? 0 : -1
                                    }
                                }
                            }
                        }
                    }
                }

                Rectangle {
                    implicitWidth: activeLabel.implicitWidth + 16
                    implicitHeight: 24
                    radius: 6
                    color: editor.activePresetLabel ? Qt.rgba(Theme.accentPrimary.r, Theme.accentPrimary.g, Theme.accentPrimary.b, 0.14) : "transparent"
                    border.width: editor.activePresetLabel ? 1 : 0
                    border.color: Qt.rgba(Theme.accentPrimary.r, Theme.accentPrimary.g, Theme.accentPrimary.b, 0.30)

                    Label {
                        id: activeLabel
                        objectName: "parametricEqCurrentPresetLabel"
                        anchors.centerIn: parent
                        text: editor.activePresetLabel || editor.t("audio_eq_custom")
                        textFormat: Text.PlainText
                        font.pixelSize: Theme.fontCaption
                        font.weight: editor.activePresetLabel ? Font.DemiBold : Font.Normal
                        color: editor.activePresetLabel ? Theme.accentPrimary : Theme.textMuted
                    }
                }
            }

            // Line 2: 2-column balanced GridLayout (Left: Preset picker + actions | Right: Preamp slider + headroom)
            GridLayout {
                Layout.fillWidth: true
                columns: editor.width >= 640 ? 2 : 1
                columnSpacing: Theme.spaceMd
                rowSpacing: 8

                RowLayout {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    spacing: 6

                    ChoiceField {
                        id: builtinPicker
                        objectName: "parametricEqBuiltinPreset"
                        Layout.fillWidth: true
                        Layout.minimumWidth: 110
                        implicitHeight: 32
                        model: editor.unifiedPresets.map(entry => entry.label)
                        Accessible.name: editor.t("audio_eq_preset")
                        onActivated: index => {
                            if (index >= 0 && index < editor.unifiedPresets.length)
                                editor.applyUnifiedPreset(editor.unifiedPresets[index])
                        }
                    }

                    QuietButton {
                        objectName: "parametricEqApplyBuiltin"
                        text: editor.t("audio_eq_apply_preset")
                        bordered: true
                        enabled: builtinPicker.currentIndex >= 0 && builtinPicker.currentIndex < editor.unifiedPresets.length
                        onClicked: editor.applyUnifiedPreset(editor.unifiedPresets[builtinPicker.currentIndex])
                    }

                    QuietButton {
                        objectName: "parametricEqSavePreset"
                        text: editor.t("audio_eq_save_preset")
                        accent: true
                        bordered: true
                        onClicked: {
                            editor.saveErrorText = ""
                            saveNameInput.text = editor.activePresetKey.startsWith("saved:") ? editor.activePresetLabel : ""
                            saveDialog.open()
                            saveNameInput.forceActiveFocus()
                        }
                    }

                    QuietButton {
                        id: deletePresetBtn
                        objectName: "parametricEqDeletePreset"
                        readonly property var picked: (builtinPicker.currentIndex >= 0 && builtinPicker.currentIndex < editor.unifiedPresets.length)
                            ? editor.unifiedPresets[builtinPicker.currentIndex] : null
                        visible: Boolean(picked && picked.kind === "saved") || (editor.presets && editor.presets.length > 0 && editor.builtinCategory === "saved")
                        enabled: Boolean(picked && picked.kind === "saved")
                        text: editor.t("audio_eq_delete")
                        bordered: true
                        onClicked: {
                            if (picked && picked.kind === "saved") {
                                editor.deletePresetName = picked.id
                                editor.deletion.open()
                            }
                        }
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    spacing: 8

                    Label {
                        text: editor.t("audio_eq_preamp")
                        textFormat: Text.PlainText
                        font.pixelSize: Theme.fontCaption
                        color: Theme.textSecondary
                    }
                    PlayerSlider {
                        id: preampSlider
                        objectName: "parametricEqPreamp"
                        Layout.fillWidth: true
                        Layout.minimumWidth: 96
                        from: -12
                        to: 12
                        stepSize: 0.1
                        baseColor: Theme.glassBorder
                        activeColor: Theme.accentPrimary
                        value: Number(editor.working.preamp_db || 0)
                        Accessible.name: editor.t("audio_eq_preamp")
                        onMoved: {
                            editor.autoEnableIfNeeded()
                            const rounded = Math.round(value * 10) / 10
                            const next = editor.copy(editor.working)
                            next.preamp_db = Object.is(rounded, -0) ? 0 : rounded
                            editor.draft = next
                            if (!sliderPreviewTimer.running)
                                sliderPreviewTimer.start()
                        }
                        onPressedChanged: {
                            if (pressed) {
                                editor.sliderDragStart = editor.copy(editor.working)
                            } else {
                                sliderPreviewTimer.stop()
                                const rounded = Math.round(value * 10) / 10
                                const next = editor.copy(editor.working)
                                next.preamp_db = Object.is(rounded, -0) ? 0 : rounded
                                const before = editor.sliderDragStart || editor.copy(editor.working)
                                editor.sliderDragStart = null
                                if (!editor.same(before, next))
                                    editor.submit(next, () => editor.remember(before))
                                else
                                    editor.draft = null
                                value = Qt.binding(() => Number(editor.working.preamp_db || 0))
                            }
                        }
                    }
                    Label {
                        Layout.preferredWidth: 54
                        horizontalAlignment: Text.AlignRight
                        textFormat: Text.PlainText
                        font.pixelSize: Theme.fontCaption
                        font.family: Theme.fontFamilyMonospace
                        color: Math.abs(preampSlider.value) > 0.05 ? Theme.accentPrimary : Theme.textSecondary
                        text: editor.formatGain(preampSlider.value)
                        MouseArea {
                            anchors.fill: parent
                            cursorShape: Qt.PointingHandCursor
                            onDoubleClicked: {
                                if (Math.abs(Number(editor.working.preamp_db || 0)) > 1e-4) {
                                    const next = editor.copy(editor.working)
                                    next.preamp_db = 0
                                    editor.edit(next)
                                }
                            }
                        }
                    }
                    ToggleSwitch {
                        objectName: "parametricEqHeadroom"
                        text: editor.t("audio_eq_headroom")
                        checked: editor.working.auto_headroom !== false
                        onClicked: {
                            const next = editor.copy(editor.working)
                            next.auto_headroom = checked
                            editor.edit(next)
                        }
                    }
                }
            }

            // Line 3: Preset intensity slider (shown cleanly only when a non-flat preset is active)
            RowLayout {
                Layout.fillWidth: true
                visible: Boolean(editor.presetBaseBands && editor.presetBaseBands.length)
                spacing: 8

                Label {
                    text: editor.t("audio_eq_tone_amount")
                    textFormat: Text.PlainText
                    font.pixelSize: Theme.fontCaption
                    color: Theme.textSecondary
                }
                QuietButton {
                    objectName: "parametricEqToneLess"
                    text: "-"
                    bordered: true
                    enabled: editor.simpleToneIntensity > 0.501
                    onClicked: editor.applyIntensity(editor.simpleToneIntensity - 0.1, true)
                }
                PlayerSlider {
                    id: toneSlider
                    objectName: "parametricEqToneSlider"
                    Layout.fillWidth: true
                    Layout.minimumWidth: 100
                    from: 0.5
                    to: 1.5
                    stepSize: 0.05
                    baseColor: Theme.glassBorder
                    activeColor: Theme.accentPrimary
                    value: editor.simpleToneIntensity
                    Accessible.name: editor.t("audio_eq_tone_amount")
                    onMoved: {
                        if (!editor.sliderDragStart)
                            editor.sliderDragStart = editor.copy(editor.working)
                        editor.applyIntensity(value, false)
                    }
                    onPressedChanged: {
                        if (pressed) {
                            editor.sliderDragStart = editor.copy(editor.working)
                        } else {
                            if (editor.presetBaseBands && editor.presetBaseBands.length)
                                editor.applyIntensity(value, true)
                            editor.sliderDragStart = null
                            value = Qt.binding(() => editor.simpleToneIntensity)
                        }
                    }
                }
                QuietButton {
                    objectName: "parametricEqToneMore"
                    text: "+"
                    bordered: true
                    enabled: editor.simpleToneIntensity < 1.499
                    onClicked: editor.applyIntensity(editor.simpleToneIntensity + 0.1, true)
                }
                Label {
                    objectName: "parametricEqTonePercent"
                    Layout.preferredWidth: 42
                    horizontalAlignment: Text.AlignRight
                    textFormat: Text.PlainText
                    font.pixelSize: Theme.fontCaption
                    font.family: Theme.fontFamilyMonospace
                    font.weight: Font.DemiBold
                    color: Theme.accentPrimary
                    text: Math.round(toneSlider.value * 100) + "%"
                }
            }
        }
    }

    // 4A. Graphic Mode Workspace (Unified Studio EQ Stage: Preview Ribbon + Divider + Fader Bank)
    Rectangle {
        id: graphicStage
        Layout.fillWidth: true
        visible: editor.viewMode === "graphic10" || editor.viewMode === "graphic31"
        implicitHeight: graphicStageCol.implicitHeight
        radius: Theme.glassRadiusMd
        color: Qt.rgba(0.05, 0.05, 0.08, Theme.isDark ? 0.48 : 0.04)
        border.width: 1
        border.color: Theme.glassBorder

        ColumnLayout {
            id: graphicStageCol
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            spacing: 0

            EqResponsePlot {
                id: graphicPreviewPlot
                objectName: "graphicEqPreviewPlot"
                Layout.fillWidth: true
                implicitHeight: 96
                frameless: true
                compactAxis: true
                interactive: false
                showNodes: false
                bands: editor.working.bands
                response: editor.curve
                selectedBand: -1
                topFrequency: editor.topFrequency
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.leftMargin: 10
                Layout.rightMargin: 10
                height: 1
                color: Theme.glassBorderSubtle
            }

            GraphicEqFaders {
                id: graphicFaders
                objectName: "graphicEqFaders"
                Layout.fillWidth: true
                frameless: true
                compact: editor.viewMode === "graphic31"
                bands: editor.graphicDisplayBands
                sampleRate: editor.sampleRate || 48000
                selectedBand: editor.selectedBand
                onFaderPressed: index => {
                    editor.autoEnableIfNeeded()
                    editor.selectedBand = index
                    const base = editor.copy(editor.working)
                    if (editor.viewMode === "graphic10" && !editor.matchesFrequencies(base.bands, editor.tenBandFrequencies))
                        base.bands = editor.buildGraphic10FromBands(base.bands)
                    else if (editor.viewMode === "graphic31" && !editor.matchesFrequencies(base.bands, editor.standardFrequencies))
                        base.bands = editor.buildGraphic31FromBands(base.bands)
                    editor.dragStart = editor.copy(editor.working)
                    editor.draft = base
                    editor.previewSent = false
                }
                onFaderMoved: (index, gainDb) => {
                    if (!editor.dragStart)
                        return
                    const next = editor.copy(editor.working)
                    if (index >= 0 && index < next.bands.length) {
                        next.bands[index].gain_db = gainDb
                        editor.draft = next
                        if (!throttle.running)
                            throttle.start()
                    }
                }
                onFaderReleased: (index, cancelled) => editor.finishDrag(cancelled)
                onFaderResetRequested: index => {
                    const next = editor.copy(editor.working)
                    if (editor.viewMode === "graphic10" && !editor.matchesFrequencies(next.bands, editor.tenBandFrequencies))
                        next.bands = editor.buildGraphic10FromBands(next.bands)
                    else if (editor.viewMode === "graphic31" && !editor.matchesFrequencies(next.bands, editor.standardFrequencies))
                        next.bands = editor.buildGraphic31FromBands(next.bands)
                    if (index >= 0 && index < next.bands.length) {
                        editor.clearActivePreset()
                        next.bands[index].gain_db = 0
                        next.bands[index].enabled = true
                        editor.edit(next)
                    }
                }
            }

            Label {
                Layout.fillWidth: true
                Layout.rightMargin: 12
                Layout.bottomMargin: 8
                text: editor.t("audio_eq_fader_hint")
                textFormat: Text.PlainText
                font.pixelSize: Theme.fontCaption - 1
                color: Theme.textMuted
                opacity: 0.72
                horizontalAlignment: Text.AlignRight
            }
        }
    }

    // 4B. Parametric Mode Workspace (Interactive Plot + Selected Band Console + Collapsible Chain)
    ColumnLayout {
        Layout.fillWidth: true
        visible: editor.viewMode === "parametric"
        spacing: Theme.spaceSm

        EqResponsePlot {
            id: plot
            objectName: "parametricEqPlot"
            Layout.fillWidth: true
            implicitHeight: 256
            interactive: true
            showNodes: true
            lockedHintText: editor.t("audio_eq_freq_locked")
            bands: editor.working.bands
            response: editor.curve
            selectedBand: editor.selectedBand
            topFrequency: editor.topFrequency
            onBandPressed: index => {
                editor.autoEnableIfNeeded()
                editor.selectedBand = index
                editor.dragStart = editor.copy(editor.working)
                editor.previewSent = false
            }
            onBandMoved: (frequency, gain) => {
                if (!editor.dragStart)
                    return
                const next = editor.copy(editor.working)
                const band = next.bands[editor.selectedBand]
                band.frequency_hz = Math.min(editor.topFrequency, Math.round(frequency * 100) / 100)
                if (plot.hasGain(band.type))
                    band.gain_db = Math.round(gain * 100) / 100
                editor.draft = next
                if (!throttle.running)
                    throttle.start()
            }
            onBandReleased: cancelled => editor.finishDrag(cancelled)
            onBandDoubleClicked: index => editor.resetBandAt(index)
            onCanvasDoubleClicked: (frequency, gain) => editor.addBandAt(frequency, gain)
            onBandQWheeled: (index, factor) => editor.wheelBandQ(index, factor)
            onBandContextRequested: (index, x, y) => {
                editor.selectedBand = index
                editor.contextBand = index
                bandContextMenu.popup(plot, x, y)
            }
        }

        Label {
            Layout.fillWidth: true
            text: editor.t("audio_eq_gesture_hint")
            textFormat: Text.PlainText
            font.pixelSize: Theme.fontCaption - 1
            color: Theme.textMuted
            opacity: 0.8
            elide: Text.ElideRight
        }

        // Selected band console
        Rectangle {
            id: selectedConsole
            Layout.fillWidth: true
            visible: !!editor.selected
            enabled: !editor.dragStart
            implicitHeight: consoleCol.implicitHeight + 22
            radius: Theme.glassRadiusMd
            color: Qt.rgba(0, 0, 0, Theme.isDark ? 0.16 : 0.03)
            border.width: 1
            border.color: Theme.glassBorderSubtle

            ColumnLayout {
                id: consoleCol
                anchors.fill: parent
                anchors.margins: 11
                spacing: Theme.spaceSm

                Flow {
                    Layout.fillWidth: true
                    spacing: Theme.spaceXs

                    Label {
                        text: editor.t("audio_eq_selected_band")
                        textFormat: Text.PlainText
                        font.weight: Font.DemiBold
                        color: Theme.textPrimary
                        topPadding: 5
                    }
                    Label {
                        objectName: "parametricEqBandSummary"
                        textFormat: Text.PlainText
                        color: Theme.accentPrimary
                        font.pixelSize: Theme.fontCaption
                        font.family: Theme.fontFamilyMonospace
                        topPadding: 6
                        rightPadding: Theme.spaceXs
                        text: editor.selected
                            ? ("#" + (editor.selectedBand + 1) + "/" + editor.working.bands.length
                               + " · " + editor.formatFrequency(editor.selected.frequency_hz)
                               + " · Q " + editor.formatDecimal(editor.selected.q, 2)
                               + (plot.hasGain(editor.selected.type) ? " · " + editor.formatGain(editor.selected.gain_db) : ""))
                            : ""
                    }
                    QuietButton {
                        objectName: "parametricEqResetBand"
                        text: editor.t("audio_eq_reset_band")
                        bordered: true
                        onClicked: editor.resetSelectedBand()
                    }
                    QuietButton {
                        objectName: "parametricEqAdd"
                        text: editor.t("audio_eq_add")
                        accent: true
                        bordered: true
                        enabled: editor.working.bands.length < editor.maxBands
                        onClicked: editor.addBand()
                    }
                    QuietButton {
                        objectName: "parametricEqRemove"
                        text: editor.t("audio_eq_remove")
                        bordered: true
                        enabled: !!editor.selected
                        onClicked: editor.removeBand()
                    }
                }

                // Type + Enable switch + Quick nudge/Q presets
                Flow {
                    Layout.fillWidth: true
                    spacing: Theme.spaceSm

                    RowLayout {
                        spacing: 6
                        Label { text: editor.t("audio_eq_type"); font.pixelSize: Theme.fontCaption; color: Theme.textSecondary }
                        ChoiceField {
                            objectName: "parametricEqType"; width: 124; implicitHeight: 30
                            model: editor.types.map(type => editor.t("audio_eq_type_" + type))
                            currentIndex: editor.selected ? editor.types.indexOf(editor.selected.type) : -1
                            Accessible.name: editor.t("audio_eq_type")
                            onActivated: index => editor.editBand("type", editor.types[index])
                        }
                    }

                    ToggleSwitch {
                        objectName: "parametricEqBandEnabled"
                        text: editor.t("audio_eq_filter_enabled"); checked: !!editor.selected && editor.selected.enabled
                        onClicked: editor.editBand("enabled", checked)
                    }

                    Row {
                        spacing: 2
                        Repeater {
                            model: [-0.5, -0.1, 0.1, 0.5]
                            delegate: QuietButton {
                                required property real modelData
                                required property int index
                                objectName: "parametricEqGainNudge_" + index
                                text: (modelData > 0 ? "+" : "") + modelData.toFixed(1)
                                bordered: true
                                leftPadding: 8; rightPadding: 8
                                enabled: !!editor.selected && plot.hasGain(editor.selected.type)
                                onClicked: editor.nudgeGain(modelData)
                            }
                        }
                    }

                    Row {
                        spacing: 2
                        QuietButton {
                            objectName: "parametricEqQWide"
                            text: editor.t("audio_eq_q_wide")
                            accent: Boolean(editor.selected && Math.abs(editor.selected.q - 0.71) <= 0.15)
                            bordered: true
                            onClicked: editor.editBand("q", 0.71)
                        }
                        QuietButton {
                            objectName: "parametricEqQNormal"
                            text: editor.t("audio_eq_q_normal")
                            accent: Boolean(editor.selected && Math.abs(editor.selected.q - 1.41) <= 0.15)
                            bordered: true
                            onClicked: editor.editBand("q", 1.41)
                        }
                        QuietButton {
                            objectName: "parametricEqQNarrow"
                            text: editor.t("audio_eq_q_narrow")
                            accent: Boolean(editor.selected && Math.abs(editor.selected.q - 4.32) <= 0.35)
                            bordered: true
                            onClicked: editor.editBand("q", 4.32)
                        }
                    }
                }

                // Responsive 3-column Sliders + NumericInputs
                GridLayout {
                    Layout.fillWidth: true
                    columns: editor.width >= 680 ? 3 : 1
                    columnSpacing: Theme.spaceMd
                    rowSpacing: 6

                    RowLayout {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        spacing: 6
                        Label { text: editor.t("audio_eq_frequency"); font.pixelSize: Theme.fontCaption; color: Theme.textSecondary }
                        PlayerSlider {
                            id: freqSlider
                            objectName: "parametricEqFrequencySlider"
                            Layout.fillWidth: true
                            Layout.minimumWidth: 64
                            from: 0
                            to: 1
                            stepSize: 0.002
                            baseColor: Theme.glassBorder
                            activeColor: Theme.accentPrimary
                            value: editor.selected
                                ? Math.max(0, Math.min(1, Math.log(Math.max(20, Number(editor.selected.frequency_hz)) / 20) / Math.log(editor.topFrequency / 20)))
                                : 0.5
                            onMoved: {
                                if (!editor.selected) return
                                editor.autoEnableIfNeeded()
                                editor.clearActivePreset()
                                const hz = Math.round(20 * Math.pow(editor.topFrequency / 20, value) * 10) / 10
                                const next = editor.copy(editor.working)
                                next.bands[editor.selectedBand].frequency_hz = Math.min(editor.topFrequency, hz)
                                editor.draft = next
                                if (!sliderPreviewTimer.running)
                                    sliderPreviewTimer.start()
                            }
                            onPressedChanged: {
                                if (pressed) {
                                    editor.sliderDragStart = editor.copy(editor.working)
                                } else {
                                    sliderPreviewTimer.stop()
                                    if (editor.selected) {
                                        const hz = Math.round(20 * Math.pow(editor.topFrequency / 20, value) * 10) / 10
                                        const next = editor.copy(editor.working)
                                        next.bands[editor.selectedBand].frequency_hz = Math.min(editor.topFrequency, hz)
                                        const before = editor.sliderDragStart || editor.copy(editor.working)
                                        editor.sliderDragStart = null
                                        if (!editor.same(before, next))
                                            editor.submit(next, () => editor.remember(before))
                                        else
                                            editor.draft = null
                                    }
                                    value = Qt.binding(() => editor.selected
                                        ? Math.max(0, Math.min(1, Math.log(Math.max(20, Number(editor.selected.frequency_hz)) / 20) / Math.log(editor.topFrequency / 20)))
                                        : 0.5)
                                }
                            }
                        }
                        NumericInput {
                            objectName: "parametricEqFrequency"
                            number: editor.selected ? editor.selected.frequency_hz : 20
                            minimum: 20; maximum: editor.topFrequency; decimals: 2
                            Accessible.name: editor.t("audio_eq_frequency")
                            onCommitted: value => editor.editBand("frequency_hz", value)
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        spacing: 6
                        Label { text: editor.t("audio_eq_gain"); font.pixelSize: Theme.fontCaption; color: Theme.textSecondary }
                        PlayerSlider {
                            id: gainSlider
                            objectName: "parametricEqGainSlider"
                            Layout.fillWidth: true
                            Layout.minimumWidth: 64
                            from: -12
                            to: 12
                            stepSize: 0.1
                            enabled: !!editor.selected && plot.hasGain(editor.selected.type)
                            baseColor: Theme.glassBorder
                            activeColor: Theme.accentPrimary
                            value: editor.selected ? Number(editor.selected.gain_db) : 0
                            onMoved: {
                                if (!editor.selected || !plot.hasGain(editor.selected.type)) return
                                editor.autoEnableIfNeeded()
                                editor.clearActivePreset()
                                const g = Math.round(value * 10) / 10
                                const next = editor.copy(editor.working)
                                next.bands[editor.selectedBand].gain_db = Object.is(g, -0) ? 0 : g
                                editor.draft = next
                                if (!sliderPreviewTimer.running)
                                    sliderPreviewTimer.start()
                            }
                            onPressedChanged: {
                                if (pressed) {
                                    editor.sliderDragStart = editor.copy(editor.working)
                                } else {
                                    sliderPreviewTimer.stop()
                                    if (editor.selected && plot.hasGain(editor.selected.type)) {
                                        const g = Math.round(value * 10) / 10
                                        const next = editor.copy(editor.working)
                                        next.bands[editor.selectedBand].gain_db = Object.is(g, -0) ? 0 : g
                                        const before = editor.sliderDragStart || editor.copy(editor.working)
                                        editor.sliderDragStart = null
                                        if (!editor.same(before, next))
                                            editor.submit(next, () => editor.remember(before))
                                        else
                                            editor.draft = null
                                    }
                                    value = Qt.binding(() => editor.selected ? Number(editor.selected.gain_db) : 0)
                                }
                            }
                        }
                        NumericInput {
                            objectName: "parametricEqGain"
                            number: editor.selected ? editor.selected.gain_db : 0
                            minimum: -12; maximum: 12; decimals: 2
                            enabled: !!editor.selected && plot.hasGain(editor.selected.type)
                            Accessible.name: editor.t("audio_eq_gain")
                            onCommitted: value => editor.editBand("gain_db", value)
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        spacing: 6
                        Label { text: "Q"; font.pixelSize: Theme.fontCaption; color: Theme.textSecondary }
                        PlayerSlider {
                            id: qSlider
                            objectName: "parametricEqQSlider"
                            Layout.fillWidth: true
                            Layout.minimumWidth: 64
                            from: 0
                            to: 1
                            stepSize: 0.005
                            baseColor: Theme.glassBorder
                            activeColor: Theme.accentPrimary
                            value: editor.selected
                                ? Math.max(0, Math.min(1, Math.log(Math.max(0.05, Number(editor.selected.q)) / 0.05) / Math.log(30 / 0.05)))
                                : 0.5
                            onMoved: {
                                if (!editor.selected) return
                                editor.autoEnableIfNeeded()
                                editor.clearActivePreset()
                                const qVal = Math.max(0.05, Math.min(30, Math.round(0.05 * Math.pow(30 / 0.05, value) * 100) / 100))
                                const next = editor.copy(editor.working)
                                next.bands[editor.selectedBand].q = qVal
                                editor.draft = next
                                if (!sliderPreviewTimer.running)
                                    sliderPreviewTimer.start()
                            }
                            onPressedChanged: {
                                if (pressed) {
                                    editor.sliderDragStart = editor.copy(editor.working)
                                } else {
                                    sliderPreviewTimer.stop()
                                    if (editor.selected) {
                                        const qVal = Math.max(0.05, Math.min(30, Math.round(0.05 * Math.pow(30 / 0.05, value) * 100) / 100))
                                        const next = editor.copy(editor.working)
                                        next.bands[editor.selectedBand].q = qVal
                                        const before = editor.sliderDragStart || editor.copy(editor.working)
                                        editor.sliderDragStart = null
                                        if (!editor.same(before, next))
                                            editor.submit(next, () => editor.remember(before))
                                        else
                                            editor.draft = null
                                    }
                                    value = Qt.binding(() => editor.selected
                                        ? Math.max(0, Math.min(1, Math.log(Math.max(0.05, Number(editor.selected.q)) / 0.05) / Math.log(30 / 0.05)))
                                        : 0.5)
                                }
                            }
                        }
                        NumericInput {
                            objectName: "parametricEqQ"
                            number: editor.selected ? editor.selected.q : 1
                            minimum: .05; maximum: 30; decimals: 2
                            Accessible.name: "Q"
                            onCommitted: value => editor.editBand("q", value)
                        }
                    }
                }
            }
        }

        // Collapsible Filter Chain
        Rectangle {
            id: filterChainCard
            Layout.fillWidth: true
            enabled: !editor.dragStart
            implicitHeight: chainCol.implicitHeight + 20
            radius: Theme.glassRadiusMd
            color: Qt.rgba(0, 0, 0, Theme.isDark ? 0.16 : 0.03)
            border.width: 1
            border.color: Theme.glassBorderSubtle

            ColumnLayout {
                id: chainCol
                anchors.fill: parent
                anchors.margins: 10
                spacing: Theme.spaceSm

                Flow {
                    Layout.fillWidth: true
                    spacing: Theme.spaceXs
                    Item {
                        width: 16
                        height: 28
                        Glyph {
                            anchors.centerIn: parent
                            kind: "chevron_down"
                            size: 15
                            color: Theme.textSecondary
                            rotation: editor.chainExpanded ? 180 : 0
                            Behavior on rotation { NumberAnimation { duration: Theme.reducedMotion ? 0 : Theme.durationFast } }
                        }
                    }
                    Label {
                        text: editor.t("audio_eq_filter_chain")
                        textFormat: Text.PlainText
                        font.weight: Font.DemiBold
                        color: Theme.textPrimary
                        topPadding: 5
                    }
                    Label {
                        text: editor.working.bands.length + " / " + editor.maxBands
                        textFormat: Text.PlainText
                        font.pixelSize: Theme.fontCaption
                        color: Theme.textMuted
                        topPadding: 7
                        rightPadding: Theme.spaceXs
                    }
                    QuietButton {
                        objectName: "parametricEqChainToggle"
                        text: editor.chainExpanded ? editor.t("audio_eq_collapse") : editor.t("audio_eq_expand")
                        bordered: true
                        onClicked: editor.chainExpanded = !editor.chainExpanded
                    }
                    QuietButton {
                        objectName: "parametricEqResetFiveBand"
                        text: editor.t("audio_eq_reset_five")
                        bordered: true
                        onClicked: editor.resetFiveBands()
                    }
                    QuietButton {
                        objectName: "parametricEqResetStandard"
                        text: editor.t("audio_eq_reset_standard")
                        bordered: true
                        onClicked: editor.resetStandardBands()
                    }
                }

                GridLayout {
                    id: bandCardGrid
                    Layout.fillWidth: true
                    visible: editor.chainExpanded
                    columns: editor.width >= 780 ? 5 : editor.width >= 560 ? 4 : editor.width >= 380 ? 3 : 2
                    columnSpacing: 6
                    rowSpacing: 6

                    Repeater {
                        model: editor.working.bands
                        delegate: Rectangle {
                            id: bandCard
                            required property var modelData
                            required property int index
                            readonly property bool current: index === editor.selectedBand
                            objectName: "parametricEqBandCard" + index
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            implicitHeight: 50
                            radius: 8
                            color: current ? Theme.glassSurfaceActive
                                 : cardHover.hovered ? Theme.glassSurfaceHover
                                 : Theme.glassSurface
                            border.width: current ? 1.5 : 1
                            border.color: current ? Theme.accentPrimary : Theme.glassBorder
                            opacity: modelData.enabled ? 1.0 : 0.50

                            Accessible.role: Accessible.Button
                            Accessible.name: (index + 1) + " " + editor.formatFrequency(modelData.frequency_hz)
                            Accessible.selected: current

                            ColumnLayout {
                                anchors.fill: parent
                                anchors.margins: 7
                                spacing: 2

                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 4
                                    Label {
                                        text: (bandCard.index + 1 < 10 ? "0" : "") + (bandCard.index + 1)
                                        textFormat: Text.PlainText
                                        font.pixelSize: Theme.fontCaption - 1
                                        font.weight: Font.DemiBold
                                        color: bandCard.current ? Theme.accentPrimary : Theme.textMuted
                                    }
                                    Label {
                                        Layout.fillWidth: true
                                        Layout.minimumWidth: 0
                                        horizontalAlignment: Text.AlignRight
                                        elide: Text.ElideRight
                                        textFormat: Text.PlainText
                                        font.pixelSize: Theme.fontCaption
                                        font.weight: bandCard.current ? Font.DemiBold : Font.Normal
                                        color: Theme.textPrimary
                                        text: editor.formatFrequency(bandCard.modelData.frequency_hz)
                                    }
                                }

                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 4
                                    Label {
                                        Layout.fillWidth: true
                                        Layout.minimumWidth: 0
                                        elide: Text.ElideRight
                                        textFormat: Text.PlainText
                                        font.pixelSize: Theme.fontCaption - 1
                                        color: Theme.textSecondary
                                        text: (plot.hasGain(bandCard.modelData.type)
                                               ? editor.formatGain(bandCard.modelData.gain_db) + " · "
                                               : editor.t("audio_eq_type_" + bandCard.modelData.type) + " · ")
                                              + "Q " + editor.formatDecimal(bandCard.modelData.q, 2)
                                    }
                                }
                            }

                            HoverHandler { id: cardHover }
                            MouseArea {
                                anchors.fill: parent
                                cursorShape: Qt.PointingHandCursor
                                onClicked: editor.selectedBand = bandCard.index
                            }
                        }
                    }
                }
            }
        }
    }

    Label {
        Layout.fillWidth: true
        visible: !!editor.errorText
        text: editor.errorText; textFormat: Text.PlainText; wrapMode: Text.Wrap
        color: Theme.statusError
    }

    Menu {
        id: bandContextMenu
        objectName: "parametricEqBandContextMenu"
        readonly property var targetBand: (editor.contextBand >= 0 && editor.contextBand < editor.working.bands.length)
            ? editor.working.bands[editor.contextBand] : null
        MenuItem {
            text: bandContextMenu.targetBand && bandContextMenu.targetBand.enabled
                ? editor.t("audio_eq_ctx_toggle_off")
                : editor.t("audio_eq_ctx_toggle_on")
            onTriggered: {
                if (bandContextMenu.targetBand) {
                    editor.selectedBand = editor.contextBand
                    editor.editBand("enabled", !bandContextMenu.targetBand.enabled)
                }
            }
        }
        MenuItem {
            text: editor.t("audio_eq_ctx_reset")
            enabled: Boolean(bandContextMenu.targetBand && plot.hasGain(bandContextMenu.targetBand.type))
            onTriggered: editor.resetBandAt(editor.contextBand)
        }
        MenuItem {
            text: editor.t("audio_eq_ctx_delete")
            enabled: editor.working.bands.length > 0
            onTriggered: editor.removeBandAt(editor.contextBand)
        }
    }

    Dialog {
        id: saveDialog
        objectName: "parametricEqSaveDialog"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(420, parent ? parent.width - 24 : 420)
        title: editor.t("audio_eq_save_preset")
        modal: true
        closePolicy: editor.saveBusy ? Popup.NoAutoClose : Popup.CloseOnEscape
        background: Rectangle { objectName: "shortcutBlocker"; color: Theme.glassIsland; radius: Theme.glassRadiusMd; border.color: Theme.glassBorder }

        readonly property string trimmedName: saveNameInput.text.trim()
        readonly property bool duplicateExists: {
            if (!trimmedName) return false
            const lower = trimmedName.toLowerCase()
            return (editor.presets || []).some(p => p && String(p.name || "").toLowerCase() === lower)
        }

        contentItem: ColumnLayout {
            spacing: Theme.spaceSm
            InputField {
                id: saveNameInput
                objectName: "parametricEqSaveName"
                Layout.fillWidth: true
                placeholderText: editor.t("audio_eq_name")
                Accessible.name: placeholderText
                maximumLength: 80
                onAccepted: if (saveConfirmBtn.enabled) saveConfirmBtn.clicked()
            }
            RowLayout {
                Layout.fillWidth: true
                Label {
                    Layout.fillWidth: true
                    text: saveDialog.duplicateExists
                        ? editor.t("audio_eq_save_overwrite_hint")
                        : editor.t("audio_eq_preset_count").arg((editor.presets || []).length).arg(24)
                    textFormat: Text.PlainText
                    wrapMode: Text.WordWrap
                    font.pixelSize: Theme.fontCaption
                    color: saveDialog.duplicateExists ? Theme.statusWarning : Theme.textMuted
                }
            }
            Label {
                Layout.fillWidth: true
                visible: !!editor.saveErrorText
                text: editor.saveErrorText
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
                color: Theme.statusError
            }
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                TextButton {
                    text: editor.t("cancel")
                    subtle: true
                    enabled: !editor.saveBusy
                    onClicked: saveDialog.close()
                }
                TextButton {
                    id: saveConfirmBtn
                    objectName: "parametricEqSaveConfirm"
                    text: editor.t("audio_eq_save_confirm")
                    enabled: !editor.saveBusy && saveDialog.trimmedName.length > 0
                    onClicked: {
                        editor.saveBusy = true
                        editor.saveErrorText = ""
                        editor.controller.saveEqualizerPreset(saveDialog.trimmedName, saveDialog.duplicateExists)
                    }
                }
            }
        }
    }

    property ConfirmationDialog deletion: ConfirmationDialog {
        title: editor.t("audio_eq_delete")
        message: editor.deletePresetName
        confirmText: editor.t("audio_eq_delete")
        onConfirmed: {
            editor.controller.removeEqualizerPreset(editor.deletePresetName)
            if (editor.activePresetKey === "saved:" + editor.deletePresetName)
                editor.clearActivePreset()
            completed()
        }
    }
    property EqPresetDialog transfer: EqPresetDialog {
        controller: editor.controller
        translator: editor.translator
        onImportStarted: editor.beforeImport = editor.copy(editor.working)
        onImported: editor.remember(editor.beforeImport)
    }

    // Inline visual primitives for sleek studio chrome
    component SegTab: Button {
        id: seg
        property bool active: false
        property real radius: 7
        hoverEnabled: true
        implicitHeight: 26
        leftPadding: 11
        rightPadding: 11
        topPadding: 0
        bottomPadding: 0
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontCaption
        font.weight: active ? Font.DemiBold : Font.Normal

        Accessible.role: Accessible.Button
        Accessible.name: seg.text

        contentItem: Text {
            textFormat: Text.PlainText
            text: seg.text
            color: !seg.enabled ? Theme.textDisabled
                 : seg.active ? Theme.textPrimary
                 : seg.hovered ? Theme.textPrimary
                 : Theme.textSecondary
            font: seg.font
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }

        background: Rectangle {
            radius: seg.radius
            color: seg.active ? Theme.glassSurfaceActive
                 : seg.hovered ? Theme.glassSurfaceHover
                 : "transparent"
            border.width: seg.active ? 1 : 0
            border.color: seg.active ? Qt.rgba(Theme.accentPrimary.r, Theme.accentPrimary.g, Theme.accentPrimary.b, 0.42) : "transparent"

            Rectangle {
                anchors.fill: parent
                anchors.margins: -2
                radius: parent.radius + 2
                color: "transparent"
                border.color: Theme.accentPrimary
                border.width: 1.5
                visible: seg.activeFocus
            }
            Behavior on color { ColorAnimation { duration: Theme.reducedMotion ? 0 : Theme.durationFast } }
        }
    }

    component QuietButton: Button {
        id: qb
        property bool accent: false
        property bool bordered: false
        property real radius: 8
        hoverEnabled: true
        implicitHeight: 28
        leftPadding: 10
        rightPadding: 10
        topPadding: 0
        bottomPadding: 0
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontCaption
        font.weight: accent ? Font.Medium : Font.Normal

        Accessible.role: Accessible.Button
        Accessible.name: qb.text

        contentItem: Text {
            textFormat: Text.PlainText
            text: qb.text
            color: !qb.enabled ? Theme.textDisabled
                 : qb.accent ? Theme.accentPrimary
                 : qb.hovered ? Theme.textPrimary
                 : Theme.textSecondary
            font: qb.font
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
        }

        background: Rectangle {
            radius: qb.radius
            color: !qb.enabled ? "transparent"
                 : qb.down ? Theme.glassSurfaceActive
                 : qb.accent ? (qb.hovered ? Qt.rgba(Theme.accentPrimary.r, Theme.accentPrimary.g, Theme.accentPrimary.b, 0.24)
                                           : Qt.rgba(Theme.accentPrimary.r, Theme.accentPrimary.g, Theme.accentPrimary.b, 0.14))
                 : qb.hovered ? Theme.glassSurfaceHover
                 : qb.bordered ? Theme.glassSurface
                 : "transparent"
            border.width: qb.bordered || qb.accent ? 1 : 0
            border.color: !qb.enabled ? Theme.glassBorderSubtle
                        : qb.accent ? Qt.rgba(Theme.accentPrimary.r, Theme.accentPrimary.g, Theme.accentPrimary.b, 0.36)
                        : qb.hovered ? Theme.borderControl
                        : Theme.glassBorderSubtle

            Rectangle {
                anchors.fill: parent
                anchors.margins: -2
                radius: parent.radius + 2
                color: "transparent"
                border.color: Theme.accentPrimary
                border.width: 1.5
                visible: qb.activeFocus
            }
            Behavior on color { ColorAnimation { duration: Theme.reducedMotion ? 0 : Theme.durationFast } }
        }
    }

    component NumericInput: InputField {
        id: field
        required property real number
        required property real minimum
        required property real maximum
        property int decimals: 2
        signal committed(real value)
        implicitWidth: 76
        implicitHeight: 30
        text: editor.formatDecimal(number, decimals)
        selectByMouse: true
        validator: DoubleValidator { bottom: field.minimum; top: field.maximum; locale: "C"; notation: DoubleValidator.StandardNotation }
        onNumberChanged: {
            text = editor.formatDecimal(number, decimals)
            cursorPosition = 0
        }
        onActiveFocusChanged: {
            if (!activeFocus)
                cursorPosition = 0
        }
        onEditingFinished: {
            const parsed = Number(text)
            if (acceptableInput && text.length && Number.isFinite(parsed))
                committed(parsed)
            text = editor.formatDecimal(number, decimals)
            cursorPosition = 0
        }
    }
}
