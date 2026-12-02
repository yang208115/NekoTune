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
    function hasList(value) {
        return Boolean(value && typeof value !== "string" && typeof value.length === "number" && value.length > 0)
    }
    property var builtinPresets: []
    required property int sampleRate
    property string builtinCategory: "all"
    readonly property var filteredBuiltinPresets: {
        const items = []
        const source = builtinPresets || []
        for (let i = 0; i < source.length; ++i) {
            const preset = source[i]
            if (preset && (builtinCategory === "all" || preset.category === builtinCategory))
                items.push(preset)
        }
        return items
    }
    property var standardFrequencies: [20, 25, 31, 40, 50, 63, 80, 100, 125, 160, 200, 250, 315, 400, 500, 630, 800, 1000, 1250, 1600, 2000, 2500, 3150, 4000, 5000, 6300, 8000, 10000, 12500, 16000, 20000]
    readonly property int maxBands: 31
    readonly property real topFrequency: Math.max(20.01, Math.min(20000, (sampleRate || 48000) * .499))
    readonly property var working: draft || parameters || ({bands: [], preamp_db: 0, auto_headroom: true})
    readonly property var selected: working.bands[selectedBand] || null
    readonly property var curve: visible && controller
        ? controller.equalizerResponse(working, sampleRate || 48000) : []
    readonly property var types: ["peaking", "low_shelf", "high_shelf", "low_pass", "high_pass", "notch"]
    readonly property var simpleToneOptions: [
        {id: "bass", icon: "stereo_field", titleKey: "audio_eq_tone_bass", descKey: "audio_eq_tone_bass_desc"},
        {id: "vocal", icon: "audio_output", titleKey: "audio_eq_tone_vocal", descKey: "audio_eq_tone_vocal_desc"},
        {id: "air", icon: "signal_path", titleKey: "audio_eq_tone_air", descKey: "audio_eq_tone_air_desc"},
        {id: "warm", icon: "replay_gain", titleKey: "audio_eq_tone_warm", descKey: "audio_eq_tone_warm_desc"},
        {id: "flat", icon: "reset", titleKey: "audio_eq_tone_flat", descKey: "audio_eq_tone_flat_desc"}
    ]
    property var draft: null
    property var dragStart: null
    property bool previewSent: false
    property bool pending: false
    property int revision: 0
    property int selectedBand: 0
    property int activeSlot: 0
    property string activeSimpleTone: ""
    property real simpleToneIntensity: 1.0
    property string activePresetLabel: ""
    property bool bypassHeld: false
    property bool chainExpanded: false
    property var slots: [null, null]
    property var undoStacks: [[], []]
    property var redoStacks: [[], []]
    property var afterCommit: null
    property var beforeImport
    property string deletePresetName: ""
    property string errorText: ""

    spacing: Theme.spaceSm

    function t(key) { return translator.text(key, translator.language) }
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
    function submit(next, done) {
        draft = next
        afterCommit = done
        pending = true
        errorText = ""
        controller.editParametricEqualizer(++revision, next)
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
        if (!selected || pending)
            return
        activeSimpleTone = ""
        activePresetLabel = ""
        let next = copy(working)
        next.bands[selectedBand][key] = value
        edit(next)
    }
    function nudgeGain(delta) {
        if (!selected || pending || !plot.hasGain(selected.type))
            return
        const clamped = Math.max(-12, Math.min(12, Math.round((Number(selected.gain_db) + delta) * 100) / 100))
        editBand("gain_db", clamped)
    }
    function resetSelectedBand() {
        if (!selected || pending)
            return
        activeSimpleTone = ""
        activePresetLabel = ""
        let next = copy(working)
        next.bands[selectedBand].gain_db = 0
        next.bands[selectedBand].enabled = true
        edit(next)
    }
    function resetAllGains() {
        if (pending || !working.bands.length)
            return
        activeSimpleTone = "flat"
        simpleToneIntensity = 1.0
        activePresetLabel = t("audio_eq_flat")
        let next = copy(working)
        for (let i = 0; i < next.bands.length; ++i)
            next.bands[i].gain_db = 0
        edit(next)
    }
    function resetStandardBands() {
        if (pending)
            return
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
        activeSimpleTone = "flat"
        simpleToneIntensity = 1.0
        activePresetLabel = t("audio_eq_flat")
        edit(next)
    }
    function roundToneGain(gainDb, intensity) {
        const scaled = Math.round(gainDb * Math.max(0.5, Math.min(1.5, intensity)) * 10) / 10
        return Object.is(scaled, -0) || scaled === 0 ? 0 : scaled
    }
    function simpleToneGainDb(tone, hz, intensity) {
        if (tone === "flat")
            return 0
        if (tone === "bass") {
            if (hz <= 80)
                return roundToneGain(2.5, intensity)
            if (hz <= 160)
                return roundToneGain(1.6, intensity)
            if (hz <= 315)
                return roundToneGain(0.7, intensity)
            return hz >= 10000 ? roundToneGain(-0.4, intensity) : 0
        }
        if (tone === "vocal") {
            if (hz >= 800 && hz <= 2500)
                return roundToneGain(1.7, intensity)
            if (hz >= 315 && hz < 800)
                return roundToneGain(0.7, intensity)
            if (hz >= 5000 && hz <= 8000)
                return roundToneGain(-0.8, intensity)
            return hz <= 80 ? roundToneGain(-0.4, intensity) : 0
        }
        if (tone === "air") {
            if (hz >= 10000)
                return roundToneGain(2.0, intensity)
            if (hz >= 5000)
                return roundToneGain(1.1, intensity)
            return hz <= 160 ? roundToneGain(-0.5, intensity) : 0
        }
        if (hz <= 125)
            return roundToneGain(1.4, intensity)
        if (hz >= 4000)
            return roundToneGain(-0.9, intensity)
        return (hz >= 250 && hz <= 1000) ? roundToneGain(0.4, intensity) : 0
    }
    function applySimpleTone(tone, intensity) {
        if (pending)
            return
        const rate = sampleRate || 48000
        const safeIntensity = tone === "flat"
            ? 1.0
            : Math.max(0.5, Math.min(1.5, Math.round(intensity * 100) / 100))
        const nextBands = []
        const count = Math.min(standardFrequencies.length, maxBands)
        let maxBoost = 0
        for (let i = 0; i < count; ++i) {
            const hz = Number(standardFrequencies[i])
            const gain = simpleToneGainDb(tone, hz, safeIntensity)
            if (gain > maxBoost)
                maxBoost = gain
            nextBands.push({
                type: "peaking",
                frequency_hz: Math.min(hz, topFrequency),
                q: 4.32,
                gain_db: gain,
                enabled: hz * 2 < rate
            })
        }
        const autoHeadroom = working.auto_headroom !== false
        const nextPreamp = (autoHeadroom || tone === "flat") ? 0 : Math.max(-12, Math.min(0, -maxBoost))
        activeSimpleTone = tone
        simpleToneIntensity = safeIntensity
        activePresetLabel = tone === "flat" ? t("audio_eq_flat") : t("audio_eq_tone_" + tone)
        selectedBand = 0
        edit({
            preamp_db: nextPreamp,
            auto_headroom: autoHeadroom,
            bands: nextBands
        })
    }
    function nudgeSimpleToneIntensity(delta) {
        if (!activeSimpleTone || activeSimpleTone === "flat" || pending)
            return
        applySimpleTone(activeSimpleTone, Math.round((simpleToneIntensity + delta) * 100) / 100)
    }
    function beginBypassHold() {
        if (!controller || !eqEnabled || pending || dragStart)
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
    function applyBuiltinPreset(preset) {
        if (!preset || pending)
            return
        const rate = sampleRate || 48000
        let nextBands = []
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
        } else if (hasList(preset.gains)) {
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
        }
        if (!nextBands.length)
            return
        selectedBand = 0
        activeSimpleTone = ""
        activePresetLabel = builtinPresetLabel(preset.id)
        edit({
            preamp_db: 0,
            auto_headroom: true,
            bands: nextBands
        })
    }
    function addBand() {
        if (working.bands.length >= maxBands)
            return
        activeSimpleTone = ""
        activePresetLabel = ""
        let next = copy(working)
        next.bands.push({type: "peaking", frequency_hz: Math.min(1000, topFrequency), q: 1, gain_db: 0, enabled: true})
        selectedBand = next.bands.length - 1
        edit(next)
    }
    function removeBand() {
        activeSimpleTone = ""
        activePresetLabel = ""
        let next = copy(working)
        next.bands.splice(selectedBand, 1)
        selectedBand = Math.max(0, Math.min(selectedBand, next.bands.length - 1))
        edit(next)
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
        if (!same(before, next)) {
            activeSimpleTone = ""
            activePresetLabel = ""
        }
        submit(next, () => { if (!editor.same(before, next)) editor.remember(before) })
    }
    onWorkingChanged: selectedBand = Math.min(selectedBand, Math.max(0, working.bands.length - 1))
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
        onTriggered: if (editor.dragStart) {
            editor.previewSent = true
            editor.controller.previewParametricEqualizer(editor.working)
        }
    }

    Connections {
        target: editor.controller
        ignoreUnknownSignals: true
        function onEqualizerEditFinished(revision, error) {
            if (revision !== editor.revision || !editor.pending)
                return
            if (error) editor.errorText = error
            else if (editor.afterCommit) editor.afterCommit()
            editor.afterCommit = null
            editor.draft = null
            editor.pending = false
        }

    }

    Flow {
        Layout.fillWidth: true
        spacing: Theme.spaceXs
        enabled: !editor.pending && !editor.dragStart
        TextButton { objectName: "parametricEqA"; text: "A"; subtle: editor.activeSlot !== 0; checkable: true; checked: editor.activeSlot === 0
            Accessible.name: editor.t("audio_eq_compare") + " A"; onClicked: { editor.selectSlot(0); checked = Qt.binding(() => editor.activeSlot === 0) } }
        TextButton { objectName: "parametricEqB"; text: "B"; subtle: editor.activeSlot !== 1; checkable: true; checked: editor.activeSlot === 1
            Accessible.name: editor.t("audio_eq_compare") + " B"; onClicked: { editor.selectSlot(1); checked = Qt.binding(() => editor.activeSlot === 1) } }
        TextButton { objectName: "parametricEqUndo"; text: editor.t("audio_eq_undo"); subtle: true; enabled: editor.undoStacks[editor.activeSlot].length > 0; onClicked: editor.recall(true) }
        TextButton { objectName: "parametricEqRedo"; text: editor.t("audio_eq_redo"); subtle: true; enabled: editor.redoStacks[editor.activeSlot].length > 0; onClicked: editor.recall(false) }
        TextButton { objectName: "parametricEqImport"; text: editor.t("audio_eq_import"); subtle: true; onClicked: editor.transfer.show(false) }
        TextButton { objectName: "parametricEqExport"; text: editor.t("audio_eq_export"); subtle: true; onClicked: editor.transfer.show(true) }
        ToggleSwitch {
            objectName: "parametricEqHeadroom"
            text: editor.t("audio_eq_headroom"); checked: editor.working.auto_headroom
            onClicked: {
                const next = editor.copy(editor.working)
                next.auto_headroom = checked
                editor.edit(next)
            }
        }
    }

    // Quick status & control strip: hold to audition original, active preset, preamp slider
    GridLayout {
        Layout.fillWidth: true
        columns: editor.width >= 660 ? 3 : 1
        columnSpacing: 8
        rowSpacing: 8
        enabled: !editor.pending && !editor.dragStart

        Rectangle {
            id: holdBypassCard
            objectName: "parametricEqHoldBypass"
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            implicitHeight: 54
            radius: Theme.glassRadiusMd
            color: editor.bypassHeld ? Theme.glassSurfaceActive
                 : holdHover.hovered ? Theme.glassSurfaceHover
                 : Theme.glassIsland
            border.width: editor.bypassHeld ? 1.5 : 1
            border.color: editor.bypassHeld ? Theme.accentPrimary : Theme.glassBorder
            opacity: editor.eqEnabled ? 1.0 : 0.55

            Accessible.role: Accessible.Button
            Accessible.name: editor.t("audio_eq_hold_original")

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 12
                anchors.rightMargin: 12
                spacing: 10

                Glyph {
                    kind: "shuffle"
                    size: 16
                    color: editor.bypassHeld ? Theme.accentPrimary : Theme.textSecondary
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    spacing: 1
                    Label {
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                        textFormat: Text.PlainText
                        font.pixelSize: Theme.fontCaption
                        color: Theme.textMuted
                        text: editor.t("audio_eq_hold_original")
                    }
                    Label {
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                        textFormat: Text.PlainText
                        font.weight: Font.DemiBold
                        color: editor.bypassHeld ? Theme.accentPrimary : Theme.textPrimary
                        text: !editor.eqEnabled ? editor.t("audio_eq_hold_original_off")
                            : editor.bypassHeld ? editor.t("audio_eq_hold_original_active")
                            : editor.t("audio_eq_hold_original_hint")
                    }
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
        }

        Rectangle {
            objectName: "parametricEqCurrentPreset"
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            implicitHeight: 54
            radius: Theme.glassRadiusMd
            color: Theme.glassIsland
            border.width: 1
            border.color: Theme.glassBorder

            ColumnLayout {
                anchors.fill: parent
                anchors.leftMargin: 12
                anchors.rightMargin: 12
                anchors.topMargin: 8
                anchors.bottomMargin: 8
                spacing: 1
                Label {
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                    textFormat: Text.PlainText
                    font.pixelSize: Theme.fontCaption
                    color: Theme.textMuted
                    text: editor.t("audio_eq_preset")
                }
                Label {
                    objectName: "parametricEqCurrentPresetLabel"
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                    textFormat: Text.PlainText
                    font.weight: Font.DemiBold
                    color: Theme.textPrimary
                    text: editor.activePresetLabel || editor.t("audio_eq_custom")
                }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            implicitHeight: 54
            radius: Theme.glassRadiusMd
            color: Theme.glassIsland
            border.width: 1
            border.color: Theme.glassBorder

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 12
                anchors.rightMargin: 12
                spacing: 8
                Label {
                    text: editor.t("audio_eq_preamp")
                    textFormat: Text.PlainText
                    color: Theme.textSecondary
                }
                PlayerSlider {
                    id: preampSlider
                    objectName: "parametricEqPreamp"
                    Layout.fillWidth: true
                    Layout.minimumWidth: 40
                    from: -12
                    to: 12
                    stepSize: 0.1
                    baseColor: Theme.glassBorder
                    activeColor: Theme.accentPrimary
                    value: Number(editor.working.preamp_db || 0)
                    Accessible.name: editor.t("audio_eq_preamp")
                    onPressedChanged: {
                        if (!pressed) {
                            const rounded = Math.round(value * 10) / 10
                            if (Math.abs(rounded - Number(editor.working.preamp_db || 0)) > 1e-4) {
                                const next = editor.copy(editor.working)
                                next.preamp_db = rounded
                                editor.edit(next)
                            }
                            value = Qt.binding(() => Number(editor.working.preamp_db || 0))
                        }
                    }
                }
                Label {
                    Layout.preferredWidth: 56
                    horizontalAlignment: Text.AlignRight
                    textFormat: Text.PlainText
                    color: Theme.textSecondary
                    text: editor.formatGain(preampSlider.value)
                }
            }
        }
    }

    EqResponsePlot {
        id: plot
        objectName: "parametricEqPlot"
        Layout.fillWidth: true
        enabled: !editor.pending
        bands: editor.working.bands
        response: editor.curve
        selectedBand: editor.selectedBand
        topFrequency: editor.topFrequency
        onBandPressed: index => {
            editor.selectedBand = index
            editor.dragStart = editor.copy(editor.working)
            editor.previewSent = false
        }
        onBandMoved: (frequency, gain) => {
            if (!editor.dragStart) return
            const next = editor.copy(editor.working)
            const band = next.bands[editor.selectedBand]
            band.frequency_hz = Math.min(editor.topFrequency, Math.round(frequency * 100) / 100)
            if (plot.hasGain(band.type)) band.gain_db = Math.round(gain * 100) / 100
            editor.draft = next
            if (!throttle.running) throttle.start()
        }
        onBandReleased: cancelled => editor.finishDrag(cancelled)
    }

    // Quick tone feel cards + taste intensity slider
    GridLayout {
        Layout.fillWidth: true
        columns: editor.width >= 680 ? 5 : editor.width >= 420 ? 3 : 2
        columnSpacing: 8
        rowSpacing: 8
        enabled: !editor.pending && !editor.dragStart

        Repeater {
            model: editor.simpleToneOptions
            delegate: Rectangle {
                id: toneCard
                required property var modelData
                readonly property bool selected: editor.activeSimpleTone === modelData.id
                objectName: "parametricEqTone_" + modelData.id
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                implicitHeight: 56
                radius: Theme.glassRadiusMd
                color: selected ? Theme.glassSurfaceActive
                     : toneHover.hovered ? Theme.glassSurfaceHover
                     : Theme.glassIsland
                border.width: selected ? 1.5 : 1
                border.color: selected ? Theme.accentPrimary : Theme.glassBorder

                Accessible.role: Accessible.Button
                Accessible.name: editor.t(modelData.titleKey)
                Accessible.selected: selected

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 10
                    anchors.rightMargin: 10
                    spacing: 8

                    Glyph {
                        kind: toneCard.modelData.icon
                        size: 16
                        color: toneCard.selected ? Theme.accentPrimary : Theme.textSecondary
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        spacing: 1
                        Label {
                            Layout.fillWidth: true
                            elide: Text.ElideRight
                            textFormat: Text.PlainText
                            font.weight: Font.DemiBold
                            color: Theme.textPrimary
                            text: editor.t(toneCard.modelData.titleKey)
                        }
                        Label {
                            Layout.fillWidth: true
                            elide: Text.ElideRight
                            textFormat: Text.PlainText
                            font.pixelSize: Theme.fontCaption - 1
                            color: Theme.textMuted
                            text: editor.t(toneCard.modelData.descKey)
                        }
                    }
                }

                HoverHandler { id: toneHover }
                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: editor.applySimpleTone(
                        toneCard.modelData.id,
                        toneCard.selected ? editor.simpleToneIntensity : 1.0)
                }
            }
        }
    }

    Rectangle {
        Layout.fillWidth: true
        implicitHeight: intensityRow.implicitHeight + 14
        radius: Theme.glassRadiusMd
        color: Theme.glassIsland
        border.width: 1
        border.color: Theme.glassBorder
        enabled: !editor.pending && !editor.dragStart && editor.activeSimpleTone !== "" && editor.activeSimpleTone !== "flat"

        RowLayout {
            id: intensityRow
            anchors.fill: parent
            anchors.leftMargin: 12
            anchors.rightMargin: 12
            anchors.topMargin: 7
            anchors.bottomMargin: 7
            spacing: Theme.spaceXs

            Label {
                text: editor.t("audio_eq_tone_amount")
                textFormat: Text.PlainText
                color: Theme.textSecondary
            }
            TextButton {
                objectName: "parametricEqToneLess"
                text: editor.t("audio_eq_tone_less")
                subtle: true
                enabled: editor.simpleToneIntensity > 0.501
                onClicked: editor.nudgeSimpleToneIntensity(-0.1)
            }
            PlayerSlider {
                id: toneSlider
                objectName: "parametricEqToneSlider"
                Layout.fillWidth: true
                Layout.minimumWidth: 50
                from: 0.5
                to: 1.5
                stepSize: 0.05
                baseColor: Theme.glassBorder
                activeColor: Theme.accentPrimary
                value: editor.simpleToneIntensity
                Accessible.name: editor.t("audio_eq_tone_amount")
                onPressedChanged: {
                    if (!pressed && editor.activeSimpleTone !== "" && editor.activeSimpleTone !== "flat") {
                        editor.applySimpleTone(editor.activeSimpleTone, value)
                        value = Qt.binding(() => editor.simpleToneIntensity)
                    }
                }
            }
            TextButton {
                objectName: "parametricEqToneMore"
                text: editor.t("audio_eq_tone_more")
                subtle: true
                enabled: editor.simpleToneIntensity < 1.499
                onClicked: editor.nudgeSimpleToneIntensity(0.1)
            }
            Label {
                objectName: "parametricEqTonePercent"
                Layout.preferredWidth: 44
                horizontalAlignment: Text.AlignRight
                textFormat: Text.PlainText
                font.weight: Font.DemiBold
                color: Theme.textPrimary
                text: Math.round(toneSlider.value * 100) + "%"
            }
        }
    }

    // Built-in style / target / utility presets
    Rectangle {
        Layout.fillWidth: true
        visible: editor.builtinPresets.length > 0
        enabled: !editor.pending && !editor.dragStart
        implicitHeight: builtinCol.implicitHeight + 20
        radius: Theme.glassRadiusMd
        color: Theme.glassIsland
        border.width: 1
        border.color: Theme.glassBorder

        ColumnLayout {
            id: builtinCol
            anchors.fill: parent
            anchors.margins: 10
            spacing: Theme.spaceXs

            Flow {
                Layout.fillWidth: true
                spacing: Theme.spaceXs
                Label {
                    text: editor.t("audio_eq_builtin_presets")
                    textFormat: Text.PlainText
                    font.weight: Font.DemiBold
                    color: Theme.textPrimary
                    topPadding: 6
                    rightPadding: Theme.spaceXs
                }
                Repeater {
                    model: ["all", "style", "target", "utility"]
                    delegate: TextButton {
                        required property string modelData
                        objectName: "parametricEqBuiltinCat_" + modelData
                        text: editor.t("audio_eq_cat_" + modelData)
                        subtle: editor.builtinCategory !== modelData
                        cornerRadius: Theme.glassRadiusSm
                        onClicked: {
                            editor.builtinCategory = modelData
                            builtinPicker.currentIndex = editor.filteredBuiltinPresets.length > 0 ? 0 : -1
                        }
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.spaceXs
                ChoiceField {
                    id: builtinPicker
                    objectName: "parametricEqBuiltinPreset"
                    Layout.fillWidth: true
                    model: editor.filteredBuiltinPresets.map(preset => editor.builtinPresetLabel(preset.id))
                    Accessible.name: editor.t("audio_eq_builtin_presets")
                    onActivated: index => editor.applyBuiltinPreset(editor.filteredBuiltinPresets[index])
                }
                TextButton {
                    objectName: "parametricEqApplyBuiltin"
                    text: editor.t("audio_eq_apply_preset")
                    subtle: true
                    enabled: builtinPicker.currentIndex >= 0 && builtinPicker.currentIndex < editor.filteredBuiltinPresets.length
                    onClicked: editor.applyBuiltinPreset(editor.filteredBuiltinPresets[builtinPicker.currentIndex])
                }
            }
        }
    }

    // Selected band console
    Rectangle {
        id: selectedConsole
        Layout.fillWidth: true
        visible: !!editor.selected
        enabled: !editor.pending && !editor.dragStart
        implicitHeight: consoleCol.implicitHeight + 24
        radius: Theme.glassRadiusMd
        color: Theme.glassIsland
        border.width: 1
        border.color: Theme.glassBorder

        ColumnLayout {
            id: consoleCol
            anchors.fill: parent
            anchors.margins: 12
            spacing: Theme.spaceSm

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.spaceSm

                Label {
                    text: editor.t("audio_eq_selected_band")
                    textFormat: Text.PlainText
                    font.weight: Font.DemiBold
                    color: Theme.textPrimary
                }
                Label {
                    objectName: "parametricEqBandSummary"
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    elide: Text.ElideRight
                    textFormat: Text.PlainText
                    color: Theme.textMuted
                    text: editor.selected
                        ? ("#" + (editor.selectedBand + 1) + "/" + editor.working.bands.length
                           + " · " + editor.formatFrequency(editor.selected.frequency_hz)
                           + " · Q " + editor.formatDecimal(editor.selected.q, 2)
                           + (plot.hasGain(editor.selected.type) ? " · " + editor.formatGain(editor.selected.gain_db) : ""))
                        : ""
                }
                TextButton {
                    objectName: "parametricEqResetBand"
                    text: editor.t("audio_eq_reset_band")
                    subtle: true
                    onClicked: editor.resetSelectedBand()
                }
            }

            Flow {
                Layout.fillWidth: true
                spacing: Theme.spaceSm
                Column {
                    Label { text: editor.t("audio_eq_type"); color: Theme.textSecondary }
                    ChoiceField {
                        objectName: "parametricEqType"; width: 132
                        model: editor.types.map(type => editor.t("audio_eq_type_" + type))
                        currentIndex: editor.selected ? editor.types.indexOf(editor.selected.type) : -1
                        Accessible.name: editor.t("audio_eq_type")
                        onActivated: index => editor.editBand("type", editor.types[index])
                    }
                }
                Column {
                    Label { text: editor.t("audio_eq_frequency"); color: Theme.textSecondary }
                    NumericInput {
                        objectName: "parametricEqFrequency"
                        number: editor.selected ? editor.selected.frequency_hz : 20
                        minimum: 20; maximum: editor.topFrequency; decimals: 2
                        Accessible.name: editor.t("audio_eq_frequency")
                        onCommitted: value => editor.editBand("frequency_hz", value)
                    }
                }
                Column {
                    Label { text: "Q"; color: Theme.textSecondary }
                    NumericInput {
                        objectName: "parametricEqQ"
                        number: editor.selected ? editor.selected.q : 1
                        minimum: .05; maximum: 30; decimals: 2
                        Accessible.name: "Q"
                        onCommitted: value => editor.editBand("q", value)
                    }
                }
                Column {
                    Label { text: editor.t("audio_eq_gain"); color: Theme.textSecondary }
                    NumericInput {
                        objectName: "parametricEqGain"
                        number: editor.selected ? editor.selected.gain_db : 0
                        minimum: -12; maximum: 12; decimals: 2
                        enabled: !!editor.selected && plot.hasGain(editor.selected.type)
                        Accessible.name: editor.t("audio_eq_gain")
                        onCommitted: value => editor.editBand("gain_db", value)
                    }
                }
                ToggleSwitch {
                    objectName: "parametricEqBandEnabled"
                    text: editor.t("audio_eq_filter_enabled"); checked: !!editor.selected && editor.selected.enabled
                    onClicked: editor.editBand("enabled", checked)
                }
            }

            Flow {
                Layout.fillWidth: true
                spacing: Theme.spaceXs
                Repeater {
                    model: [-0.5, -0.1, 0.1, 0.5]
                    delegate: TextButton {
                        required property real modelData
                        required property int index
                        objectName: "parametricEqGainNudge_" + index
                        text: (modelData > 0 ? "+" : "") + modelData.toFixed(1)
                        subtle: true
                        enabled: !!editor.selected && plot.hasGain(editor.selected.type)
                        onClicked: editor.nudgeGain(modelData)
                    }
                }
                Rectangle {
                    width: 1
                    height: 24
                    color: Theme.glassBorderSubtle
                }
                TextButton {
                    objectName: "parametricEqQWide"
                    text: editor.t("audio_eq_q_wide")
                    subtle: !editor.selected || Math.abs(editor.selected.q - 0.71) > 0.15
                    onClicked: editor.editBand("q", 0.71)
                }
                TextButton {
                    objectName: "parametricEqQNormal"
                    text: editor.t("audio_eq_q_normal")
                    subtle: !editor.selected || Math.abs(editor.selected.q - 1.41) > 0.15
                    onClicked: editor.editBand("q", 1.41)
                }
                TextButton {
                    objectName: "parametricEqQNarrow"
                    text: editor.t("audio_eq_q_narrow")
                    subtle: !editor.selected || Math.abs(editor.selected.q - 4.32) > 0.35
                    onClicked: editor.editBand("q", 4.32)
                }
            }
        }
    }

    // Filter chain card grid
    Rectangle {
        id: filterChainCard
        Layout.fillWidth: true
        enabled: !editor.pending && !editor.dragStart
        implicitHeight: chainCol.implicitHeight + 24
        radius: Theme.glassRadiusMd
        color: Theme.glassIsland
        border.width: 1
        border.color: Theme.glassBorder

        ColumnLayout {
            id: chainCol
            anchors.fill: parent
            anchors.margins: 12
            spacing: Theme.spaceSm

            Flow {
                Layout.fillWidth: true
                spacing: Theme.spaceXs
                Item {
                    width: 16
                    height: 30
                    Glyph {
                        anchors.centerIn: parent
                        kind: "chevron_down"
                        size: 16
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
                    topPadding: 6
                }
                Label {
                    text: editor.working.bands.length + " / " + editor.maxBands
                    textFormat: Text.PlainText
                    font.pixelSize: Theme.fontCaption
                    color: Theme.textMuted
                    topPadding: 8
                    rightPadding: Theme.spaceXs
                }
                TextButton {
                    objectName: "parametricEqChainToggle"
                    text: editor.chainExpanded ? editor.t("audio_eq_collapse") : editor.t("audio_eq_expand")
                    subtle: true
                    onClicked: editor.chainExpanded = !editor.chainExpanded
                }
                TextButton {
                    objectName: "parametricEqAdd"
                    text: editor.t("audio_eq_add")
                    subtle: true
                    enabled: editor.working.bands.length < editor.maxBands
                    onClicked: editor.addBand()
                }
                TextButton {
                    objectName: "parametricEqRemove"
                    text: editor.t("audio_eq_remove")
                    subtle: true
                    enabled: !!editor.selected
                    onClicked: editor.removeBand()
                }
                TextButton {
                    objectName: "parametricEqResetGains"
                    text: editor.t("audio_eq_reset_gains")
                    subtle: true
                    enabled: editor.working.bands.length > 0
                    onClicked: editor.resetAllGains()
                }
                TextButton {
                    objectName: "parametricEqResetStandard"
                    text: editor.t("audio_eq_reset_standard")
                    subtle: true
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
                        implicitHeight: 52
                        radius: Theme.glassRadiusSm
                        color: current ? Theme.glassSurfaceActive
                             : cardHover.hovered ? Theme.glassSurfaceHover
                             : Theme.glassSurface
                        border.width: current ? 1.5 : 1
                        border.color: current ? Theme.accentPrimary : Theme.glassBorder
                        opacity: modelData.enabled ? 1.0 : 0.52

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

    RowLayout {
        Layout.fillWidth: true
        visible: editor.presets.length > 0
        enabled: !editor.pending && !editor.dragStart
        ChoiceField {
            id: saved
            objectName: "parametricEqSaved"
            Layout.fillWidth: true
            model: editor.presets.map(preset => preset.name)
            Accessible.name: editor.t("audio_eq_saved")

        }
        TextButton {
            text: editor.t("audio_eq_load"); subtle: true; enabled: saved.currentIndex >= 0
            onClicked: {
                const preset = editor.presets[saved.currentIndex]
                editor.activeSimpleTone = ""
                editor.activePresetLabel = preset.name
                editor.edit({bands: preset.bands, preamp_db: preset.preamp_db, auto_headroom: false})
            }
        }
        TextButton { text: editor.t("audio_eq_delete"); subtle: true; enabled: saved.currentIndex >= 0
            onClicked: { editor.deletePresetName = saved.currentText; editor.deletion.open() } }
    }

    Label {
        Layout.fillWidth: true
        visible: !!editor.errorText
        text: editor.errorText; textFormat: Text.PlainText; wrapMode: Text.Wrap
        color: Theme.statusError
    }

    property ConfirmationDialog deletion: ConfirmationDialog {
        title: editor.t("audio_eq_delete")
        message: editor.deletePresetName
        confirmText: editor.t("audio_eq_delete")
        onConfirmed: {
            editor.controller.removeEqualizerPreset(editor.deletePresetName)
            completed()
        }
    }
    property EqPresetDialog transfer: EqPresetDialog {
        controller: editor.controller
        translator: editor.translator
        onImportStarted: editor.beforeImport = editor.copy(editor.working)
        onImported: editor.remember(editor.beforeImport)
    }

    component NumericInput: InputField {
        id: field
        required property real number
        required property real minimum
        required property real maximum
        property int decimals: 2
        signal committed(real value)
        implicitWidth: 92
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
