import QtQuick
import QtTest
import "../../frontend/qt-qml/qml/components" as Components
Rectangle {
    id: scene
    width: 1000; height: 720
    color: "#0E0D14"
    readonly property var fixtures: testFixtures
    readonly property var translator: i18n
    QtObject {
        id: outputStub
        property var devices: [
            {id: "speaker", name: "Built-in Speakers", is_default: true},
            {id: "headset", name: "USB Headset", is_default: false}
        ]
        property var output: ({selected_id: "", active_id: "speaker", available: true})
        property bool busy: false
        property string error: ""
        property string requested: ""
        function select(id, port) { requested = id }
    }
    QtObject {
        id: audio
        property real playbackRate: 1.0
        property bool playbackRateSupported: true
        function setPlaybackRate(rate) { playbackRate = rate }
        property var audioSettings: ({})
        property var audioTelemetry: ({})
        property var subscriptions: []
        function setAudioTelemetryVisible(view, visible) {
            subscriptions = subscriptions.concat([visible])
            if (!visible) audioTelemetry = ({})
        }
        property var requestedEq: ({})
        property real requestedFade: -1
        property var requestedReplay: ({})
        property var requestedRack: ({})
        property string persistedRack: ""
        property bool rejectRack: false
        signal dspRackEditFinished(string error)
        function setDspRack(patch) {
            requestedRack = patch
            if (rejectRack) {
                dspRackEditFinished("<b>Unable to save rack</b>")
                return
            }
            const effects = Object.assign({}, audioSettings.effects)
            for (const key of Object.keys(patch))
                effects[key] = key === "order" ? patch[key] : Object.assign({}, effects[key], patch[key])
            persistedRack = JSON.stringify(effects)
            audioSettings = Object.assign({}, audioSettings, {effects: effects})
            dspRackEditFinished("")
        }
        property var requestedExtension: ({})
        function setExtensionDsp(patch) {
            requestedExtension = patch
            const status = audioSettings.extension_dsp_status
            if (patch.order) {
                audioSettings = Object.assign({}, audioSettings,
                    {extension_dsp_status: Object.assign({}, status, {order: patch.order})})
            } else {
                const nodes = Object.assign({}, status.nodes)
                const previous = nodes[patch.id]
                nodes[patch.id] = Object.assign({}, previous, patch.hasOwnProperty("enabled") ? {enabled: patch.enabled}
                    : {parameters: previous.parameters.map(p => patch.parameters.hasOwnProperty(p.id)
                        ? Object.assign({}, p, {value: patch.parameters[p.id]}) : p)})
                audioSettings = Object.assign({}, audioSettings,
                    {extension_dsp_status: Object.assign({}, status, {nodes: nodes})})
            }
            dspRackEditFinished("")
        }
        property var convolutionRequest: ({})
        property url fileRequest: ""
        property var pendingConvolution: null
        signal convolutionEditFinished(string error)
        function chooseConvolutionFile(file) {
            fileRequest = file
            setConvolution({path: decodeURIComponent(String(file).substring(7))})
        }
        function setConvolution(patch) {
            convolutionRequest = patch
            const updated = Object.assign({}, audioSettings.convolution || {}, patch)
            if (patch.path) {
                pendingConvolution = updated
                audioSettings = Object.assign({}, audioSettings, {
                    convolution_status: {state: "loading", pending_path: patch.path}})
                return
            }
            if (patch.path === "") {
                updated.enabled = false
                pendingConvolution = null
            }
            audioSettings = Object.assign({}, audioSettings, {convolution: updated,
                convolution_status: updated.path ? {state: "ready", channels: 4, sample_rate: 48000, taps: 870}
                                                 : {state: "empty"}})
            convolutionEditFinished("")
        }
        function finishConvolution(error) {
            if (error) {
                audioSettings = Object.assign({}, audioSettings, {
                    convolution_status: {state: "error", error: error}})
            } else {
                audioSettings = Object.assign({}, audioSettings, {convolution: pendingConvolution,
                    convolution_status: {state: "ready", channels: 4, sample_rate: 48000, taps: 870}})
            }
            pendingConvolution = null
            convolutionEditFinished(error)
        }
        property int analysisStarts: 0
        property int analysisCancels: 0
        property var previews: []
        property var commits: []
        property var importRequest: ({})
        property var saveRequest: ({})
        property string removedPreset: ""
        property bool rejectEdit: false
        signal equalizerEditFinished(int revision, string error)
        signal equalizerImportFinished(var report, string error)
        signal equalizerSaveFinished(string name, string error)
        signal equalizerExportFinished(string text, string error)
        function setEqualizer(settings) {
            requestedEq = settings
            if (settings.mode || settings.hasOwnProperty("enabled")) {
                audioSettings = Object.assign({}, audioSettings,
                    {equalizer: Object.assign({}, audioSettings.equalizer,
                        settings.mode ? {mode: settings.mode} : {},
                        settings.hasOwnProperty("enabled") ? {enabled: settings.enabled} : {})})
            }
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
        function saveEqualizerPreset(name, overwrite) {
            saveRequest = {name: name, overwrite: Boolean(overwrite)}
            const list = (audioSettings.eq_presets || []).slice()
            const current = audioSettings.equalizer.parametric
            let savedName = name
            if (overwrite) {
                const idx = list.findIndex(p => String(p.name).toLowerCase() === name.toLowerCase())
                if (idx >= 0) {
                    savedName = list[idx].name
                    list[idx] = {name: savedName, preamp_db: current.preamp_db, bands: current.bands}
                } else {
                    list.push({name: savedName, preamp_db: current.preamp_db, bands: current.bands})
                }
            } else {
                list.push({name: savedName, preamp_db: current.preamp_db, bands: current.bands})
            }
            audioSettings = Object.assign({}, audioSettings, {eq_presets: list})
            equalizerSaveFinished(savedName, "")
        }
        function removeEqualizerPreset(name) {
            removedPreset = name
            const list = (audioSettings.eq_presets || []).filter(p => p.name !== name)
            audioSettings = Object.assign({}, audioSettings, {eq_presets: list})
        }
        function exportEqualizerPreset() { equalizerExportFinished("Preamp: -2 dB\n", "") }
        function setCrossfade(seconds) { requestedFade = seconds }
        function setReplayGain(settings) { requestedReplay = settings }
        function analyzeLoudness() { ++analysisStarts }
        function cancelLoudnessAnalysis() { ++analysisCancels }
    }
    Flickable {
        id: viewport
        width: 1000; height: 700; contentHeight: 2400
    }
    Component {
        id: temporaryPath
        Components.AudioSignalPathView {
            controller: audio
            translator: scene.translator
            path: audio.audioSettings.signal_path || ({})
        }
    }
    Components.AudioEngineSettings {
        id: panel
        x: 20; y: 12; width: scene.width - 40; height: scene.height - 24
        controller: audio
        audioOutput: outputStub
        translator: scene.translator
    }
    TestCase {
        name: "AudioEngine"
        when: windowShown
        function scrollToItem(item) {
            verify(item !== null)
            const scroll = findChild(panel, "audioDetailScroll")
            if (scroll && scroll.contentItem) {
                const flick = scroll.contentItem
                const pos = item.mapToItem(flick.contentItem, 0, 0)
                const maxY = Math.max(0, flick.contentHeight - flick.height)
                flick.contentY = Math.max(0, Math.min(maxY, pos.y + item.height / 2 - flick.height / 2))
                waitForRendering(panel)
            }
        }
        function selectModule(id) {
            panel.activeModule = id
            const scroll = findChild(panel, "audioDetailScroll")
            if (scroll && scroll.contentItem)
                scroll.contentItem.contentY = 0
            waitForRendering(panel)
        }
        function init() {
            scene.width = 1000
            scene.height = 720
            scene.translator.language = "zh"
            panel.visible = true
            panel.connected = true
            panel.enabled = true
            panel.viewport = null
            panel.activeModule = "dsp_rack"
            panel.dspPending = false
            panel.dspErrorText = ""
            viewport.contentY = 0
            outputStub.output = {selected_id: "", active_id: "speaker", available: true}
            outputStub.busy = false
            outputStub.error = ""
            outputStub.requested = ""
            audio.audioTelemetry = ({})
            audio.subscriptions = []
            audio.playbackRate = 1.0
            audio.playbackRateSupported = true
            audio.audioSettings = {active_backend: "ffmpeg", crossfade_seconds: 0, sample_rate: 48000,
                crossfade_supported: true, equalizer_supported: true, effects_supported: true,
                effects: {order: ["equalizer", "compressor", "crossfeed", "stereo_field", "channel_matrix"],
                          compressor: {enabled: false, threshold_db: -18, ratio: 3},
                          crossfeed: {enabled: false, amount: 0.3}, stereo_field: {enabled: false, width: 1},
                          channel_matrix: {enabled: false, mono: false}},
                replay_gain_supported: true, replay_gain: {mode: "off", preamp_db: 0},
                replay_gain_status: {gain_db: 0, source: "off", peak_limited: false},
                loudness_analysis: {running: false, total: 0, completed: 0},
                available_bands: Array(30).fill(true).concat([false]),
                equalizer: {enabled: true, mode: "parametric", auto_headroom: true, preamp_db: 0, gains: Array(31).fill(0),
                            parametric: {preamp_db: 0, auto_headroom: true,
                                         bands: [{type: "peaking", frequency_hz: 1000, gain_db: 0, q: 1, enabled: true}]}}}
            panel.promotedParametric = false
            audio.requestedEq = ({}); audio.requestedFade = -1
            audio.requestedReplay = ({}); audio.analysisStarts = 0; audio.analysisCancels = 0
            audio.requestedRack = ({}); audio.persistedRack = ""; audio.rejectRack = false
            audio.requestedExtension = ({})
            audio.convolutionRequest = ({}); audio.fileRequest = ""; audio.pendingConvolution = null
            audio.convolutionEditFinished("")
            audio.previews = []; audio.commits = []; audio.importRequest = ({}); audio.saveRequest = ({}); audio.removedPreset = ""; audio.rejectEdit = false
            const editor = findChild(panel, "parametricEqEditor")
            editor.undoStacks = [[], []]; editor.redoStacks = [[], []]; editor.slots = [null, null]
            editor.activeSlot = 0; editor.selectedBand = 0; editor.errorText = ""
            editor.chainExpanded = false; editor.activePresetLabel = ""; editor.activePresetKey = ""
            editor.presetBaseBands = null; editor.simpleToneIntensity = 1.0; editor.bypassHeld = false
            editor.builtinCategory = "all"; editor.userChoseMode = false; editor.viewMode = "parametric"
            editor.saveBusy = false; editor.saveErrorText = ""; editor.revision = 0; editor.commitCallbacks = ({})
            editor.draft = null; editor.dragStart = null; editor.sliderDragStart = null; editor.wheelCommitStart = null
            waitForRendering(panel)
        }
        function showSignalPath() {
            const rack = {order: ["compressor", "convolution", "equalizer"],
                modules: {compressor: {active: true, clippingRisk: true}, equalizer: {active: true},
                    convolution: {active: true, taps: 1024, latency_frames: 0}},
                headroom: {active: true, gain_db: -2}, limiter: {active: true}}
            function route(role, rate, gain) {
                return {role: role, decode: {format: "flac", sample_rate: rate, channels: 2, bit_depth: 24},
                    replay_gain: {mode: "track", gain_db: gain, source: "tag"}}
            }
            audio.audioSettings = Object.assign({}, audio.audioSettings, {signal_path: {
                supported: true, routes: [route("outgoing", 44100, -3), route("incoming", 48000, 0)],
                rack: rack, resampler_bypassed: false, limiter_lookahead_frames: 192,
                output: {device: "<b>USB DAC</b>", driver: "ALSA", mode: "shared", sample_rate: 48000, callback_sample_rate: 48000},
                bit_perfect_candidate: false, bit_perfect_reasons: ["sample_rate_mismatch", "crossfade"]
            }})
        }
        function test_navigationBadgesAndSafetyStage() {
            const countBadge = findChild(panel, "audioActiveCountBadge")
            const statusBadge = findChild(panel, "audioEngineStatusBadge")
            verify(countBadge.visible)
            compare(panel.activeModuleCount, 1)
            verify(findChild(panel, "dspFixedSafetySection").visible)
            verify(!findChild(panel, "dspResetOrder").enabled)

            mouseClick(findChild(panel, "audioNav_output"))
            compare(panel.activeModule, "output")
            verify(findChild(panel, "settingsAudioOutputPicker").visible)

            mouseClick(findChild(panel, "audioNav_dsp_rack"))
            compare(panel.activeModule, "dsp_rack")
            mouseClick(findChild(panel, "dspToggle_compressor"))
            compare(panel.activeModuleCount, 2)

            panel.connected = false
            compare(panel.engineStatusKind, "disconnected")
            verify(statusBadge.visible)
            panel.connected = true
            compare(panel.engineStatusKind, "ready")
        }
        function test_signalPathAndTelemetryRendering() {
            showSignalPath()
            selectModule("signal_path")
            tryVerify(() => audio.subscriptions.length === 1 && audio.subscriptions[0])
            const path = audio.audioSettings.signal_path
            const outgoing = findChild(panel, "audioPathRoute_outgoing")
            verify(outgoing.text.includes("44100") && outgoing.text.includes("-3.0 dB") && outgoing.text.includes("24"))
            verify(findChild(panel, "audioPathRoute_incoming").text.includes("0.0 dB"))
            const device = findChild(panel, "audioPathOutput")
            verify(device.text.includes("<b>USB DAC</b>") && device.text.includes("48000"))
            compare(device.textFormat, Text.PlainText)
            const resampler = findChild(panel, "audioPathResampler")
            compare(resampler.text, panel.t("audio_path_resampling"))
            verify(findChild(panel, "audioPathBitPerfect").text.includes(panel.t("audio_path_reason_sample_rate_mismatch")))
            const order = findChild(panel, "audioPathRack").text
            verify(order.indexOf(panel.t("audio_dsp_compressor")) < order.indexOf(panel.t("audio_dsp_equalizer")))
            verify(order.includes(panel.t("audio_path_risk")))
            verify(order.includes(panel.t("audio_convolution_path").arg(1024).arg(0)))
            const compressor = Object.assign({}, path.rack.modules.compressor, {gainReductionDb: 5.25})
            const rack = Object.assign({}, path.rack, {
                modules: Object.assign({}, path.rack.modules, {compressor: compressor}),
                limiter: {active: true, engaged: true, gainReductionDb: 2},
                headroom: {active: true, gain_db: -2, engaged: true}
            })
            audio.audioTelemetry = {available: true, peak: .5, rms: .25, rack: rack, pre_limiter_overload: true}
            compare(findChild(panel, "audioMeter_peak").text, panel.t("audio_path_meter_peak") + " · -6.0 dBFS")
            verify(findChild(panel, "audioMeter_rms").text.includes("-12.0 dBFS"))
            verify(findChild(panel, "audioMeter_compressor_gr").text.includes("5.3 dB"))
            verify(findChild(panel, "audioMeter_limiter_gr").text.includes("2.0 dB"))
            verify(findChild(panel, "audioPathMeterAlerts").text.includes(panel.t("audio_path_limiter_engaged")))
            waitForRendering(panel)
            const screenshot = scene.fixtures.screenshotPath("signal-path")
            if (screenshot) grabImage(scene).save(screenshot)
        }
        function test_signalTelemetryVisibilityAndDestruction() {
            showSignalPath()
            selectModule("signal_path")
            panel.viewport = viewport
            tryCompare(audio, "subscriptions", [true])
            panel.visible = false
            tryCompare(audio, "subscriptions", [true, false])
            panel.visible = true
            tryCompare(audio, "subscriptions", [true, false, true])
            viewport.contentY = 900
            tryCompare(audio, "subscriptions", [true, false, true, false])
            viewport.contentY = 0
            tryCompare(audio, "subscriptions", [true, false, true, false, true])
            panel.enabled = false
            tryCompare(audio, "subscriptions", [true, false, true, false, true, false])
            const view = temporaryPath.createObject(scene)
            tryCompare(audio, "subscriptions", [true, false, true, false, true, false, true])
            view.destroy()
            tryCompare(audio, "subscriptions", [true, false, true, false, true, false, true, false])
            panel.enabled = true
            tryCompare(audio, "subscriptions", [true, false, true, false, true, false, true, false, true])
            selectModule("dsp_rack")
            tryCompare(audio, "subscriptions", [true, false, true, false, true, false, true, false, true, false])
        }
        function cleanup() {
            panel.enabled = true
            panel.viewport = null
            audio.audioSettings = ({})
        }
        function test_legacyBasicModeAutoPromotesToParametric() {
            audio.audioSettings = Object.assign({}, audio.audioSettings,
                {equalizer: {enabled: true, auto_headroom: true, preamp_db: 0, gains: Array(31).fill(0)}})
            selectModule("equalizer")
            compare(audio.requestedEq.mode, "parametric")
            verify(findChild(panel, "audioEqBasic") === null)
            verify(findChild(panel, "audioEqProfessional") === null)
            verify(findChild(panel, "parametricEqEditor").visible)
        }
        function test_layout() {
            for (const width of [640, 1000, 1360]) {
                scene.width = width
                selectModule("dsp_rack")
                for (const name of ["dspToggle_crossfeed", "dspEdit_stereo_field", "dspDown_channel_matrix", "dspResetOrder"]) {
                    const control = findChild(panel, name)
                    const position = control.mapToItem(panel, 0, 0)
                    verify(position.x >= 0 && position.x + control.width <= panel.width + 1)
                }
                selectModule("equalizer")
                const editor = findChild(panel, "parametricEqEditor")
                editor.switchViewMode("graphic10")
                waitForRendering(panel)
                for (const name of ["graphicEqPreviewPlot", "graphicEqFaders", "parametricEqPreamp", "parametricEqSavePreset"]) {
                    const control = findChild(editor, name)
                    const point = control.mapToItem(panel, 0, 0)
                    verify(point.x >= 0 && point.x + control.width <= panel.width + 1)
                }
                editor.switchViewMode("parametric")
                waitForRendering(panel)
                for (const name of ["parametricEqPlot", "parametricEqPreamp", "parametricEqAdd", "parametricEqResetStandard"]) {
                    const control = findChild(editor, name)
                    const point = control.mapToItem(panel, 0, 0)
                    verify(point.x >= 0 && point.x + control.width <= panel.width + 1)
                }
            }
            scene.width = 1000
            selectModule("dsp_rack")
            scene.translator.language = "zh"
            waitForRendering(panel)
            let screenshot = scene.fixtures.screenshotPath("audio-engine")
            if (screenshot) grabImage(scene).save(screenshot)
            scene.translator.language = "en"
            waitForRendering(panel)
            screenshot = scene.fixtures.screenshotPath("audio-engine-en")
            if (screenshot) grabImage(scene).save(screenshot)
        }
        function test_unsupportedCapabilitiesDisableControlsAndKeepSettings() {
            let settings = Object.assign({}, audio.audioSettings)
            settings.equalizer_supported = false; settings.crossfade_supported = false
            settings.replay_gain_supported = false; settings.replay_gain = {mode: "album", preamp_db: 3}
            settings.effects_supported = false
            audio.audioSettings = settings
            verify(!findChild(panel, "dspToggle_compressor").enabled)
            selectModule("equalizer")
            verify(!findChild(panel, "audioEqualizerEnabled").enabled)
            selectModule("playback")
            verify(!findChild(panel, "audioCrossfadeSlider").enabled)
            selectModule("replay_gain")
            verify(!findChild(panel, "audioReplayGainMode").enabled)
            verify(!findChild(panel, "audioReplayGainPreamp").enabled)
            verify(findChild(panel, "audioReplayGainStatus").text.indexOf(scene.translator.text("audio_replay_source_unavailable", scene.translator.language)) >= 0)
            compare(audio.audioSettings.effects.compressor.threshold_db, -18)
            compare(audio.audioSettings.replay_gain.mode, "album")
            compare(audio.audioSettings.equalizer.gains.length, 31)
        }
        function test_dspRackToggleParametersAndPersistedOrder() {
            const rack = findChild(panel, "audioDspRack")
            const toggle = findChild(rack, "dspToggle_compressor")
            scrollToItem(toggle)
            verify(!toggle.checked)
            mouseClick(toggle)
            compare(audio.requestedRack.compressor.enabled, true)
            verify(toggle.checked)

            const editComp = findChild(rack, "dspEdit_compressor")
            scrollToItem(editComp)
            mouseClick(editComp)
            compare(panel.activeModule, "compressor")
            waitForRendering(panel)
            const threshold = findChild(panel, "dspNumber_threshold_db")
            scrollToItem(threshold)
            threshold.forceActiveFocus()
            threshold.text = "-24.5"
            keyClick(Qt.Key_Return)
            tryCompare(threshold, "text", "-24.5")
            compare(audio.requestedRack.compressor.threshold_db, -24.5)
            compare(audio.audioSettings.effects.compressor.ratio, 3)

            selectModule("dsp_rack")
            const upComp = findChild(rack, "dspUp_compressor")
            scrollToItem(upComp)
            mouseClick(upComp)
            compare(audio.requestedRack.order.join(), "compressor,equalizer,crossfeed,stereo_field,channel_matrix")
            verify(!upComp.enabled)
            const resetBtn = findChild(rack, "dspResetOrder")
            verify(resetBtn.enabled)

            const editMatrix = findChild(rack, "dspEdit_channel_matrix")
            scrollToItem(editMatrix)
            mouseClick(editMatrix)
            compare(panel.activeModule, "channel_matrix")
            waitForRendering(panel)
            const mono = findChild(panel, "dspMatrix_mono")
            scrollToItem(mono)
            mono.forceActiveFocus()
            keyClick(Qt.Key_Space)
            compare(audio.requestedRack.channel_matrix.mono, true, JSON.stringify(audio.requestedRack))

            selectModule("dsp_rack")
            const restored = JSON.parse(audio.persistedRack)
            audio.audioSettings = Object.assign({}, audio.audioSettings, {effects: {}})
            audio.audioSettings = Object.assign({}, audio.audioSettings, {effects: restored})
            compare(rack.order[0], "compressor")
            verify(findChild(rack, "dspToggle_compressor").checked)
            scrollToItem(resetBtn)
            mouseClick(resetBtn)
            compare(audio.requestedRack.order.join(), "equalizer,compressor,crossfeed,stereo_field,channel_matrix")
            verify(!resetBtn.enabled)

            const editCompAfter = findChild(rack, "dspEdit_compressor")
            scrollToItem(editCompAfter)
            mouseClick(editCompAfter)
            tryVerify(() => findChild(panel, "dspNumber_threshold_db") !== null)
            compare(findChild(panel, "dspNumber_threshold_db").text, "-24.5")
            selectModule("dsp_rack")
            waitForRendering(panel)
            const screenshot = scene.fixtures.screenshotPath("dsp-rack")
            if (screenshot) grabImage(scene).save(screenshot)
        }
        function test_convolutionWavSettings() {
            const effects = Object.assign({}, audio.audioSettings.effects,
                {order: audio.audioSettings.effects.order.concat(["convolution"])})
            audio.audioSettings = Object.assign({}, audio.audioSettings,
                {effects: effects, convolution: {path: "", normalize: true, trim_db: 0, mix: 1, enabled: false}})
            const toggle = findChild(panel, "dspToggle_convolution")
            scrollToItem(toggle)
            verify(!toggle.enabled)
            const editConv = findChild(panel, "dspEdit_convolution")
            scrollToItem(editConv)
            mouseClick(editConv)
            compare(panel.activeModule, "convolution")
            waitForRendering(panel)
            const dialog = findChild(panel, "convolutionFileDialog")
            dialog.selectedFile = scene.fixtures.convolutionFixture()
            dialog.accepted()
            compare(String(audio.fileRequest), String(dialog.selectedFile))
            compare(audio.audioSettings.convolution_status.state, "loading")
            verify(findChild(panel, "convolutionLoadState").visible)
            verify(!findChild(panel, "convolutionNormalize").enabled)
            audio.finishConvolution("")
            const moduleToggle = findChild(panel, "dspModuleToggle_convolution")
            tryVerify(() => moduleToggle.enabled)
            const path = findChild(panel, "convolutionPath")
            verify(path.text.includes("Room & hall.wav"))
            compare(path.textFormat, Text.PlainText)
            verify(findChild(panel, "convolutionLoadState").text.includes("870"))
            scrollToItem(moduleToggle)
            mouseClick(moduleToggle)
            compare(audio.convolutionRequest.enabled, true)
            verify(moduleToggle.checked)

            const normalize = findChild(panel, "convolutionNormalize")
            scrollToItem(normalize)
            mouseClick(normalize)
            compare(audio.convolutionRequest.normalize, false)
            const trim = findChild(panel, "convolution_trim_db")
            scrollToItem(trim)
            trim.forceActiveFocus()
            trim.text = "-7.5"
            keyClick(Qt.Key_Return)
            compare(audio.convolutionRequest.trim_db, -7.5)
            const mix = findChild(panel, "convolution_mix")
            scrollToItem(mix)
            mix.forceActiveFocus()
            mix.text = "25"
            keyClick(Qt.Key_Return)
            compare(audio.convolutionRequest.mix, 0.25)

            const confirmed = path.text
            audio.chooseConvolutionFile("file:///tmp/broken.wav")
            audio.finishConvolution("convolution_invalid_wave")
            const error = findChild(panel, "convolutionError")
            compare(error.text, panel.t("convolution_invalid_wave"))
            compare(error.textFormat, Text.PlainText)
            compare(path.text, confirmed)
            verify(moduleToggle.checked)

            selectModule("dsp_rack")
            const upConv = findChild(panel, "dspUp_convolution")
            scrollToItem(upConv)
            mouseClick(upConv)
            compare(audio.requestedRack.order[4], "convolution")
            selectModule("convolution")
            waitForRendering(panel)
            const screenshot = scene.fixtures.screenshotPath("convolution")
            if (screenshot) grabImage(scene).save(screenshot)
            mouseClick(findChild(panel, "convolutionClear"))
            compare(audio.convolutionRequest.path, "")
            verify(!moduleToggle.checked && !moduleToggle.enabled)
        }
        function test_extensionDspControlsAndSignalPathFault() {
            const id = "example.dsp/gain"
            const name = "<b>Gain</b>"
            const nodes = {}
            nodes[id] = {name: name, enabled: false, error: "",
                         parameters: [{id: "gain", name: "Multiplier", minimum: 0, maximum: 2, value: 1}]}
            const order = audio.audioSettings.effects.order.concat([id])
            audio.audioSettings = Object.assign({}, audio.audioSettings,
                {extension_dsp_status: {order: order, nodes: nodes}})
            waitForRendering(panel)
            const toggle = findChild(panel, "dspToggle_" + id)
            compare(toggle.contentItem.textFormat, Text.PlainText)
            compare(toggle.text, name)
            mouseClick(toggle)
            compare(audio.requestedExtension.id, id)
            compare(audio.requestedExtension.enabled, true)
            mouseClick(findChild(panel, "dspUp_" + id))
            compare(audio.requestedExtension.order[order.length - 2], id)
            verify(findChild(panel, "dspResetOrder").enabled)
            mouseClick(findChild(panel, "dspResetOrder"))
            compare(audio.requestedExtension.order[order.length - 1], id)
            waitForRendering(panel)
            mouseClick(findChild(panel, "dspEdit_" + id))
            compare(panel.activeModule, id)
            waitForRendering(panel)
            tryVerify(() => Boolean(findChild(panel, "dspNumber_gain")))
            const gain = findChild(panel, "dspNumber_gain")
            gain.forceActiveFocus()
            gain.selectAll()
            keyClick(Qt.Key_2)
            keyClick(Qt.Key_Return)
            compare(audio.requestedExtension.parameters.gain, 2)

            showSignalPath()
            selectModule("signal_path")
            const path = audio.audioSettings.signal_path
            const modules = Object.assign({}, path.rack.modules)
            modules[id] = {name: name, active: true}
            let rack = Object.assign({}, path.rack, {modules: modules, order: path.rack.order.concat([id])})
            audio.audioSettings = Object.assign({}, audio.audioSettings, {signal_path: Object.assign({}, path, {rack: rack})})
            verify(findChild(panel, "audioPathRack").text.includes(name))
            const failedModules = Object.assign({}, modules)
            failedModules[id] = {name: name, active: false, error: "extension_dsp_non_finite"}
            rack = Object.assign({}, path.rack, {modules: failedModules})
            audio.audioSettings = Object.assign({}, audio.audioSettings, {signal_path: Object.assign({}, path, {rack: rack})})
            tryVerify(() => Boolean(findChild(panel, "audioPathDspFault")))
            const fault = findChild(panel, "audioPathDspFault")
            compare(fault.textFormat, Text.PlainText)
            verify(fault.text.includes(name) && fault.text.includes(panel.t("extension_dsp_non_finite")))
        }
        function test_dspRackFailedSaveRestoresConfirmedControls() {
            const rack = findChild(panel, "audioDspRack")
            audio.rejectRack = true
            const toggle = findChild(rack, "dspToggle_crossfeed")
            mouseClick(toggle)
            verify(!toggle.checked)
            const message = findChild(rack, "dspRackError")
            verify(message.visible)
            compare(message.text, "<b>Unable to save rack</b>")
            compare(message.textFormat, Text.PlainText)
            compare(panel.engineStatusKind, "fault")
            mouseClick(findChild(rack, "dspDown_crossfeed"))
            compare(rack.order[2], "crossfeed")
            mouseClick(findChild(rack, "dspEdit_crossfeed"))
            waitForRendering(panel)
            const amount = findChild(panel, "dspNumber_amount")
            amount.forceActiveFocus()
            amount.text = "0.8"
            keyClick(Qt.Key_Return)
            compare(audio.requestedRack.crossfeed.amount, 0.8)
            compare(amount.text, "0.3")
            compare(findChild(panel, "dspModuleError").textFormat, Text.PlainText)
        }
        function openProfessional() {
            scene.height = 1400
            selectModule("equalizer")
            audio.audioSettings = Object.assign({}, audio.audioSettings,
                {sample_rate: 48000, equalizer: Object.assign({}, audio.audioSettings.equalizer,
                 {mode: "parametric", parametric: {preamp_db: 0, auto_headroom: false, bands:
                    [{type: "peaking", frequency_hz: 1000, gain_db: 4, q: 1, enabled: true}]}})})
            const editor = findChild(panel, "parametricEqEditor")
            const plot = findChild(editor, "parametricEqPlot")
            tryVerify(() => editor.visible && editor.curve.length > 100 && plot.width > 300 && plot.height > 150)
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
            for (const [locale, width] of [["en", 640], ["zh", 1000]]) {
                scene.translator.language = locale
                scene.width = width
                waitForRendering(panel)
                for (const name of ["parametricEqPlot", "parametricEqFrequency", "parametricEqType", "parametricEqBandEnabled"]) {
                    const control = findChild(editor, name)
                    const position = control.mapToItem(editor, 0, 0)
                    verify(position.x >= 0 && position.x + control.width <= editor.width + 1,
                           name + " out of bounds: " + JSON.stringify({x: position.x, w: control.width, editorW: editor.width}))
                }
                const screenshot = scene.fixtures.screenshotPath("parametric-eq-" + locale)
                if (screenshot) grabImage(scene).save(screenshot)
            }
            scene.translator.language = startLanguage
            scene.width = 1000
        }
        function test_parametricConsoleCardsFormattingAndStandardReset() {
            scene.height = 1400
            selectModule("equalizer")
            audio.audioSettings = Object.assign({}, audio.audioSettings,
                {sample_rate: 48000, equalizer: Object.assign({}, audio.audioSettings.equalizer,
                 {mode: "parametric", parametric: {preamp_db: 0, auto_headroom: false, bands: [
                     {type: "peaking", frequency_hz: 500, gain_db: 2, q: 1.4139137850156492, enabled: true},
                     {type: "high_shelf", frequency_hz: 8000, gain_db: -1.5, q: 0.71, enabled: true}
                 ]}})})
            const editor = findChild(panel, "parametricEqEditor")
            tryVerify(() => editor.visible)
            waitForRendering(panel)
            compare(findChild(editor, "parametricEqQ").text, "1.41")
            verify(!editor.chainExpanded)

            const chainToggle = findChild(editor, "parametricEqChainToggle")
            scrollToItem(chainToggle)
            mouseClick(chainToggle)
            verify(editor.chainExpanded)
            waitForRendering(panel)

            const bandCard1 = findChild(editor, "parametricEqBandCard1")
            scrollToItem(bandCard1)
            mouseClick(bandCard1)
            compare(editor.selectedBand, 1)
            compare(findChild(editor, "parametricEqFrequency").text, "8000")

            const qNarrow = findChild(editor, "parametricEqQNarrow")
            scrollToItem(qNarrow)
            mouseClick(qNarrow)
            tryVerify(() => Math.abs(editor.working.bands[1].q - 4.32) < 0.01)

            const resetGains = findChild(editor, "parametricEqResetGains")
            scrollToItem(resetGains)
            mouseClick(resetGains)
            compare(editor.working.bands[0].gain_db, 0)
            compare(editor.working.bands[1].gain_db, 0)

            const resetStd = findChild(editor, "parametricEqResetStandard")
            scrollToItem(resetStd)
            mouseClick(resetStd)
            compare(editor.working.bands.length, 31)
            verify(!findChild(editor, "parametricEqAdd").enabled)
        }
        function test_intensityHoldBypassAndCollapsibleChain() {
            scene.height = 1100
            const vocalGains = Array(31).fill(0)
            vocalGains[17] = 3.0
            const presets = [
                {id: "flat", category: "style", gains: Array(31).fill(0)},
                {id: "vocal", category: "style", gains: vocalGains}
            ]
            audio.audioSettings = Object.assign({}, audio.audioSettings,
                scene.fixtures.jsonRoundTrip({sample_rate: 48000, builtin_eq_presets: presets}))
            selectModule("equalizer")
            const editor = findChild(panel, "parametricEqEditor")
            tryVerify(() => editor.visible)
            editor.switchViewMode("graphic10")
            waitForRendering(panel)
            verify(!editor.chainExpanded)

            const picker = findChild(editor, "parametricEqBuiltinPreset")
            picker.activated(1)
            compare(editor.viewMode, "graphic10")
            compare(editor.working.bands.length, 10)
            compare(editor.working.bands[5].gain_db, 3.0)
            compare(findChild(editor, "parametricEqCurrentPresetLabel").text, editor.t("audio_eq_vocal"))

            const toneMore = findChild(editor, "parametricEqToneMore")
            scrollToItem(toneMore)
            mouseClick(toneMore)
            compare(Math.round(editor.simpleToneIntensity * 100), 110)
            verify(editor.working.bands[5].gain_db > 3.0)

            const toneLess = findChild(editor, "parametricEqToneLess")
            scrollToItem(toneLess)
            mouseClick(toneLess)
            compare(Math.round(editor.simpleToneIntensity * 100), 100)

            const hold = findChild(editor, "parametricEqHoldBypass")
            scrollToItem(hold)
            mousePress(hold)
            verify(editor.bypassHeld)
            verify(audio.previews.length >= 1)
            compare(audio.previews[audio.previews.length - 1].bands.length, 0)
            mouseRelease(hold)
            verify(!editor.bypassHeld)
            compare(audio.previews[audio.previews.length - 1].bands.length, 10)

            picker.activated(0)
            compare(editor.working.bands[5].gain_db, 0)

            editor.switchViewMode("parametric")
            waitForRendering(panel)
            const toggle = findChild(editor, "parametricEqChainToggle")
            scrollToItem(toggle)
            mouseClick(toggle)
            verify(editor.chainExpanded)
            scrollToItem(toggle)
            mouseClick(toggle)
            verify(!editor.chainExpanded)
        }
        function test_builtinPresetCategoriesAndApply() {
            scene.height = 1400
            const vocalGains = Array(31).fill(0)
            vocalGains[17] = 3
            const presets = [
                {id: "flat", category: "style", gains: Array(31).fill(0)},
                {id: "vocal", category: "style", gains: vocalGains},
                {id: "harman_2018", category: "target", gains: Array(31).fill(1.5)},
                {id: "sub_cleanup", category: "utility", preamp_db: 0, bands: [
                    {type: "high_pass", frequency_hz: 28, q: 0.7, gain_db: 0, enabled: true},
                    {type: "low_shelf", frequency_hz: 70, q: 0.8, gain_db: 1.5, enabled: true}
                ]}
            ]
            // Exercise C++ QVariantList serialization just like live backend snapshots.
            const livePatch = scene.fixtures.jsonRoundTrip({sample_rate: 48000, builtin_eq_presets: presets})
            audio.audioSettings = Object.assign({}, audio.audioSettings, livePatch)

            selectModule("equalizer")
            const editor = findChild(panel, "parametricEqEditor")
            tryVerify(() => editor.visible)

            const catTarget = findChild(editor, "parametricEqBuiltinCat_target")
            scrollToItem(catTarget)
            mouseClick(catTarget)
            compare(editor.unifiedPresets.length, 1)
            compare(editor.unifiedPresets[0].id, "harman_2018")
            findChild(editor, "parametricEqBuiltinPreset").activated(0)
            compare(editor.viewMode, "graphic31")
            compare(editor.working.bands.length, 31)
            compare(editor.working.bands[17].gain_db, 1.5)

            const catStyle = findChild(editor, "parametricEqBuiltinCat_style")
            scrollToItem(catStyle)
            mouseClick(catStyle)
            const proPicker = findChild(editor, "parametricEqBuiltinPreset")
            proPicker.currentIndex = 1
            const applyBuiltin = findChild(editor, "parametricEqApplyBuiltin")
            scrollToItem(applyBuiltin)
            mouseClick(applyBuiltin)
            compare(editor.working.bands.length, 31)
            compare(editor.working.bands[17].gain_db, 3)

            const catUtility = findChild(editor, "parametricEqBuiltinCat_utility")
            scrollToItem(catUtility)
            mouseClick(catUtility)
            compare(editor.unifiedPresets.length, 1)
            compare(editor.unifiedPresets[0].id, "sub_cleanup")
            scrollToItem(applyBuiltin)
            mouseClick(applyBuiltin)
            compare(editor.viewMode, "parametric")
            compare(editor.working.bands.length, 2)
            compare(editor.working.bands[0].type, "high_pass")
            compare(editor.working.bands[1].gain_db, 1.5)
        }
        function test_graphicFadersDragDoubleClickResetAndModeSwitch() {
            scene.height = 720
            const flat31 = Array.from({length: 31}, (_, i) => ({
                type: "peaking",
                frequency_hz: [20,25,31,40,50,63,80,100,125,160,200,250,315,400,500,630,800,1000,1250,1600,2000,2500,3150,4000,5000,6300,8000,10000,12500,16000,20000][i],
                gain_db: 0, q: 4.32, enabled: true
            }))
            audio.audioSettings = Object.assign({}, audio.audioSettings, {
                sample_rate: 48000,
                equalizer: {enabled: true, mode: "parametric", auto_headroom: true, preamp_db: 0, gains: Array(31).fill(0),
                            parametric: {preamp_db: 0, auto_headroom: true, bands: flat31}}
            })
            selectModule("equalizer")
            const editor = findChild(panel, "parametricEqEditor")
            tryVerify(() => editor.visible)
            compare(editor.viewMode, "graphic10")
            waitForRendering(panel)

            const faderHit0 = findChild(editor, "graphicEqFaderHit_0")
            verify(faderHit0 !== null)
            scrollToItem(faderHit0)
            const fx = Math.round(faderHit0.width / 2)
            mousePress(faderHit0, fx, Math.round(faderHit0.height * 0.25))
            mouseMove(faderHit0, fx, Math.round(faderHit0.height * 0.20))
            mouseRelease(faderHit0, fx, Math.round(faderHit0.height * 0.20))
            compare(editor.working.bands.length, 10)
            verify(editor.working.bands[0].gain_db > 4.0)

            mouseDoubleClickSequence(faderHit0, fx, Math.round(faderHit0.height * 0.5))
            compare(editor.working.bands[0].gain_db, 0)

            const mode31 = findChild(editor, "parametricEqMode_graphic31")
            scrollToItem(mode31)
            mouseClick(mode31)
            compare(editor.viewMode, "graphic31")
            compare(editor.working.bands.length, 31)

            const modeParam = findChild(editor, "parametricEqMode_parametric")
            scrollToItem(modeParam)
            mouseClick(modeParam)
            compare(editor.viewMode, "parametric")
            compare(editor.working.bands.length, 5)
        }
        function test_autoEnableEqOnEditWhenDisabled() {
            scene.height = 1200
            audio.audioSettings = Object.assign({}, audio.audioSettings, {
                sample_rate: 48000,
                equalizer: {enabled: false, mode: "parametric", auto_headroom: true, preamp_db: 0, gains: Array(31).fill(0),
                            parametric: {preamp_db: 0, auto_headroom: true, bands: Array.from({length: 10}, (_, i) => ({
                                type: "peaking", frequency_hz: [31,63,125,250,500,1000,2000,4000,8000,16000][i], gain_db: 0, q: 1.41, enabled: true
                            }))}}
            })
            selectModule("equalizer")
            const editor = findChild(panel, "parametricEqEditor")
            tryVerify(() => editor.visible)
            const banner = findChild(editor, "parametricEqOffBanner")
            verify(banner.visible)

            const faderHit2 = findChild(editor, "graphicEqFaderHit_2")
            mousePress(faderHit2, Math.round(faderHit2.width / 2), Math.round(faderHit2.height * 0.25))
            mouseRelease(faderHit2, Math.round(faderHit2.width / 2), Math.round(faderHit2.height * 0.25))
            compare(audio.requestedEq.enabled, true)
            verify(!banner.visible)
        }
        function test_savePresetDialogAndDelete() {
            scene.height = 1200
            const editor = openProfessional()
            mouseClick(findChild(editor, "parametricEqSavePreset"))
            const dialog = findChild(editor, "parametricEqSaveDialog")
            tryVerify(() => dialog.visible)
            const nameInput = findChild(dialog.contentItem, "parametricEqSaveName")
            nameInput.text = "Warm Club"
            mouseClick(findChild(dialog.contentItem, "parametricEqSaveConfirm"))
            compare(audio.saveRequest.name, "Warm Club")
            compare(audio.saveRequest.overwrite, false)
            tryVerify(() => !dialog.visible)
            compare(audio.audioSettings.eq_presets.length, 1)
            compare(findChild(editor, "parametricEqCurrentPresetLabel").text, "Warm Club")

            // Overwrite hint & overwrite = true on duplicate name
            mouseClick(findChild(editor, "parametricEqSavePreset"))
            tryVerify(() => dialog.visible)
            nameInput.text = "warm club"
            verify(dialog.duplicateExists)
            mouseClick(findChild(dialog.contentItem, "parametricEqSaveConfirm"))
            compare(audio.saveRequest.overwrite, true)
            compare(audio.audioSettings.eq_presets.length, 1)

            // Filter by Saved and delete
            mouseClick(findChild(editor, "parametricEqBuiltinCat_saved"))
            const picker = findChild(editor, "parametricEqBuiltinPreset")
            compare(picker.count, 1)
            picker.currentIndex = 0
            mouseClick(findChild(editor, "parametricEqDeletePreset"))
            tryVerify(() => editor.deletion.visible)
            editor.deletion.confirmed()
            compare(audio.removedPreset, "Warm Club")
            compare(audio.audioSettings.eq_presets.length, 0)
        }
        function test_parametricCanvasGestures() {
            const editor = openProfessional()
            const plot = findChild(editor, "parametricEqPlot")
            // Double-click empty area adds a peaking band
            const addX = Math.round(plot.xAt(250)), addY = Math.round(plot.yAt(-3))
            mouseDoubleClickSequence(plot, addX, addY)
            compare(editor.working.bands.length, 2)
            compare(editor.selectedBand, 1)

            // Double-click node resets its gain to 0
            const node0X = Math.round(plot.xAt(1000)), node0Y = Math.round(plot.yAt(4))
            mouseDoubleClickSequence(plot, node0X, node0Y)
            compare(editor.working.bands[0].gain_db, 0)

            // Shift+drag locks frequency while changing gain
            const zeroY = Math.round(plot.yAt(0))
            mousePress(plot, node0X, zeroY, Qt.LeftButton, Qt.ShiftModifier)
            mouseMove(plot, node0X + 60, zeroY - 25, 0, Qt.ShiftModifier)
            mouseRelease(plot, node0X + 60, zeroY - 25, Qt.LeftButton, Qt.ShiftModifier)
            compare(editor.working.bands[0].frequency_hz, 1000)
            verify(editor.working.bands[0].gain_db > 0)

            // Wheel over node adjusts Q
            const prevQ = editor.working.bands[0].q
            const curNodeY = Math.round(plot.yAt(editor.working.bands[0].gain_db))
            mouseWheel(plot, node0X, curNodeY, 0, 120)
            verify(editor.working.bands[0].q > prevQ)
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
        function test_parametricImportExport() {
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
            verify(editor.visible)
        }
        function test_replayGainAndAnalysisCommands() {
            selectModule("replay_gain")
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
