pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window

ColumnLayout {
    id: root
    required property var controller
    required property var translator
    required property var path
    property Flickable viewport: null
    property real contentY: 0
    property var subscribedController: null
    readonly property bool meterInViewport: !viewport
        || (contentY + meters.y < viewport.contentY + viewport.height
            && contentY + meters.y + meters.height > viewport.contentY)
    readonly property bool wantsTelemetry: visible && enabled && path.supported === true && meterInViewport
        && Window.window !== null && Window.window.visible && Window.window.visibility !== Window.Minimized
    readonly property var telemetry: wantsTelemetry && controller ? (controller.audioTelemetry || {}) : ({})
    readonly property var rack: (telemetry.available ? telemetry.rack : path.rack) || ({})
    readonly property var output: path.output || ({})
    readonly property var headroom: rack.headroom || ({})
    readonly property var limiter: rack.limiter || ({})
    readonly property var modules: rack.modules || ({})
    readonly property var configuredModules: path.rack?.modules || ({})
    spacing: Theme.spaceSm

    function syncSubscription() {
        const next = wantsTelemetry ? controller : null
        if (next === subscribedController)
            return
        if (subscribedController)
            subscribedController.setAudioTelemetryVisible(root, false)
        subscribedController = next
        if (next)
            next.setAudioTelemetryVisible(root, true)
    }

    onWantsTelemetryChanged: syncSubscription()
    onControllerChanged: syncSubscription()
    Component.onCompleted: syncSubscription()
    Component.onDestruction: {
        if (subscribedController)
            subscribedController.setAudioTelemetryVisible(root, false)
    }

    function t(key: string): string { return translator.text(key, translator.language) }
    function db(value: real): string { return value.toFixed(1) + " dB" }
    function dbfs(value: real): real { return value > 0 ? 20 * Math.log10(value) : -Infinity }
    function level(value: real): string { return (value > 0 ? dbfs(value).toFixed(1) : "−∞") + " dBFS" }
    function routeText(route: var): string {
        const decode = route.decode
        const gain = route.replay_gain
        const bits = decode.bit_depth > 0 ? t("audio_path_bits").arg(decode.bit_depth) : t("audio_path_unknown_bits")
        const gainText = gain.source === "missing" ? t("audio_path_gain_missing")
                         : gain.peak_limited ? t("audio_path_gain_peak_limited") : ""
        return t("audio_path_route_" + route.role) + " · "
            + t("audio_path_decode").arg(decode.format).arg(decode.sample_rate).arg(decode.channels).arg(bits)
            + " → " + t("audio_path_replay").arg(t("audio_replay_" + gain.mode)).arg(db(gain.gain_db))
            + (gainText ? " · " + gainText : "")
    }
    function effectText(effect: string): string {
        const status = modules[effect] || ({})
        let name = status.name ?? configuredModules[effect]?.name ?? t("audio_dsp_" + effect)
        if (effect === "convolution" && status.taps > 0)
            name += " · " + t("audio_convolution_path").arg(status.taps).arg(status.latency_frames)
        return status.clippingRisk ? name + " (" + t("audio_path_risk") + ")" : name
    }
    function meterValue(id: string): real {
        if (id === "compressor_gr")
            return modules.compressor?.gainReductionDb ?? 0
        if (id === "limiter_gr")
            return limiter.gainReductionDb ?? 0
        return telemetry[id] ?? 0
    }

    component PathLabel: Label {
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
        color: Theme.textSecondary
    }

    PathLabel {
        text: root.t("audio_path_title")
        color: Theme.textPrimary
        font.pixelSize: Theme.fontDialogTitle
    }
    PathLabel {
        visible: !root.path.supported || !(root.path.routes || []).length
        text: root.t(root.path.supported ? "audio_path_waiting_source" : "audio_path_reason_backend_unavailable")
    }
    Repeater {
        model: root.path.routes || []
        delegate: PathLabel {
            required property var modelData
            objectName: "audioPathRoute_" + modelData.role
            text: root.routeText(modelData)
        }
    }
    PathLabel {
        objectName: "audioPathResampler"
        visible: root.output.sample_rate > 0
        text: root.path.resampler_bypassed ? root.t("audio_path_passthrough") : root.t("audio_path_resampling")
    }
    PathLabel {
        objectName: "audioPathRack"
        visible: root.path.supported === true
        text: root.t("audio_path_rack").arg((root.rack.order || []).length
              ? root.rack.order.map(effect => root.effectText(effect)).join(" → ") : root.t("audio_path_rack_bypassed"))
    }
    Repeater {
        model: Object.values(root.configuredModules).filter(status => status.error)
        delegate: PathLabel {
            required property var modelData
            objectName: "audioPathDspFault"
            text: modelData.name + " · " + root.t(modelData.error)
        }
    }
    PathLabel {
        objectName: "audioPathProtection"
        visible: root.output.sample_rate > 0
        text: root.t("audio_path_protection")
            .arg(root.headroom.active ? root.db(root.headroom.gain_db) : root.t("audio_replay_off"))
            .arg(root.limiter.active
                 ? root.t("audio_path_lookahead").arg((1000 * root.path.limiter_lookahead_frames / root.output.callback_sample_rate).toFixed(1))
                 : root.t("audio_replay_off"))
    }
    PathLabel {
        objectName: "audioPathOutput"
        visible: root.output.sample_rate > 0
        text: visible ? root.t("audio_path_output").arg(root.output.device || "—")
            .arg(root.output.driver || "—").arg(root.t("audio_path_output_" + root.output.mode))
            .arg(root.output.sample_rate) : ""
    }
    PathLabel {
        objectName: "audioPathBitPerfect"
        visible: root.path.supported === true
        text: root.path.bit_perfect_candidate ? root.t("audio_path_bit_perfect")
            : root.t("audio_path_not_bit_perfect").arg((root.path.bit_perfect_reasons || [])
                .map(reason => root.t("audio_path_reason_" + reason)).join(root.t("audio_path_reason_separator")))
    }

    GridLayout {
        id: meters
        visible: root.path.supported === true
        Layout.fillWidth: true
        columns: 2
        columnSpacing: Theme.spaceMd
        rowSpacing: Theme.spaceSm
        Repeater {
            model: ["peak", "rms", "compressor_gr", "limiter_gr"]
            delegate: ColumnLayout {
                id: meter
                required property string modelData
                readonly property real value: root.meterValue(modelData)
                readonly property bool reduction: modelData.endsWith("_gr")
                readonly property real fraction: Math.min(1, Math.max(0,
                    reduction ? value / 24 : (root.dbfs(value) + 60) / 60))
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                spacing: 4
                PathLabel {
                    objectName: "audioMeter_" + meter.modelData
                    text: root.t("audio_path_meter_" + meter.modelData) + " · "
                        + (!root.telemetry.available ? "—"
                           : meter.reduction ? root.db(meter.value) : root.level(meter.value))
                    font.pixelSize: Theme.fontCaption
                }
                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: 4
                    radius: height / 2
                    color: Theme.glassBorder
                    Rectangle {
                        width: parent.width * meter.fraction
                        height: parent.height
                        radius: height / 2
                        color: Theme.accentPrimary
                    }
                }
            }
        }
    }
    PathLabel {
        objectName: "audioPathMeterAlerts"
        visible: text !== ""
        text: [
            root.telemetry.clipped ? root.t("audio_path_clipped") : "",
            root.telemetry.pre_limiter_overload ? root.t("audio_path_pre_limiter_overload") : "",
            root.headroom.engaged ? root.t("audio_path_headroom_engaged") : "",
            root.limiter.engaged ? root.t("audio_path_limiter_engaged") : ""
        ].filter(alert => alert).join(" · ")
        color: Theme.textPrimary
        font.pixelSize: Theme.fontCaption
    }
}
