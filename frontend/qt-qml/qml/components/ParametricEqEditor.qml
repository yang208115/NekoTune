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
    required property int sampleRate
    readonly property real topFrequency: Math.max(20.01, Math.min(20000, (sampleRate || 48000) * .499))
    readonly property var working: draft || parameters || ({bands: [], preamp_db: 0, auto_headroom: true})
    readonly property var selected: working.bands[selectedBand] || null
    readonly property var curve: visible && controller
        ? controller.equalizerResponse(working, sampleRate || 48000) : []
    readonly property var types: ["peaking", "low_shelf", "high_shelf", "low_pass", "high_pass", "notch"]
    property var draft: null
    property var dragStart: null
    property bool previewSent: false
    property bool pending: false
    property int revision: 0
    property int selectedBand: 0
    property int activeSlot: 0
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
        let next = copy(working)
        next.bands[selectedBand][key] = value
        edit(next)
    }
    function addBand() {
        let next = copy(working)
        next.bands.push({type: "peaking", frequency_hz: Math.min(1000, topFrequency), q: 1, gain_db: 0, enabled: true})
        selectedBand = next.bands.length - 1
        edit(next)
    }
    function removeBand() {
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
        submit(next, () => { if (!editor.same(before, next)) editor.remember(before) })
    }
    onWorkingChanged: selectedBand = Math.min(selectedBand, Math.max(0, working.bands.length - 1))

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

    Flow {
        Layout.fillWidth: true
        spacing: Theme.spaceXs
        enabled: !editor.pending && !editor.dragStart
        Label { text: editor.t("audio_eq_preamp") + " (dB)"; color: Theme.textSecondary; topPadding: 8 }
        NumericInput {
            objectName: "parametricEqPreamp"; number: editor.working.preamp_db
            minimum: -12; maximum: 12; Accessible.name: editor.t("audio_eq_preamp")
            onCommitted: value => {
                const next = editor.copy(editor.working)
                next.preamp_db = value
                editor.edit(next)
            }
        }
        CheckBox {
            text: editor.t("audio_eq_headroom"); checked: editor.working.auto_headroom
            palette.windowText: Theme.textPrimary
            onClicked: {
                const next = editor.copy(editor.working)
                next.auto_headroom = checked
                editor.edit(next)
            }
        }
    }

    RowLayout {
        Layout.fillWidth: true
        enabled: !editor.pending && !editor.dragStart
        ChoiceField {
            objectName: "parametricEqBand"; Layout.fillWidth: true
            model: editor.working.bands.map((band, i) => (i + 1) + "   " + Number(band.frequency_hz).toFixed(2) + " Hz")
            currentIndex: editor.selectedBand
            Accessible.name: editor.t("audio_eq_filter")
            onActivated: index => editor.selectedBand = index
        }
        TextButton { objectName: "parametricEqAdd"; text: editor.t("audio_eq_add"); subtle: true; enabled: editor.working.bands.length < 24; onClicked: editor.addBand() }
        TextButton { text: editor.t("audio_eq_remove"); subtle: true; enabled: !!editor.selected; onClicked: editor.removeBand() }
    }

    Flow {
        Layout.fillWidth: true
        visible: !!editor.selected
        enabled: !editor.pending && !editor.dragStart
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
                minimum: 20; maximum: editor.topFrequency; Accessible.name: editor.t("audio_eq_frequency")
                onCommitted: value => editor.editBand("frequency_hz", value)
            }
        }
        Column {
            Label { text: "Q"; color: Theme.textSecondary }
            NumericInput {
                objectName: "parametricEqQ"
                number: editor.selected ? editor.selected.q : 1
                minimum: .05; maximum: 30; Accessible.name: "Q"
                onCommitted: value => editor.editBand("q", value)
            }
        }
        Column {
            Label { text: editor.t("audio_eq_gain"); color: Theme.textSecondary }
            NumericInput {
                objectName: "parametricEqGain"
                number: editor.selected ? editor.selected.gain_db : 0
                minimum: -12; maximum: 12
                enabled: editor.selected && plot.hasGain(editor.selected.type)
                Accessible.name: editor.t("audio_eq_gain")
                onCommitted: value => editor.editBand("gain_db", value)
            }
        }
        CheckBox {
            objectName: "parametricEqBandEnabled"
            text: editor.t("audio_eq_filter_enabled"); checked: !!editor.selected && editor.selected.enabled
            palette.windowText: Theme.textPrimary
            onClicked: editor.editBand("enabled", checked)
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
        signal committed(real value)
        implicitWidth: 86
        text: String(number)
        selectByMouse: true
        validator: DoubleValidator { bottom: field.minimum; top: field.maximum; locale: "C"; notation: DoubleValidator.StandardNotation }
        onNumberChanged: text = String(number)
        onEditingFinished: {
            const parsed = Number(text)
            if (acceptableInput && text.length && Number.isFinite(parsed))
                committed(parsed)
            text = String(number)
        }
    }
}
