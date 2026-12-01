import QtQuick
import QtTest
import "../../frontend/qt-qml/qml/components" as Components
Rectangle {
    id: scene
    width: 900; height: 1500
    color: "#0E0D14"
    readonly property var fixtures: testFixtures
    readonly property var translator: i18n
    QtObject {
        id: audio
        property var audioSettings: ({})
        property string requestedBackend: ""
        property var requestedEq: ({})
        property real requestedFade: -1
        property var requestedReplay: ({})
        property int analysisStarts: 0
        property int analysisCancels: 0
        function setAudioBackend(backend) { requestedBackend = backend }
        property var previews: []
        property var commits: []
        property var importRequest: ({})
        property bool rejectEdit: false
        signal equalizerEditFinished(int revision, string error)
        signal equalizerImportFinished(var report, string error)
        signal equalizerExportFinished(string text, string error)
        function setEqualizer(settings) {
            requestedEq = settings
            if (settings.mode)
                audioSettings = Object.assign({}, audioSettings,
                    {equalizer: Object.assign({}, audioSettings.equalizer, {mode: settings.mode})})
        }
        function equalizerResponse(parameters, rate) {
            return scene.fixtures.equalizerResponse(parameters, rate)
        }
        function previewParametricEqualizer(parameters) { previews = previews.concat([parameters]) }
        function editParametricEqualizer(revision, parameters) {
            commits = commits.concat([parameters])
            if (!rejectEdit)
                audioSettings = Object.assign({}, audioSettings,
                    {equalizer: Object.assign({}, audioSettings.equalizer, {parametric: parameters})})
            equalizerEditFinished(revision, rejectEdit ? "Unable to save test settings" : "")
        }
        function importEqualizerPreset(name, text) {
            importRequest = {name: name, text: text}
            equalizerImportFinished({name: name + " (2)", bands: 1, preamp: true, skipped: 1, unsupported: 1,
                                     warnings: [{line: 2, reason: "unsupported"}]}, "")
        }
        function exportEqualizerPreset() { equalizerExportFinished("Preamp: -2 dB\n", "") }
        function setCrossfade(seconds) { requestedFade = seconds }
        function setReplayGain(settings) { requestedReplay = settings }
        function analyzeLoudness() { ++analysisStarts }
        function cancelLoudnessAnalysis() { ++analysisCancels }
    }
    Components.AudioEngineSettings {
        id: panel
        x: 20; y: 12; width: scene.width - 40; height: implicitHeight
        controller: audio; translator: scene.translator
    }
    TestCase {
        name: "AudioEngine"
        when: windowShown
        function init() {
            audio.audioSettings = {backend: "ffmpeg", active_backend: "ffmpeg", crossfade_seconds: 0,
                crossfade_supported: true, equalizer_supported: true, restart_required: false,
                replay_gain_supported: true, replay_gain: {mode: "off", preamp_db: 0},
                replay_gain_status: {gain_db: 0, source: "off", peak_limited: false},
                loudness_analysis: {running: false, total: 0, completed: 0},
                available_bands: [true,true,true,true,true,true,true,true,true,false],
                equalizer: {enabled: true, auto_headroom: true, preamp_db: 0, gains: [0,0,0,0,0,0,0,0,0,0]}}
            audio.requestedBackend = ""; audio.requestedEq = ({}); audio.requestedFade = -1
            audio.requestedReplay = ({}); audio.analysisStarts = 0; audio.analysisCancels = 0
            audio.previews = []; audio.commits = []; audio.importRequest = ({}); audio.rejectEdit = false
            const editor = findChild(panel, "parametricEqEditor")
            editor.undoStacks = [[], []]; editor.redoStacks = [[], []]; editor.slots = [null, null]
            editor.activeSlot = 0; editor.selectedBand = 0; editor.errorText = ""
            waitForRendering(panel)
        }
        function test_bandCommandsAndUnavailableFrequency() {
            const slider = findChild(panel, "audioEqualizerBand0")
            slider.forceActiveFocus()
            keyClick(Qt.Key_Right)
            tryVerify(() => audio.requestedEq.gains !== undefined)
            compare(audio.requestedEq.gains[0], 0.5)
            compare(audio.audioSettings.equalizer.gains[0], 0)
            verify(!findChild(panel, "audioEqualizerBand9").enabled)
        }
        function test_backendPreferenceWaitsForConfirmation() {
            const choice = findChild(panel, "audioBackendChoice")
            choice.forceActiveFocus()
            keyClick(Qt.Key_Space); keyClick(Qt.Key_Down); keyClick(Qt.Key_Return)
            tryCompare(audio, "requestedBackend", "qt")
            compare(audio.audioSettings.active_backend, "ffmpeg")
            let settings = Object.assign({}, audio.audioSettings)
            settings.backend = "qt"; settings.restart_required = true
            audio.audioSettings = settings
            verify(findChild(panel, "audioBackendRestartNotice").visible)
        }
        function test_layout() {
            for (const width of [640, 900]) {
                scene.width = width
                waitForRendering(panel)
                for (let i = 0; i < 10; ++i) {
                    const slider = findChild(panel, "audioEqualizerBand" + i)
                    const point = slider.mapToItem(panel, 0, 0)
                    verify(point.x >= 0 && point.x + slider.width <= panel.width)
                    verify(point.y >= 0 && point.y + slider.height <= panel.height)
                }
            }
            scene.width = 900
            waitForRendering(panel)
            const screenshot = scene.fixtures.screenshotPath("audio-engine")
            if (screenshot) grabImage(scene).save(screenshot)
        }
        function test_fallbackDisablesDspAndKeepsSettings() {
            let settings = Object.assign({}, audio.audioSettings)
            settings.active_backend = "qt"; settings.equalizer_supported = false; settings.crossfade_supported = false
            settings.replay_gain_supported = false; settings.replay_gain = {mode: "album", preamp_db: 3}
            audio.audioSettings = settings
            verify(!findChild(panel, "audioEqualizerEnabled").enabled)
            verify(!findChild(panel, "audioCrossfadeSlider").enabled)
            verify(!findChild(panel, "audioReplayGainMode").enabled)
            verify(!findChild(panel, "audioReplayGainPreamp").enabled)
            verify(findChild(panel, "audioReplayGainStatus").text.indexOf(scene.translator.text("audio_replay_source_unavailable", scene.translator.language)) >= 0)
            compare(audio.audioSettings.replay_gain.mode, "album")
            compare(audio.audioSettings.equalizer.gains.length, 10)
        }
        function openProfessional() {
            audio.audioSettings = Object.assign({}, audio.audioSettings,
                {sample_rate: 48000, equalizer: Object.assign({}, audio.audioSettings.equalizer,
                 {parametric: {preamp_db: 0, auto_headroom: false, bands:
                    [{type: "peaking", frequency_hz: 1000, gain_db: 4, q: 1, enabled: true}]}})})
            mouseClick(findChild(panel, "audioEqProfessional"))
            compare(audio.requestedEq.mode, "parametric")
            const editor = findChild(panel, "parametricEqEditor")
            const plot = findChild(editor, "parametricEqPlot")
            tryVerify(() => editor.visible && editor.curve.length > 100 &&
                      Math.abs(plot.width - (panel.width - 36)) < 1 && plot.height > 150)
            return editor
        }
        function test_parametricDragThrottleAndUndoRedo() {
            const editor = openProfessional()
            const plot = findChild(editor, "parametricEqPlot")
            const x = Math.round(plot.xAt(1000)), y = Math.round(plot.yAt(4))
            mousePress(plot, x, y)
            mouseMove(plot, x + 35, y - 12)
            mouseMove(plot, x + 42, y - 23)
            tryVerify(() => audio.previews.length >= 1)
            verify(audio.previews.length <= 3)
            compare(audio.commits.length, 0)
            mouseMove(plot, x + 52, y - 26)
            const latest = editor.working.bands[0]
            mouseRelease(plot, x + 52, y - 26)
            compare(audio.commits.length, 1)
            compare(audio.commits[0].bands[0].frequency_hz, latest.frequency_hz)
            compare(audio.commits[0].bands[0].gain_db, latest.gain_db)
            verify(latest.frequency_hz > 1000 && latest.gain_db > 4,
                   JSON.stringify({band: latest, plot: [plot.width, plot.height], press: [x, y]}))
            const undo = findChild(editor, "parametricEqUndo")
            const redo = findChild(editor, "parametricEqRedo")
            verify(undo.enabled)
            mouseClick(undo)
            compare(editor.working.bands[0].frequency_hz, 1000)
            verify(!undo.enabled && redo.enabled)
            mouseClick(redo)
            compare(editor.working.bands[0].frequency_hz, latest.frequency_hz)
            const screenshot = scene.fixtures.screenshotPath("parametric-eq")
            if (screenshot) grabImage(scene).save(screenshot)
        }
        function test_parametricLayoutAcrossLocales() {
            const editor = openProfessional()
            const startLanguage = scene.translator.language
            for (const [locale, width] of [["en", 640], ["zh", 900]]) {
                scene.translator.language = locale
                scene.width = width
                waitForRendering(panel)
                for (const name of ["parametricEqPlot", "parametricEqFrequency", "parametricEqType", "parametricEqBandEnabled"]) {
                    const control = findChild(editor, name)
                    const position = control.mapToItem(editor, 0, 0)
                    verify(position.x >= 0 && position.x + control.width <= editor.width + 1)
                }
                const screenshot = scene.fixtures.screenshotPath("parametric-eq-" + locale)
                if (screenshot) grabImage(scene).save(screenshot)
            }
            scene.translator.language = startLanguage
            scene.width = 900
        }
        function test_parametricNumbersABAndFailedCommit() {
            const editor = openProfessional()
            mouseClick(findChild(editor, "parametricEqB"))
            compare(editor.activeSlot, 1)
            const field = findChild(editor, "parametricEqFrequency")
            field.forceActiveFocus()
            field.text = "1032.75"
            keyClick(Qt.Key_Return)
            tryVerify(() => editor.working.bands[0].frequency_hz === 1032.75)
            mouseClick(findChild(editor, "parametricEqA"))
            compare(editor.working.bands[0].frequency_hz, 1000)
            mouseClick(findChild(editor, "parametricEqB"))
            compare(editor.working.bands[0].frequency_hz, 1032.75)
            const enabled = findChild(editor, "parametricEqBandEnabled")
            audio.rejectEdit = true
            mouseClick(enabled)
            verify(editor.working.bands[0].enabled)
            verify(editor.errorText.includes("Unable to save"))
            audio.rejectEdit = false
            mouseClick(enabled)
            verify(!editor.working.bands[0].enabled)
        }
        function test_parametricImportExportAndBasicSwitch() {
            const editor = openProfessional()
            mouseClick(findChild(editor, "parametricEqImport"))
            const dialog = editor.transfer
            tryVerify(() => dialog.visible)
            const name = findChild(dialog.contentItem, "parametricEqPresetName")
            const text = findChild(dialog.contentItem, "parametricEqPresetText")
            name.text = "<b>Headphones</b>"
            text.text = "Filter: ON PK Fc 1000 Hz Gain 3 dB Q 1"
            mouseClick(findChild(dialog.contentItem, "parametricEqImportSubmit"))
            compare(audio.importRequest.name, name.text)
            const report = findChild(dialog.contentItem, "parametricEqImportReport")
            verify(report.text.includes("<b>Headphones</b> (2)"))
            compare(report.textFormat, Text.PlainText)
            mouseClick(findChild(dialog.contentItem, "parametricEqTransferClose"))
            mouseClick(findChild(editor, "parametricEqExport"))
            tryCompare(text, "text", "Preamp: -2 dB\n")
            verify(text.readOnly)
            mouseClick(findChild(dialog.contentItem, "parametricEqTransferClose"))
            mouseClick(findChild(panel, "audioEqBasic"))
            compare(audio.requestedEq.mode, "basic")
            verify(findChild(panel, "audioEqualizerBand0").visible)
            verify(!editor.visible)
        }
        function test_replayGainAndAnalysisCommands() {
            const choice = findChild(panel, "audioReplayGainMode")
            choice.forceActiveFocus()
            keyClick(Qt.Key_Space); keyClick(Qt.Key_Down); keyClick(Qt.Key_Return)
            tryCompare(audio.requestedReplay, "mode", "track")
            compare(audio.audioSettings.replay_gain.mode, "off")
            mouseClick(findChild(panel, "audioAnalyzeLoudness"))
            compare(audio.analysisStarts, 1)
            let settings = Object.assign({}, audio.audioSettings)
            settings.replay_gain = {mode: "track", preamp_db: 0}
            settings.replay_gain_status = {gain_db: 0, source: "missing", peak_limited: false}
            settings.loudness_analysis = {running: true, completed: 1, total: 3, cancelling: false}
            audio.audioSettings = settings
            verify(findChild(panel, "audioReplayGainStatus").text.indexOf(scene.translator.text("audio_replay_source_missing", scene.translator.language)) >= 0)
            verify(!findChild(panel, "audioAnalyzeLoudness").enabled)
            mouseClick(findChild(panel, "audioCancelLoudness"))
            compare(audio.analysisCancels, 1)
            const preamp = findChild(panel, "audioReplayGainPreamp")
            preamp.forceActiveFocus(); keyClick(Qt.Key_Right)
            tryVerify(() => audio.requestedReplay.preamp_db === 0.5)
        }
    }
}
