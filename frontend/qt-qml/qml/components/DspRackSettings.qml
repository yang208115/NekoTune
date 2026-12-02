pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id: root
    required property var controller
    required property var translator
    required property var rack
    required property bool eqEnabled
    property var extensionDsp: ({})
    property var convolution: ({})
    property var convolutionStatus: ({})
    property string selectedEffect: ""
    property bool pending: false
    property string errorText: ""
    readonly property var nodes: extensionDsp.nodes || ({})
    readonly property var order: extensionDsp.order || rack.order || ["equalizer", "compressor", "crossfeed", "stereo_field", "channel_matrix", "convolution"]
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

    function t(key) { return translator.text(key, translator.language) }
    function parameter(effect, key, fallback) {
        const value = (rack[effect] || {})[key]
        return typeof value === "number" ? value : fallback
    }
    function isOn(effect) {
        if (nodes[effect]) return Boolean(nodes[effect].requested_enabled ?? nodes[effect].enabled)
        if (effect === "equalizer") return eqEnabled
        if (effect === "convolution") return Boolean(convolution.enabled)
        return Boolean((rack[effect] || {}).enabled)
    }
    function submit(patch, external) {
        if (!controller || !enabled || pending)
            return
        errorText = ""
        pending = true
        if (external)
            controller.setExtensionDsp(patch)
        else
            controller.setDspRack(patch)
    }
    function setParameter(effect, key, value) {
        if (nodes[effect]) {
            const values = {}
            values[key] = value
            submit({id: effect, parameters: values}, true)
            return
        }
        const patch = {}
        patch[effect] = {}
        patch[effect][key] = value
        submit(patch)
    }
    function fieldSpecs(effect) {
        const node = nodes[effect]
        if (node)
            return node.parameters.map(parameter => ({effect: effect, spec:
                [parameter.id, parameter.minimum, parameter.maximum, parameter.value, ""], label: parameter.name}))
        return (numericFields[effect] || []).map(spec => ({effect: effect, spec: spec, label: t("audio_dsp_" + spec[0])}))
    }
    function moveEffect(index, step) {
        const updated = order.slice()
        const target = index + step
        if (target < 0 || target >= updated.length)
            return
        const moving = updated[index]
        updated[index] = updated[target]
        updated[target] = moving
        submit({order: updated}, Boolean(Object.keys(nodes).length))
    }

    Connections {
        target: root.controller
        ignoreUnknownSignals: true
        function onConvolutionEditFinished(error) {
            if (root.selectedEffect !== "convolution")
                root.errorText = error ? root.t(error) : ""
        }
        function onDspRackEditFinished(error) {
            root.pending = false
            root.errorText = error.startsWith("extension_dsp_") ? root.t(error) : error
        }
    }

    Label {
        text: root.t("audio_dsp_rack")
        textFormat: Text.PlainText
        color: Theme.textPrimary
        font.pixelSize: Theme.fontDialogTitle
    }

    Repeater {
        model: root.order
        delegate: RowLayout {
            id: row
            required property int index
            required property string modelData
            readonly property var node: root.nodes[modelData] || null
            Layout.fillWidth: true

            CheckBox {
                id: toggle
                objectName: "dspToggle_" + row.modelData
                text: row.node ? row.node.name : root.t("audio_dsp_" + row.modelData)
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                contentItem: Label {
                    text: toggle.text
                    textFormat: Text.PlainText
                    font: toggle.font
                    color: Theme.textPrimary
                    opacity: toggle.enabled ? 1 : 0.5
                    verticalAlignment: Text.AlignVCenter
                    elide: Text.ElideRight
                    leftPadding: toggle.mirrored ? 0 : (toggle.indicator?.width ?? 0) + toggle.spacing
                    rightPadding: toggle.mirrored ? (toggle.indicator?.width ?? 0) + toggle.spacing : 0
                }
                checked: root.isOn(row.modelData)
                enabled: !root.pending && (!row.node?.error || root.isOn(row.modelData)) && (row.modelData !== "convolution"
                    || (Boolean(root.convolution.path) && root.convolutionStatus.state !== "loading"))
                palette.windowText: Theme.textPrimary
                Accessible.name: text
                onClicked: {
                    const next = checked
                    checked = Qt.binding(() => root.isOn(row.modelData))
                    if (row.node)
                        root.submit({id: row.modelData, enabled: next}, true)
                    else if (row.modelData === "equalizer")
                        root.controller.setEqualizer({enabled: next})
                    else if (row.modelData === "convolution")
                        root.controller.setConvolution({enabled: next})
                    else
                        root.setParameter(row.modelData, "enabled", next)
                }
            }
            TextButton {
                objectName: "dspEdit_" + row.modelData
                visible: row.node ? row.node.parameters.length > 0 : row.modelData !== "equalizer"
                text: root.t(root.selectedEffect === row.modelData ? "audio_dsp_close" : "audio_dsp_edit")
                subtle: true
                Accessible.name: text + " " + toggle.text
                onClicked: root.selectedEffect = root.selectedEffect === row.modelData ? "" : row.modelData
            }
            TextButton {
                objectName: "dspUp_" + row.modelData
                text: "↑"
                subtle: true
                enabled: !root.pending && row.index > 0
                Accessible.name: root.t("audio_dsp_move_up") + " " + toggle.text
                onClicked: root.moveEffect(row.index, -1)
            }
            TextButton {
                objectName: "dspDown_" + row.modelData
                text: "↓"
                subtle: true
                enabled: !root.pending && row.index + 1 < root.order.length
                Accessible.name: root.t("audio_dsp_move_down") + " " + toggle.text
                onClicked: root.moveEffect(row.index, 1)
            }
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        visible: root.selectedEffect !== ""
        Repeater {
            model: root.fieldSpecs(root.selectedEffect)
            delegate: RowLayout {
                id: field
                required property var modelData
                readonly property string effect: modelData.effect
                readonly property var spec: modelData.spec
                readonly property string fieldKey: spec[0]
                readonly property real saved: root.parameter(effect, fieldKey, spec[3])
                Layout.fillWidth: true

                Label {
                    id: fieldLabel
                    text: field.modelData.label
                    textFormat: Text.PlainText
                    color: Theme.textSecondary
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                }
                InputField {
                    objectName: "dspNumber_" + field.fieldKey
                    Layout.preferredWidth: 92
                    horizontalAlignment: TextInput.AlignRight
                    text: String(field.saved)
                    readOnly: root.pending || Boolean(root.nodes[field.effect]?.error)
                    validator: DoubleValidator {
                        bottom: field.spec[1]; top: field.spec[2]
                        decimals: root.nodes[field.effect] ? -1 : 3
                        notation: root.nodes[field.effect] ? DoubleValidator.ScientificNotation : DoubleValidator.StandardNotation
                        locale: "C"
                    }
                    Accessible.name: fieldLabel.text + (field.spec[4] ? " " + field.spec[4] : "")
                    onEditingFinished: {
                        const number = Number(text)
                        if (acceptableInput && number !== field.saved)
                            root.setParameter(field.effect, field.fieldKey, number)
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

        Repeater {
            model: root.selectedEffect === "channel_matrix" ? root.matrixFields : []
            delegate: CheckBox {
                id: option
                required property string modelData
                readonly property bool saved: Boolean((root.rack.channel_matrix || {})[modelData])
                objectName: "dspMatrix_" + modelData
                text: root.t("audio_dsp_" + modelData)
                checked: saved
                enabled: !root.pending
                palette.windowText: Theme.textPrimary
                Accessible.name: text
                onClicked: {
                    const next = checked
                    checked = Qt.binding(() => option.saved)
                    root.setParameter("channel_matrix", option.modelData, next)
                }
            }
        }
    }

    IRConvolutionSettings {
        Layout.fillWidth: true
        visible: root.selectedEffect === "convolution"
        controller: root.controller
        translator: root.translator
        settings: root.convolution
        status: root.convolutionStatus
    }

    Label {
        objectName: "dspRackError"
        Layout.fillWidth: true
        visible: root.errorText !== ""
        text: root.errorText
        textFormat: Text.PlainText
        wrapMode: Text.WordWrap
        color: Theme.textPrimary
    }
}
