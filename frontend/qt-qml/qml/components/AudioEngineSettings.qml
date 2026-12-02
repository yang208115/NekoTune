pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: root
    objectName: "audioEngineSettings"
    required property var controller
    required property var translator
    property var audioOutput: null
    property bool connected: true
    property Flickable viewport: null
    property string activeModule: "dsp_rack"

    readonly property var settings: controller ? (controller.audioSettings || ({})) : ({})
    readonly property bool hasAudioSettings: Boolean(controller) && Object.keys(settings).length > 0
    readonly property var eq: settings.equalizer || ({})
    readonly property bool professional: eq.mode === "parametric"
    readonly property var replayGain: settings.replay_gain || ({})
    readonly property var replayStatus: settings.replay_gain_status || ({})
    readonly property var analysis: settings.loudness_analysis || ({})
    readonly property var rack: settings.effects || ({})
    readonly property var extensionDsp: settings.extension_dsp_status || ({})
    readonly property var nodes: extensionDsp.nodes || ({})
    readonly property var convolution: settings.convolution || ({})
    readonly property var convolutionStatus: settings.convolution_status || ({})
    readonly property var signalPath: settings.signal_path || ({})
    readonly property var gains: eq.gains || [0, 0, 0, 0, 0, 0, 0, 0, 0, 0]
    property var pendingGains: null
    readonly property var shownGains: pendingGains || gains
    readonly property var frequencies: settings.frequencies || [31, 62, 125, 250, 500, 1000, 2000, 4000, 8000, 16000]
    readonly property var presetValues: [[0,0,0,0,0,0,0,0,0,0], [6,5,4,2,0,0,0,0,0,0], [-2,-2,-1,0,2,3,3,2,0,-1], [0,0,0,-1,-1,0,1,3,4,4]]
    readonly property var presetNames: ["flat", "bass", "vocal", "bright"]

    readonly property var builtinDefaultOrder: ["equalizer", "compressor", "crossfeed", "stereo_field", "channel_matrix", "convolution"]
    readonly property var builtinModuleIds: ["dsp_rack", "signal_path", "output", "replay_gain", "playback", "equalizer", "compressor", "crossfeed", "stereo_field", "channel_matrix", "convolution"]
    readonly property var order: extensionDsp.order || rack.order || ["equalizer", "compressor", "crossfeed", "stereo_field", "channel_matrix", "convolution"]
    readonly property var defaultOrder: {
        const current = order || []
        const next = []
        for (const id of builtinDefaultOrder) {
            if (current.indexOf(id) >= 0)
                next.push(id)
        }
        for (const id of current) {
            if (next.indexOf(id) < 0)
                next.push(id)
        }
        return next
    }
    readonly property bool isDefaultOrder: JSON.stringify(order) === JSON.stringify(defaultOrder)
    readonly property var extensionNodeIds: (order || []).filter(id => Boolean(nodes[id]))

    property bool dspPending: false
    property string dspErrorText: ""

    readonly property var numericFields: ({
        compressor: [
            ["threshold_db", -60, 0, -18, "dB"], ["ratio", 1, 20, 3, ""],
            ["attack_ms", 0.1, 200, 10, "ms"], ["release_ms", 5, 2000, 100, "ms"],
            ["knee_db", 0, 24, 6, "dB"], ["makeup_db", -12, 24, 0, "dB"], ["mix", 0, 1, 1, ""]
        ],
        crossfeed: [["amount", 0, 1, 0.3, ""], ["cutoff_hz", 20, 20000, 700, "Hz"]],
        stereo_field: [["width", 0, 2, 1, ""], ["mid_db", -12, 12, 0, "dB"], ["side_db", -12, 12, 0, "dB"]]
    })
    readonly property var matrixFields: ["mono", "swap", "mute_l", "mute_r", "invert_l", "invert_r"]

    readonly property int activeModuleCount: {
        let count = 0
        for (const id of (order || [])) {
            if (isEffectOn(id))
                ++count
        }
        return count
    }

    readonly property bool anyNodeFault: Object.keys(nodes).some(id => Boolean(nodes[id] && nodes[id].error))
    readonly property string engineStatusKind: {
        if (!connected)
            return "disconnected"
        if (dspErrorText !== "" || Boolean(convolutionStatus.error) || anyNodeFault
                || Boolean(analysis.error) || Boolean(audioOutput && audioOutput.error))
            return "fault"
        if (dspPending || convolutionStatus.state === "loading" || Boolean(analysis.running)
                || Boolean(audioOutput && audioOutput.busy))
            return "busy"
        return "ready"
    }
    readonly property color engineStatusColor: engineStatusKind === "ready" ? Theme.statusSuccess
                                             : engineStatusKind === "busy" ? Theme.accentPrimary
                                             : Theme.statusError

    readonly property var activeNode: nodes[activeModule] || null
    readonly property bool activeNodeHasFault: Boolean(activeNode && activeNode.error)
    readonly property bool isEffectDetailModule: ["compressor", "crossfeed", "stereo_field", "channel_matrix"].indexOf(activeModule) >= 0 || Boolean(activeNode)

    readonly property string outputDeviceTitle: {
        if (audioOutput) {
            const out = audioOutput.output || ({})
            const devices = audioOutput.devices || []
            const device = devices.find(item => item.id === out.active_id)
            if (device) {
                const port = (device.ports || []).find(item => item.id === out.active_port_id)
                if (port)
                    return (port.kind ? t("audio_output_kind_" + port.kind) : String(port.name)) + " · " + String(device.name)
                return String(device.name)
            }
            if (out.selected_port_name || out.selected_name)
                return String(out.selected_port_name || out.selected_name)
        }
        if (signalPath.output && signalPath.output.device)
            return String(signalPath.output.device)
        return t("audio_output_system_default")
    }
    readonly property string outputDeviceSubtitle: {
        const out = signalPath.output || ({})
        if (out.sample_rate > 0) {
            const khz = (out.sample_rate % 1000 === 0)
                ? String(out.sample_rate / 1000)
                : (out.sample_rate / 1000).toFixed(1)
            return t("audio_path_output_" + (out.mode || "shared")) + " · " + khz + " kHz"
        }
        if (audioOutput && !connected)
            return t("audio_status_disconnected")
        return t("audio_output_auto_shared")
    }

    readonly property var navGroups: [
        {
            titleKey: "audio_nav_group_chain",
            items: [
                {id: "dsp_rack", icon: "dsp_rack", titleKey: "audio_dsp_rack", subtitleKey: "audio_dsp_rack_subtitle", categoryKey: "audio_module_category_dsp", toggleId: ""},
                {id: "signal_path", icon: "signal_path", titleKey: "audio_path_title", subtitleKey: "audio_path_subtitle", categoryKey: "audio_module_category_chain", toggleId: ""}
            ]
        },
        {
            titleKey: "audio_nav_group_input",
            items: [
                {id: "replay_gain", icon: "replay_gain", titleKey: "audio_replay_gain", subtitleKey: "audio_replay_subtitle", categoryKey: "audio_module_category_playback", toggleId: "replay_gain"},
                {id: "playback", icon: "playback_rate", titleKey: "audio_playback_control", subtitleKey: "audio_playback_subtitle", categoryKey: "audio_module_category_playback", toggleId: ""}
            ]
        },
        {
            titleKey: "audio_nav_group_tone",
            items: [
                {id: "equalizer", icon: "audio_engine", titleKey: "audio_dsp_equalizer", subtitleKey: "audio_eq_subtitle", categoryKey: "audio_module_category_dsp", toggleId: "equalizer"},
                {id: "compressor", icon: "replay_gain", titleKey: "audio_dsp_compressor", subtitleKey: "audio_compressor_subtitle", categoryKey: "audio_module_category_dsp", toggleId: "compressor"}
            ]
        },
        {
            titleKey: "audio_nav_group_stage",
            items: [
                {id: "crossfeed", icon: "audio_output", titleKey: "audio_dsp_crossfeed", subtitleKey: "audio_crossfeed_subtitle", categoryKey: "audio_module_category_dsp", toggleId: "crossfeed"},
                {id: "stereo_field", icon: "stereo_field", titleKey: "audio_dsp_stereo_field", subtitleKey: "audio_stereo_field_subtitle", categoryKey: "audio_module_category_dsp", toggleId: "stereo_field"},
                {id: "channel_matrix", icon: "channel_matrix", titleKey: "audio_dsp_channel_matrix", subtitleKey: "audio_channel_matrix_subtitle", categoryKey: "audio_module_category_dsp", toggleId: "channel_matrix"}
            ]
        },
        {
            titleKey: "audio_nav_group_space",
            items: [
                {id: "convolution", icon: "convolution", titleKey: "audio_dsp_convolution", subtitleKey: "audio_convolution_subtitle", categoryKey: "audio_module_category_dsp", toggleId: "convolution"}
            ]
        }
    ]

    implicitWidth: 860
    implicitHeight: 620

    onExtensionNodeIdsChanged: {
        if (builtinModuleIds.indexOf(activeModule) < 0 && extensionNodeIds.indexOf(activeModule) < 0)
            activeModule = "dsp_rack"
    }

    function t(key) { return translator.text(key, translator.language) }
    function chooseEqMode(mode) {
        gainTimer.stop(); preampTimer.stop(); pendingGains = null
        if (controller)
            controller.setEqualizer({mode: mode})
    }
    function presetIndex() {
        for (let i = 0; i < presetValues.length; ++i) {
            if (presetValues[i].every((value, band) => Math.abs(value - root.gains[band]) < 0.01))
                return i
        }
        return 4
    }
    function queueGain(index, value) {
        let values = shownGains.slice()
        values[index] = Math.round(value * 10) / 10
        pendingGains = values
        gainTimer.restart()
    }
    function isEffectOn(effectId) {
        if (effectId === "replay_gain")
            return Boolean(replayGain.mode && replayGain.mode !== "off")
        if (nodes[effectId])
            return Boolean(nodes[effectId].requested_enabled ?? nodes[effectId].enabled)
        if (effectId === "equalizer")
            return Boolean(eq.enabled)
        if (effectId === "convolution")
            return Boolean(convolution.enabled)
        return Boolean((rack[effectId] || {}).enabled)
    }
    function canToggleEffect(effectId) {
        if (!connected || dspPending)
            return false
        if (effectId === "equalizer")
            return Boolean(settings.equalizer_supported)
        if (effectId === "convolution")
            return Boolean(settings.effects_supported) && Boolean(convolution.path) && convolutionStatus.state !== "loading"
        if (!settings.effects_supported)
            return false
        const node = nodes[effectId]
        if (node && node.error && !isEffectOn(effectId))
            return false
        return true
    }
    function submitRack(patch, external) {
        if (!controller || !enabled || !connected || dspPending)
            return
        dspErrorText = ""
        dspPending = true
        if (external)
            controller.setExtensionDsp(patch)
        else
            controller.setDspRack(patch)
    }
    function toggleEffect(effectId, nextEnabled) {
        if (!controller || !enabled || !connected || dspPending)
            return
        if (nodes[effectId]) {
            submitRack({id: effectId, enabled: nextEnabled}, true)
        } else if (effectId === "equalizer") {
            controller.setEqualizer({enabled: nextEnabled})
        } else if (effectId === "convolution") {
            dspErrorText = ""
            controller.setConvolution({enabled: nextEnabled})
        } else {
            const patch = {}
            patch[effectId] = {enabled: nextEnabled}
            submitRack(patch, false)
        }
    }
    function setEffectParameter(effectId, key, value) {
        if (nodes[effectId]) {
            const values = {}
            values[key] = value
            submitRack({id: effectId, parameters: values}, true)
            return
        }
        const patch = {}
        patch[effectId] = {}
        patch[effectId][key] = value
        submitRack(patch, false)
    }
    function moveEffect(index, step) {
        const updated = order.slice()
        const target = index + step
        if (target < 0 || target >= updated.length)
            return
        const moving = updated[index]
        updated[index] = updated[target]
        updated[target] = moving
        submitRack({order: updated}, Boolean(Object.keys(nodes).length))
    }
    function resetEffectOrder() {
        if (isDefaultOrder)
            return
        submitRack({order: defaultOrder.slice()}, Boolean(Object.keys(nodes).length))
    }
    function effectParameter(effectId, key, fallback) {
        const node = nodes[effectId]
        if (node) {
            const param = (node.parameters || []).find(item => item.id === key)
            if (param && typeof param.value === "number")
                return param.value
        }
        const value = (rack[effectId] || {})[key]
        return typeof value === "number" ? value : fallback
    }
    function effectFieldSpecs(effectId) {
        const node = nodes[effectId]
        if (node) {
            return (node.parameters || []).map(parameter => ({
                effect: effectId,
                spec: [parameter.id, parameter.minimum, parameter.maximum, parameter.value, ""],
                label: parameter.name
            }))
        }
        return (numericFields[effectId] || []).map(spec => ({
            effect: effectId,
            spec: spec,
            label: t("audio_dsp_" + spec[0])
        }))
    }
    function moduleMeta(id) {
        if (id === "output") {
            return {
                id: "output",
                icon: "audio_output",
                category: t("audio_module_category_output"),
                title: t("audio_output"),
                subtitle: outputDeviceTitle
            }
        }
        if (nodes[id]) {
            const node = nodes[id]
            const count = (node.parameters || []).length
            return {
                id: id,
                icon: "extension",
                category: t("audio_module_category_extension"),
                title: String(node.name || id),
                subtitle: node.error ? t(node.error)
                    : (count > 0 ? t("audio_extension_dsp_subtitle").arg(count) : t("audio_extension_dsp_no_params"))
            }
        }
        for (const group of navGroups) {
            for (const item of group.items) {
                if (item.id === id) {
                    return {
                        id: item.id,
                        icon: item.icon,
                        category: t(item.categoryKey),
                        title: t(item.titleKey),
                        subtitle: t(group.titleKey) + " · " + t(item.subtitleKey)
                    }
                }
            }
        }
        return {
            id: "dsp_rack",
            icon: "dsp_rack",
            category: t("audio_module_category_dsp"),
            title: t("audio_dsp_rack"),
            subtitle: t("audio_dsp_rack_subtitle")
        }
    }

    readonly property var currentMeta: moduleMeta(activeModule)

    Timer {
        id: gainTimer
        interval: 50
        onTriggered: if (root.controller && root.pendingGains) root.controller.setEqualizer({gains: root.pendingGains})
    }
    Connections {
        target: root.controller
        ignoreUnknownSignals: true
        function onAudioSettingsChanged() {
            if (!gainTimer.running)
                root.pendingGains = null
        }
        function onConvolutionEditFinished(error) {
            if (root.activeModule !== "convolution")
                root.dspErrorText = error ? root.t(error) : ""
        }
        function onDspRackEditFinished(error) {
            root.dspPending = false
            root.dspErrorText = error.startsWith("extension_dsp_") ? root.t(error) : error
        }
    }

    RowLayout {
        anchors.fill: parent
        spacing: Theme.spaceMd

        // Left navigation rail (DSP header + Output summary + grouped modules)
        GlassCard {
            id: leftPane
            Layout.preferredWidth: root.width < 800 ? 198 : 246
            Layout.minimumWidth: root.width < 800 ? 186 : 230
            Layout.maximumWidth: 260
            Layout.fillHeight: true
            radius: Theme.glassRadiusLg

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 14
                spacing: Theme.spaceMd

                // Top brand header
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 2
                    Label {
                        Layout.fillWidth: true
                        text: "DSP"
                        textFormat: Text.PlainText
                        font.pixelSize: Theme.fontCaption - 1
                        font.weight: Font.DemiBold
                        font.letterSpacing: 1.2
                        color: Theme.accentPrimary
                    }
                    Label {
                        Layout.fillWidth: true
                        text: root.t("audio_engine")
                        textFormat: Text.PlainText
                        font.pixelSize: Theme.fontTitle - 2
                        font.weight: Font.DemiBold
                        color: Theme.textPrimary
                        elide: Text.ElideRight
                    }
                    Label {
                        Layout.fillWidth: true
                        text: root.t("audio_signal_control")
                        textFormat: Text.PlainText
                        font.pixelSize: Theme.fontCaption
                        color: Theme.textMuted
                        elide: Text.ElideRight
                    }
                }

                // Output quick-select card
                Rectangle {
                    id: outputNavCard
                    objectName: "audioNav_output"
                    Layout.fillWidth: true
                    implicitHeight: outputNavRow.implicitHeight + 18
                    radius: Theme.glassRadiusMd
                    readonly property bool selected: root.activeModule === "output"
                    color: selected ? Theme.glassSurfaceActive
                         : outputHover.hovered ? Theme.glassSurfaceHover
                         : Theme.glassSurface
                    border.width: 1
                    border.color: selected ? Theme.accentPrimary : Theme.glassBorder
                    visible: root.audioOutput !== null || root.signalPath.output !== undefined

                    Accessible.role: Accessible.Button
                    Accessible.name: root.t("audio_output") + " " + root.outputDeviceTitle
                    Accessible.selected: selected

                    Behavior on color { ColorAnimation { duration: Theme.reducedMotion ? 0 : Theme.durationFast } }
                    Behavior on border.color { ColorAnimation { duration: Theme.reducedMotion ? 0 : Theme.durationFast } }

                    RowLayout {
                        id: outputNavRow
                        anchors.fill: parent
                        anchors.margins: 10
                        spacing: 10

                        Rectangle {
                            Layout.preferredWidth: 32
                            Layout.preferredHeight: 32
                            radius: Theme.glassRadiusSm
                            color: outputNavCard.selected ? Theme.accentPrimary : Theme.glassSurface
                            Glyph {
                                anchors.centerIn: parent
                                kind: "audio_output"
                                size: 17
                                color: outputNavCard.selected ? Theme.textOnAccent : Theme.accentPrimary
                            }
                        }

                        ColumnLayout {
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            spacing: 1
                            Label {
                                Layout.fillWidth: true
                                text: root.t("audio_output_short")
                                textFormat: Text.PlainText
                                font.pixelSize: Theme.fontCaption - 1
                                color: Theme.textMuted
                                elide: Text.ElideRight
                            }
                            Label {
                                Layout.fillWidth: true
                                text: root.outputDeviceTitle
                                textFormat: Text.PlainText
                                font.pixelSize: Theme.fontBodySecondary
                                font.weight: Font.DemiBold
                                color: Theme.textPrimary
                                elide: Text.ElideRight
                            }
                            Label {
                                Layout.fillWidth: true
                                text: root.outputDeviceSubtitle
                                textFormat: Text.PlainText
                                font.pixelSize: Theme.fontCaption - 1
                                color: Theme.textMuted
                                elide: Text.ElideRight
                            }
                        }
                    }

                    HoverHandler { id: outputHover }
                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: root.activeModule = "output"
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    height: 1
                    color: Theme.glassBorderSubtle
                }

                // Scrollable grouped navigation
                ScrollView {
                    id: navScroll
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    contentWidth: availableWidth
                    ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

                    ColumnLayout {
                        width: navScroll.availableWidth
                        spacing: Theme.spaceMd

                        Repeater {
                            model: root.navGroups
                            delegate: ColumnLayout {
                                id: groupCol
                                required property var modelData
                                Layout.fillWidth: true
                                spacing: 4

                                Label {
                                    Layout.fillWidth: true
                                    Layout.leftMargin: 6
                                    text: root.t(groupCol.modelData.titleKey)
                                    textFormat: Text.PlainText
                                    font.pixelSize: Theme.fontCaption - 1
                                    font.weight: Font.DemiBold
                                    color: Theme.textMuted
                                    elide: Text.ElideRight
                                }

                                Repeater {
                                    model: groupCol.modelData.items
                                    delegate: ModuleNavItem {
                                        required property var modelData
                                        Layout.fillWidth: true
                                        objectName: "audioNav_" + modelData.id
                                        moduleId: modelData.id
                                        iconKind: modelData.icon
                                        titleText: root.t(modelData.titleKey)
                                        subtitleText: root.t(modelData.subtitleKey)
                                        selected: root.activeModule === modelData.id
                                        moduleActive: modelData.toggleId !== "" && root.isEffectOn(modelData.toggleId)
                                        moduleFault: modelData.id === "convolution" && Boolean(root.convolutionStatus.error)
                                        onClicked: root.activeModule = modelData.id
                                    }
                                }
                            }
                        }

                        // Dynamic extension DSP nodes group
                        ColumnLayout {
                            Layout.fillWidth: true
                            visible: root.extensionNodeIds.length > 0
                            spacing: 4

                            Label {
                                Layout.fillWidth: true
                                Layout.leftMargin: 6
                                text: root.t("audio_nav_group_extensions")
                                textFormat: Text.PlainText
                                font.pixelSize: Theme.fontCaption - 1
                                font.weight: Font.DemiBold
                                color: Theme.textMuted
                                elide: Text.ElideRight
                            }

                            Repeater {
                                model: root.extensionNodeIds
                                delegate: ModuleNavItem {
                                    id: extNav
                                    required property string modelData
                                    readonly property var node: root.nodes[modelData] || ({})
                                    readonly property int paramCount: (node.parameters || []).length
                                    Layout.fillWidth: true
                                    objectName: "audioNav_" + modelData
                                    moduleId: modelData
                                    iconKind: "extension"
                                    titleText: String(node.name || modelData)
                                    subtitleText: node.error ? root.t(node.error)
                                        : (paramCount > 0 ? root.t("audio_extension_dsp_subtitle").arg(paramCount) : root.t("audio_extension_dsp_no_params"))
                                    selected: root.activeModule === modelData
                                    moduleActive: root.isEffectOn(modelData)
                                    moduleFault: Boolean(node.error)
                                    onClicked: root.activeModule = modelData
                                }
                            }
                        }
                    }
                }
            }
        }

        // Right detail workspace
        GlassCard {
            id: rightPane
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumWidth: 0
            radius: Theme.glassRadiusLg

            ColumnLayout {
                id: rightColumn
                anchors.fill: parent
                anchors.margins: 20
                spacing: Theme.spaceMd

                // Fixed module header bar
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.spaceMd

                    Rectangle {
                        Layout.preferredWidth: 42
                        Layout.preferredHeight: 42
                        radius: Theme.glassRadiusSm + 2
                        color: Theme.glassSurfaceActive
                        border.width: 1
                        border.color: Qt.rgba(Theme.accentPrimary.r, Theme.accentPrimary.g, Theme.accentPrimary.b, 0.35)
                        Glyph {
                            anchors.centerIn: parent
                            kind: root.currentMeta.icon
                            size: 20
                            color: Theme.accentPrimary
                        }
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        spacing: 2
                        Label {
                            Layout.fillWidth: true
                            text: root.currentMeta.category
                            textFormat: Text.PlainText
                            font.pixelSize: Theme.fontCaption
                            color: Theme.textMuted
                            elide: Text.ElideRight
                        }
                        Label {
                            objectName: "audioCurrentModuleTitle"
                            Layout.fillWidth: true
                            text: root.currentMeta.title
                            textFormat: Text.PlainText
                            font.pixelSize: Theme.fontTitle - 2
                            font.weight: Font.DemiBold
                            color: Theme.textPrimary
                            elide: Text.ElideRight
                        }
                        Label {
                            Layout.fillWidth: true
                            text: root.currentMeta.subtitle
                            textFormat: Text.PlainText
                            font.pixelSize: Theme.fontCaption
                            color: Theme.textMuted
                            elide: Text.ElideRight
                        }
                    }

                    // Active module counter pill
                    Rectangle {
                        objectName: "audioActiveCountBadge"
                        Layout.alignment: Qt.AlignVCenter
                        implicitWidth: activeCountRow.implicitWidth + 20
                        implicitHeight: 30
                        radius: Theme.radiusFull
                        color: Theme.glassSurface
                        border.width: 1
                        border.color: Theme.glassBorder
                        visible: root.hasAudioSettings

                        RowLayout {
                            id: activeCountRow
                            anchors.centerIn: parent
                            spacing: 6
                            Glyph {
                                kind: "signal_path"
                                size: 14
                                color: Theme.accentPrimary
                            }
                            Label {
                                text: root.t("audio_active_modules_count").arg(root.activeModuleCount)
                                textFormat: Text.PlainText
                                font.pixelSize: Theme.fontCaption
                                color: Theme.textSecondary
                            }
                        }
                    }

                    // Engine status pill
                    Rectangle {
                        objectName: "audioEngineStatusBadge"
                        Layout.alignment: Qt.AlignVCenter
                        implicitWidth: statusBadgeRow.implicitWidth + 20
                        implicitHeight: 30
                        radius: Theme.radiusFull
                        color: Theme.glassSurface
                        border.width: 1
                        border.color: root.engineStatusKind === "fault" || root.engineStatusKind === "disconnected"
                            ? Qt.rgba(Theme.statusError.r, Theme.statusError.g, Theme.statusError.b, 0.45)
                            : Theme.glassBorder

                        RowLayout {
                            id: statusBadgeRow
                            anchors.centerIn: parent
                            spacing: 6
                            Rectangle {
                                width: 7; height: 7; radius: 3.5
                                color: root.engineStatusColor
                            }
                            Label {
                                text: root.t("audio_status_" + root.engineStatusKind)
                                textFormat: Text.PlainText
                                font.pixelSize: Theme.fontCaption
                                color: root.engineStatusKind === "fault" || root.engineStatusKind === "disconnected"
                                    ? Theme.statusError : Theme.textSecondary
                            }
                        }
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    height: 1
                    color: Theme.glassBorderSubtle
                }

                // Scrollable module content area
                ScrollView {
                    id: detailScroll
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    contentWidth: availableWidth
                    ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

                    ColumnLayout {
                        id: detailColumn
                        width: detailScroll.availableWidth
                        spacing: Theme.spaceMd

                        // Fallback notice when neither audioSettings nor output is available
                        Rectangle {
                            Layout.fillWidth: true
                            visible: !root.hasAudioSettings && root.activeModule !== "output"
                            implicitHeight: unavailableLabel.implicitHeight + 28
                            radius: Theme.glassRadiusMd
                            color: Theme.glassSurface
                            border.width: 1
                            border.color: Theme.glassBorder
                            Label {
                                id: unavailableLabel
                                anchors.fill: parent
                                anchors.margins: 14
                                text: root.t("audio_engine_unavailable")
                                textFormat: Text.PlainText
                                color: Theme.textMuted
                                wrapMode: Text.WordWrap
                            }
                        }

                        // 1. DSP Rack ordering & quick toggle
                        DspRackSettings {
                            id: dspRack
                            objectName: "audioDspRack"
                            Layout.fillWidth: true
                            visible: root.activeModule === "dsp_rack" && root.hasAudioSettings
                            enabled: Boolean(root.settings.effects_supported) && root.connected
                            controller: root.controller
                            translator: root.translator
                            rack: root.rack
                            extensionDsp: root.extensionDsp
                            convolution: root.convolution
                            convolutionStatus: root.convolutionStatus
                            signalPath: root.signalPath
                            eqEnabled: Boolean(root.eq.enabled)
                            managedByParent: true
                            pending: root.dspPending
                            errorText: root.dspErrorText
                            orderOverride: root.order
                            isDefaultOrderOverride: root.isDefaultOrder
                            onToggleEffectRequested: (effectId, nextEnabled) => root.toggleEffect(effectId, nextEnabled)
                            onMoveEffectRequested: (index, step) => root.moveEffect(index, step)
                            onResetOrderRequested: root.resetEffectOrder()
                            onEditEffectRequested: effectId => { root.activeModule = effectId }
                        }

                        // 2. Audio Output device picker
                        Rectangle {
                            Layout.fillWidth: true
                            visible: root.activeModule === "output" && root.audioOutput !== null
                            implicitHeight: outputPane.implicitHeight + 28
                            radius: Theme.glassRadiusMd
                            color: Theme.glassSurface
                            border.width: 1
                            border.color: Theme.glassBorder

                            ColumnLayout {
                                id: outputPane
                                anchors.fill: parent
                                anchors.margins: 14
                                spacing: Theme.spaceMd
                                AudioOutputPicker {
                                    objectName: "settingsAudioOutputPicker"
                                    Layout.fillWidth: true
                                    controller: root.audioOutput
                                    translator: root.translator
                                    connected: root.connected
                                }
                            }
                        }

                        // 3. Signal Path & Telemetry
                        Rectangle {
                            id: signalPathCard
                            Layout.fillWidth: true
                            visible: root.activeModule === "signal_path" && root.hasAudioSettings
                            implicitHeight: signalPathView.implicitHeight + 28
                            radius: Theme.glassRadiusMd
                            color: Theme.glassSurface
                            border.width: 1
                            border.color: Theme.glassBorder

                            AudioSignalPathView {
                                id: signalPathView
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.top: parent.top
                                anchors.margins: 14
                                visible: root.activeModule === "signal_path" && root.settings.signal_path !== undefined
                                enabled: root.enabled && root.connected
                                controller: root.controller
                                translator: root.translator
                                path: root.settings.signal_path || ({})
                                viewport: root.viewport || (detailScroll.contentItem as Flickable)
                                contentY: root.viewport
                                    ? (root.y + rightColumn.y + detailScroll.y + signalPathCard.y + y)
                                    : (signalPathCard.y + y)
                            }
                        }

                        // 4. ReplayGain / Loudness
                        Rectangle {
                            Layout.fillWidth: true
                            visible: root.activeModule === "replay_gain" && root.hasAudioSettings
                            implicitHeight: replayColumn.implicitHeight + 28
                            radius: Theme.glassRadiusMd
                            color: Theme.glassSurface
                            border.width: 1
                            border.color: Theme.glassBorder

                            ColumnLayout {
                                id: replayColumn
                                anchors.fill: parent
                                anchors.margins: 14
                                spacing: Theme.spaceMd

                                RowLayout {
                                    Layout.fillWidth: true
                                    Label {
                                        Layout.fillWidth: true
                                        text: root.t("audio_replay_mode")
                                        textFormat: Text.PlainText
                                        color: Theme.textSecondary
                                    }
                                    ChoiceField {
                                        objectName: "audioReplayGainMode"
                                        Layout.preferredWidth: 168
                                        enabled: root.connected && Boolean(root.settings.replay_gain_supported)
                                        model: [root.t("audio_replay_off"), root.t("audio_replay_track"), root.t("audio_replay_album")]
                                        currentIndex: root.replayGain.mode === "track" ? 1 : root.replayGain.mode === "album" ? 2 : 0
                                        onActivated: if (root.controller) root.controller.setReplayGain({mode: ["off", "track", "album"][currentIndex]})
                                        Accessible.name: root.t("audio_replay_mode")
                                    }
                                }

                                RowLayout {
                                    Layout.fillWidth: true
                                    enabled: root.connected && Boolean(root.settings.replay_gain_supported) && root.replayGain.mode !== "off"
                                    Label {
                                        text: root.t("audio_eq_preamp")
                                        textFormat: Text.PlainText
                                        color: Theme.textSecondary
                                    }
                                    PlayerSlider {
                                        id: replayPreamp
                                        objectName: "audioReplayGainPreamp"
                                        Layout.fillWidth: true; from: -12; to: 12; stepSize: 0.5
                                        baseColor: Theme.glassBorder
                                        activeColor: Theme.accentPrimary
                                        value: root.replayGain.preamp_db || 0
                                        onMoved: replayTimer.restart()
                                        Accessible.name: root.t("audio_replay_gain") + " " + root.t("audio_eq_preamp")
                                    }
                                    Label {
                                        Layout.preferredWidth: 60
                                        horizontalAlignment: Text.AlignRight
                                        text: replayPreamp.value.toFixed(1) + " dB"
                                        textFormat: Text.PlainText
                                        color: Theme.textSecondary
                                    }
                                    Timer {
                                        id: replayTimer
                                        interval: 50
                                        onTriggered: if (root.controller) root.controller.setReplayGain({preamp_db: replayPreamp.value})
                                    }
                                }

                                Label {
                                    objectName: "audioReplayGainStatus"
                                    Layout.fillWidth: true; wrapMode: Text.WordWrap; color: Theme.textMuted
                                    textFormat: Text.PlainText
                                    text: root.t("audio_replay_source_" + (root.settings.replay_gain_supported ? (root.replayStatus.source || "off") : "unavailable"))
                                          + " · " + Number(root.replayStatus.gain_db || 0).toFixed(1) + " dB"
                                          + (root.replayStatus.peak_limited ? " · " + root.t("audio_replay_protected") : "")
                                }

                                Label {
                                    Layout.fillWidth: true; wrapMode: Text.WordWrap; color: Theme.textMuted
                                    textFormat: Text.PlainText
                                    text: root.t("audio_replay_hint")
                                }

                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: Theme.spaceSm
                                    TextButton {
                                        objectName: "audioAnalyzeLoudness"
                                        cornerRadius: Theme.glassRadiusSm
                                        text: root.t("audio_replay_analyze")
                                        enabled: root.connected && !root.analysis.running
                                        onClicked: if (root.controller) root.controller.analyzeLoudness()
                                        Accessible.name: text
                                    }
                                    TextButton {
                                        objectName: "audioCancelLoudness"
                                        subtle: true
                                        cornerRadius: Theme.glassRadiusSm
                                        visible: Boolean(root.analysis.running)
                                        enabled: root.connected && !root.analysis.cancelling
                                        text: root.t("audio_replay_cancel")
                                        onClicked: if (root.controller) root.controller.cancelLoudnessAnalysis()
                                        Accessible.name: text
                                    }
                                    Label {
                                        Layout.fillWidth: true; wrapMode: Text.WordWrap; color: Theme.textSecondary
                                        textFormat: Text.PlainText
                                        visible: Number(root.analysis.total || 0) > 0
                                        text: (root.analysis.cancelling ? root.t("audio_replay_cancelling")
                                               : root.analysis.running ? root.t("audio_replay_running")
                                               : root.analysis.cancelled ? root.t("audio_replay_cancelled")
                                               : root.t("audio_replay_finished"))
                                              + " " + (root.analysis.completed || 0) + "/" + (root.analysis.total || 0)
                                    }
                                }

                                Label {
                                    Layout.fillWidth: true; wrapMode: Text.WordWrap; color: Theme.statusError
                                    textFormat: Text.PlainText
                                    visible: Boolean(root.analysis.error); text: root.analysis.error || ""
                                }
                            }
                        }

                        // 5. Transitions & Playback Rate
                        ColumnLayout {
                            Layout.fillWidth: true
                            visible: root.activeModule === "playback"
                            spacing: Theme.spaceMd

                            Rectangle {
                                Layout.fillWidth: true
                                visible: root.hasAudioSettings
                                implicitHeight: crossfadeColumn.implicitHeight + 28
                                radius: Theme.glassRadiusMd
                                color: Theme.glassSurface
                                border.width: 1
                                border.color: Theme.glassBorder

                                ColumnLayout {
                                    id: crossfadeColumn
                                    anchors.fill: parent
                                    anchors.margins: 14
                                    spacing: Theme.spaceMd

                                    Label {
                                        Layout.fillWidth: true
                                        text: root.t("audio_gapless_hint")
                                        textFormat: Text.PlainText
                                        color: Theme.textMuted
                                        wrapMode: Text.WordWrap
                                    }

                                    RowLayout {
                                        Layout.fillWidth: true
                                        Label {
                                            text: root.t("audio_crossfade")
                                            textFormat: Text.PlainText
                                            color: Theme.textSecondary
                                        }
                                        PlayerSlider {
                                            id: crossfade
                                            objectName: "audioCrossfadeSlider"
                                            Layout.fillWidth: true; from: 0; to: 12; stepSize: 0.5
                                            baseColor: Theme.glassBorder
                                            activeColor: Theme.accentPrimary
                                            enabled: root.connected && Boolean(root.settings.crossfade_supported)
                                            value: root.settings.crossfade_seconds || 0
                                            onMoved: fadeTimer.restart()
                                            Accessible.name: root.t("audio_crossfade")
                                        }
                                        Label {
                                            Layout.preferredWidth: 56
                                            horizontalAlignment: Text.AlignRight
                                            text: crossfade.value > 0 ? crossfade.value.toFixed(1) + " s" : root.t("audio_crossfade_off")
                                            textFormat: Text.PlainText
                                            color: Theme.textSecondary
                                        }
                                        Timer {
                                            id: fadeTimer
                                            interval: 100
                                            onTriggered: if (root.controller) root.controller.setCrossfade(crossfade.value)
                                        }
                                    }
                                }
                            }

                            Rectangle {
                                objectName: "playbackRateSection"
                                Layout.fillWidth: true
                                visible: root.controller !== null
                                implicitHeight: rateColumn.implicitHeight + 28
                                radius: Theme.glassRadiusMd
                                color: Theme.glassSurface
                                border.width: 1
                                border.color: Theme.glassBorder

                                ColumnLayout {
                                    id: rateColumn
                                    anchors.fill: parent
                                    anchors.margins: 14
                                    spacing: Theme.spaceMd

                                    RowLayout {
                                        Layout.fillWidth: true
                                        Label {
                                            Layout.fillWidth: true
                                            text: root.t("playback_rate")
                                            textFormat: Text.PlainText
                                            color: Theme.textPrimary
                                            font.pixelSize: Theme.fontDialogTitle
                                        }
                                        PlaybackRateButton {
                                            translator: root.translator
                                            playbackRate: root.controller ? root.controller.playbackRate : 1.0
                                            enabled: root.connected && root.controller !== null && root.controller.playbackRateSupported
                                            onRateRequested: rate => root.controller.setPlaybackRate(rate)
                                        }
                                        TextButton {
                                            objectName: "resetPlaybackRateButton"
                                            text: root.t("playback_rate_reset")
                                            subtle: true
                                            enabled: root.connected && root.controller !== null
                                            onClicked: root.controller.setPlaybackRate(1.0)
                                        }
                                    }

                                    Label {
                                        Layout.fillWidth: true
                                        text: root.t(root.controller && root.controller.playbackRateSupported ? "playback_rate_hint" : "playback_rate_unavailable")
                                        textFormat: Text.PlainText
                                        color: Theme.textMuted; font.pixelSize: Theme.fontCaption; wrapMode: Text.WordWrap
                                    }
                                }
                            }
                        }

                        // 6. Equalizer (Basic 10-band & Parametric Pro)
                        Rectangle {
                            Layout.fillWidth: true
                            visible: root.activeModule === "equalizer" && root.hasAudioSettings
                            implicitHeight: eqColumn.implicitHeight + 28
                            radius: Theme.glassRadiusMd
                            color: Theme.glassSurface
                            border.width: 1
                            border.color: Theme.glassBorder

                            ColumnLayout {
                                id: eqColumn
                                anchors.fill: parent
                                anchors.margins: 14
                                spacing: Theme.spaceMd

                                Label {
                                    Layout.fillWidth: true
                                    visible: !root.settings.equalizer_supported
                                    text: root.t("audio_eq_unavailable")
                                    textFormat: Text.PlainText
                                    color: Theme.textMuted
                                    wrapMode: Text.WordWrap
                                }

                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: Theme.spaceSm

                                    ToggleSwitch {
                                        id: eqEnableCheck
                                        objectName: "audioEqualizerEnabled"
                                        Layout.fillWidth: true
                                        text: root.t("audio_eq_enable")
                                        checked: Boolean(root.eq.enabled)
                                        enabled: root.connected && Boolean(root.settings.equalizer_supported)
                                        Accessible.name: text
                                        onClicked: {
                                            const next = checked
                                            checked = Qt.binding(() => Boolean(root.eq.enabled))
                                            if (root.controller)
                                                root.controller.setEqualizer({enabled: next})
                                        }
                                    }

                                    RowLayout {
                                        spacing: Theme.spaceXs
                                        enabled: root.connected && Boolean(root.settings.equalizer_supported) && !parametricEditor.pending && !parametricEditor.dragStart
                                        TextButton {
                                            objectName: "audioEqBasic"
                                            text: root.t("audio_eq_basic")
                                            subtle: root.professional
                                            cornerRadius: Theme.glassRadiusSm
                                            onClicked: if (root.professional) root.chooseEqMode("basic")
                                        }
                                        TextButton {
                                            objectName: "audioEqProfessional"
                                            text: root.t("audio_eq_professional")
                                            subtle: !root.professional
                                            cornerRadius: Theme.glassRadiusSm
                                            onClicked: if (!root.professional) root.chooseEqMode("parametric")
                                        }
                                    }
                                }

                                ParametricEqEditor {
                                    id: parametricEditor
                                    objectName: "parametricEqEditor"
                                    Layout.fillWidth: true
                                    visible: root.professional
                                    enabled: root.connected && Boolean(root.settings.equalizer_supported)
                                    controller: root.controller
                                    translator: root.translator
                                    parameters: root.eq.parametric
                                    presets: root.settings.eq_presets || []
                                    sampleRate: root.settings.sample_rate || 0
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    visible: !root.professional
                                    enabled: root.connected && Boolean(root.settings.equalizer_supported) && Boolean(root.eq.enabled)
                                    spacing: Theme.spaceSm

                                    RowLayout {
                                        Layout.fillWidth: true
                                        Label {
                                            Layout.fillWidth: true
                                            text: root.t("audio_eq_preset")
                                            textFormat: Text.PlainText
                                            color: Theme.textSecondary
                                        }
                                        ChoiceField {
                                            objectName: "audioEqualizerPreset"
                                            Layout.preferredWidth: 180
                                            model: [root.t("audio_eq_flat"), root.t("audio_eq_bass"), root.t("audio_eq_vocal"), root.t("audio_eq_bright"), root.t("audio_eq_custom")]
                                            currentIndex: root.presetIndex()
                                            onActivated: if (root.controller && currentIndex < 4) {
                                                gainTimer.stop(); root.pendingGains = null
                                                root.controller.setEqualizer({preset: root.presetNames[currentIndex]})
                                            }
                                            Accessible.name: root.t("audio_eq_preset")
                                        }
                                    }

                                    ToggleSwitch {
                                        objectName: "audioEqualizerHeadroom"
                                        text: root.t("audio_eq_headroom")
                                        checked: root.eq.auto_headroom !== false
                                        onClicked: if (root.controller) root.controller.setEqualizer({auto_headroom: checked})
                                        Accessible.name: text
                                    }

                                    RowLayout {
                                        Layout.fillWidth: true
                                        Label {
                                            Layout.preferredWidth: 72
                                            text: root.t("audio_eq_preamp")
                                            textFormat: Text.PlainText
                                            color: Theme.textSecondary
                                        }
                                        PlayerSlider {
                                            id: preamp
                                            objectName: "audioEqualizerPreamp"
                                            Layout.fillWidth: true; from: -12; to: 12; stepSize: 0.5
                                            baseColor: Theme.glassBorder
                                            activeColor: Theme.accentPrimary
                                            value: root.eq.preamp_db || 0
                                            onMoved: preampTimer.restart()
                                            Accessible.name: root.t("audio_eq_preamp")
                                        }
                                        Label {
                                            Layout.preferredWidth: 60
                                            horizontalAlignment: Text.AlignRight
                                            text: preamp.value.toFixed(1) + " dB"
                                            textFormat: Text.PlainText
                                            color: Theme.textSecondary
                                        }
                                        Timer {
                                            id: preampTimer
                                            interval: 50
                                            onTriggered: if (root.controller) root.controller.setEqualizer({preamp_db: preamp.value})
                                        }
                                    }

                                    Repeater {
                                        model: 10
                                        delegate: RowLayout {
                                            id: band
                                            required property int index
                                            readonly property int frequency: root.frequencies[index]
                                            Layout.fillWidth: true
                                            enabled: Boolean((root.settings.available_bands || [])[index])
                                            Label {
                                                Layout.preferredWidth: 72
                                                text: band.frequency < 1000 ? band.frequency + " Hz" : band.frequency / 1000 + " kHz"
                                                textFormat: Text.PlainText
                                                color: Theme.textSecondary
                                            }
                                            PlayerSlider {
                                                objectName: "audioEqualizerBand" + band.index
                                                Layout.fillWidth: true; from: -12; to: 12; stepSize: 0.5
                                                baseColor: Theme.glassBorder
                                                activeColor: Theme.accentPrimary
                                                value: root.shownGains[band.index]
                                                onMoved: root.queueGain(band.index, value)
                                                Accessible.name: band.frequency + " Hz"
                                                ToolTip.visible: hovered && !band.enabled
                                                ToolTip.text: root.t("audio_eq_band_unavailable")
                                            }
                                            Label {
                                                Layout.preferredWidth: 60
                                                horizontalAlignment: Text.AlignRight
                                                text: Number(root.shownGains[band.index]).toFixed(1) + " dB"
                                                textFormat: Text.PlainText
                                                color: Theme.textSecondary
                                            }
                                        }
                                    }
                                }
                            }
                        }

                        // 7. Individual DSP Effect Detail (Compressor / Crossfeed / Stereo Field / Channel Matrix / Extension DSP)
                        Rectangle {
                            Layout.fillWidth: true
                            visible: root.isEffectDetailModule && root.hasAudioSettings
                            implicitHeight: effectDetailCol.implicitHeight + 28
                            radius: Theme.glassRadiusMd
                            color: Theme.glassSurface
                            border.width: 1
                            border.color: root.activeNodeHasFault ? Theme.statusError : Theme.glassBorder

                            ColumnLayout {
                                id: effectDetailCol
                                anchors.fill: parent
                                anchors.margins: 14
                                spacing: Theme.spaceMd

                                ToggleSwitch {
                                    id: effectEnableCheck
                                    objectName: "dspModuleToggle_" + root.activeModule
                                    Layout.fillWidth: true
                                    text: root.t("audio_dsp_enable_module")
                                    checked: root.isEffectOn(root.activeModule)
                                    enabled: root.canToggleEffect(root.activeModule)
                                    Accessible.name: text + " " + root.currentMeta.title
                                    onClicked: {
                                        const next = checked
                                        checked = Qt.binding(() => root.isEffectOn(root.activeModule))
                                        root.toggleEffect(root.activeModule, next)
                                    }
                                }

                                Label {
                                    Layout.fillWidth: true
                                    visible: root.activeNodeHasFault
                                    text: root.activeNode && root.activeNode.error ? root.t(root.activeNode.error) : ""
                                    textFormat: Text.PlainText
                                    color: Theme.statusError
                                    wrapMode: Text.WordWrap
                                }

                                Repeater {
                                    model: root.isEffectDetailModule ? root.effectFieldSpecs(root.activeModule) : []
                                    delegate: RowLayout {
                                        id: field
                                        required property var modelData
                                        readonly property string effect: modelData.effect
                                        readonly property var spec: modelData.spec
                                        readonly property string fieldKey: spec[0]
                                        readonly property real minVal: Number(spec[1])
                                        readonly property real maxVal: Number(spec[2])
                                        readonly property real saved: root.effectParameter(effect, fieldKey, spec[3])
                                        readonly property bool fieldEditable: root.connected && Boolean(root.settings.effects_supported)
                                                                            && !root.dspPending && !root.activeNodeHasFault
                                        Layout.fillWidth: true
                                        spacing: Theme.spaceSm

                                        Label {
                                            id: fieldLabel
                                            Layout.preferredWidth: 132
                                            Layout.minimumWidth: 96
                                            text: field.modelData.label
                                            textFormat: Text.PlainText
                                            color: Theme.textSecondary
                                            elide: Text.ElideRight
                                        }
                                        PlayerSlider {
                                            id: fieldSlider
                                            Layout.fillWidth: true
                                            from: field.minVal
                                            to: field.maxVal
                                            stepSize: (field.maxVal - field.minVal) <= 2 ? 0.01
                                                    : (field.maxVal - field.minVal) <= 50 ? 0.1 : 1
                                            baseColor: Theme.glassBorder
                                            activeColor: Theme.accentPrimary
                                            enabled: field.fieldEditable
                                            value: field.saved
                                            Accessible.name: fieldLabel.text + (field.spec[4] ? " " + field.spec[4] : "")
                                            onPressedChanged: {
                                                if (!pressed) {
                                                    const rounded = stepSize < 0.05 ? Math.round(value * 100) / 100
                                                                  : stepSize < 0.5 ? Math.round(value * 10) / 10
                                                                  : Math.round(value)
                                                    const clamped = Math.max(field.minVal, Math.min(field.maxVal, rounded))
                                                    if (Math.abs(clamped - field.saved) > 1e-6)
                                                        root.setEffectParameter(field.effect, field.fieldKey, clamped)
                                                    value = Qt.binding(() => field.saved)
                                                }
                                            }
                                        }
                                        InputField {
                                            objectName: "dspNumber_" + field.fieldKey
                                            Layout.preferredWidth: 88
                                            horizontalAlignment: TextInput.AlignRight
                                            text: String(field.saved)
                                            readOnly: !field.fieldEditable
                                            validator: DoubleValidator {
                                                bottom: field.minVal; top: field.maxVal
                                                decimals: root.nodes[field.effect] ? -1 : 3
                                                notation: root.nodes[field.effect] ? DoubleValidator.ScientificNotation : DoubleValidator.StandardNotation
                                                locale: "C"
                                            }
                                            Accessible.name: fieldLabel.text + (field.spec[4] ? " " + field.spec[4] : "")
                                            onEditingFinished: {
                                                const number = Number(text)
                                                if (acceptableInput && number !== field.saved)
                                                    root.setEffectParameter(field.effect, field.fieldKey, number)
                                                text = Qt.binding(() => String(field.saved))
                                            }
                                        }
                                        Label {
                                            Layout.preferredWidth: 28
                                            text: field.spec[4]
                                            textFormat: Text.PlainText
                                            color: Theme.textSecondary
                                        }
                                    }
                                }

                                GridLayout {
                                    Layout.fillWidth: true
                                    visible: root.activeModule === "channel_matrix"
                                    columns: root.width < 760 ? 1 : 2
                                    columnSpacing: Theme.spaceLg
                                    rowSpacing: Theme.spaceXs

                                    Repeater {
                                        model: root.activeModule === "channel_matrix" ? root.matrixFields : []
                                        delegate: ToggleSwitch {
                                            id: option
                                            required property string modelData
                                            readonly property bool saved: Boolean((root.rack.channel_matrix || {})[modelData])
                                            objectName: "dspMatrix_" + modelData
                                            Layout.fillWidth: true
                                            text: root.t("audio_dsp_" + modelData)
                                            checked: saved
                                            enabled: root.connected && Boolean(root.settings.effects_supported) && !root.dspPending
                                            Accessible.name: text
                                            onClicked: {
                                                const next = checked
                                                checked = Qt.binding(() => option.saved)
                                                root.setEffectParameter("channel_matrix", option.modelData, next)
                                            }
                                        }
                                    }
                                }

                                Label {
                                    objectName: "dspModuleError"
                                    Layout.fillWidth: true
                                    visible: root.dspErrorText !== ""
                                    text: root.dspErrorText
                                    textFormat: Text.PlainText
                                    wrapMode: Text.WordWrap
                                    color: Theme.statusError
                                }
                            }
                        }

                        // 8. IR Convolution
                        Rectangle {
                            Layout.fillWidth: true
                            visible: root.activeModule === "convolution" && root.hasAudioSettings
                            implicitHeight: convCol.implicitHeight + 28
                            radius: Theme.glassRadiusMd
                            color: Theme.glassSurface
                            border.width: 1
                            border.color: Theme.glassBorder

                            ColumnLayout {
                                id: convCol
                                anchors.fill: parent
                                anchors.margins: 14
                                spacing: Theme.spaceMd

                                ToggleSwitch {
                                    id: convEnableCheck
                                    objectName: "dspModuleToggle_convolution"
                                    Layout.fillWidth: true
                                    text: root.t("audio_dsp_enable_module")
                                    checked: root.isEffectOn("convolution")
                                    enabled: root.canToggleEffect("convolution")
                                    Accessible.name: text + " " + root.t("audio_dsp_convolution")
                                    onClicked: {
                                        const next = checked
                                        checked = Qt.binding(() => root.isEffectOn("convolution"))
                                        root.toggleEffect("convolution", next)
                                    }
                                }

                                IRConvolutionSettings {
                                    Layout.fillWidth: true
                                    enabled: root.connected && Boolean(root.settings.effects_supported)
                                    controller: root.controller
                                    translator: root.translator
                                    settings: root.convolution
                                    status: root.convolutionStatus
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    component ModuleNavItem: Button {
        id: navBtn
        property string moduleId: ""
        property string iconKind: "dot"
        property string titleText: ""
        property string subtitleText: ""
        property bool selected: false
        property bool moduleActive: false
        property bool moduleFault: false

        hoverEnabled: true
        implicitHeight: Math.max(48, navContent.implicitHeight + 14)
        leftPadding: 10
        rightPadding: 10
        topPadding: 7
        bottomPadding: 7

        Accessible.role: Accessible.Button
        Accessible.name: titleText
        Accessible.selected: selected

        contentItem: RowLayout {
            id: navContent
            spacing: 10

            Rectangle {
                Layout.preferredWidth: 32
                Layout.preferredHeight: 32
                radius: Theme.glassRadiusSm
                color: navBtn.selected ? Theme.accentPrimary : Theme.glassSurface
                Glyph {
                    anchors.centerIn: parent
                    kind: navBtn.iconKind
                    size: 16
                    color: navBtn.selected ? Theme.textOnAccent : Theme.textMuted
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                spacing: 1

                Label {
                    Layout.fillWidth: true
                    text: navBtn.titleText
                    textFormat: Text.PlainText
                    font.pixelSize: Theme.fontBodySecondary
                    font.weight: navBtn.selected ? Font.DemiBold : Font.Medium
                    color: navBtn.selected ? Theme.textPrimary : Theme.textSecondary
                    elide: Text.ElideRight
                }
                Label {
                    Layout.fillWidth: true
                    visible: navBtn.subtitleText !== ""
                    text: navBtn.subtitleText
                    textFormat: Text.PlainText
                    font.pixelSize: Theme.fontCaption - 1
                    color: navBtn.moduleFault ? Theme.statusError : Theme.textMuted
                    elide: Text.ElideRight
                }
            }

            Rectangle {
                visible: navBtn.moduleFault || navBtn.moduleActive
                width: 7; height: 7; radius: 3.5
                color: navBtn.moduleFault ? Theme.statusError : Theme.accentPrimary
            }
        }

        background: Rectangle {
            id: navBg
            radius: Theme.glassRadiusSm + 2
            color: navBtn.selected ? Theme.glassSurfaceActive
                 : navBtn.down ? Theme.glassSurfaceActive
                 : navBtn.hovered ? Theme.glassSurfaceHover
                 : "transparent"
            Behavior on color { ColorAnimation { duration: Theme.reducedMotion ? 0 : Theme.durationFast } }

            Rectangle {
                anchors.left: parent.left
                anchors.leftMargin: 2
                anchors.verticalCenter: parent.verticalCenter
                width: 3
                height: 20
                radius: 1.5
                color: Theme.accentPrimary
                visible: navBtn.selected
            }

            Rectangle {
                anchors.fill: parent
                anchors.margins: -1
                radius: navBg.radius + 1
                color: "transparent"
                border.width: 2
                border.color: Theme.accentPrimary
                visible: navBtn.activeFocus
            }
        }
    }
}
