pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts

ColumnLayout {
    id: root
    required property var controller
    required property var translator
    required property var settings
    required property var status
    readonly property bool loading: status.state === "loading"
    property string commandError: ""
    spacing: Theme.spaceSm

    function t(key: string): string { return translator.text(key, translator.language) }
    function submit(patch: var): void {
        commandError = ""
        controller.setConvolution(patch)
    }

    Connections {
        target: root.controller
        ignoreUnknownSignals: true
        function onConvolutionEditFinished(error) { root.commandError = error }
    }

    RowLayout {
        Layout.fillWidth: true
        Label {
            objectName: "convolutionPath"
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            text: root.settings.path || root.t("audio_convolution_empty")
            textFormat: Text.PlainText
            elide: Text.ElideLeft
            color: Theme.textSecondary
            ToolTip.visible: pathHover.hovered && Boolean(root.settings.path)
            ToolTip.text: text
            HoverHandler { id: pathHover }
        }
        TextButton {
            objectName: "convolutionChoose"
            text: root.t("audio_convolution_choose")
            onClicked: chooseFile.open()
        }
        TextButton {
            objectName: "convolutionClear"
            text: root.t("audio_convolution_clear")
            subtle: true
            enabled: Boolean(root.settings.path || root.status.pending_path)
            onClicked: root.submit({path: ""})
        }
    }
    FileDialog {
        id: chooseFile
        objectName: "convolutionFileDialog"
        title: root.t("audio_convolution_choose")
        nameFilters: [root.t("audio_convolution_wav_filter")]
        onAccepted: {
            root.commandError = ""
            root.controller.chooseConvolutionFile(selectedFile)
        }
    }
    Label {
        objectName: "convolutionLoadState"
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        visible: text !== ""
        text: root.loading ? root.t("audio_convolution_loading")
              : root.status.taps > 0 ? root.t("audio_convolution_format")
                  .arg(root.t("audio_convolution_layout_" + root.status.channels))
                  .arg(root.status.sample_rate).arg(root.status.taps) : ""
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
        color: Theme.textMuted
    }
    Label {
        objectName: "convolutionError"
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        visible: text !== ""
        text: !root.loading && (root.commandError || root.status.error)
              ? root.t(root.commandError || root.status.error) : ""
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
        color: Theme.textPrimary
    }
    CheckBox {
        objectName: "convolutionNormalize"
        text: root.t("audio_convolution_normalize")
        checked: root.settings.normalize !== false
        enabled: !root.loading
        palette.windowText: Theme.textPrimary
        Accessible.name: text
        onClicked: {
            const normalize = checked
            checked = Qt.binding(() => root.settings.normalize !== false)
            root.submit({normalize: normalize})
        }
    }
    Repeater {
        model: [
            {key: "trim_db", label: "audio_convolution_trim", min: -24, max: 6, scale: 1, fallback: 0, unit: "dB"},
            {key: "mix", label: "audio_convolution_mix", min: 0, max: 100, scale: 100, fallback: 1, unit: "%"}
        ]
        delegate: RowLayout {
            id: field
            required property var modelData
            readonly property string key: modelData.key
            readonly property real saved: ((root.settings[key] ?? modelData.fallback) * modelData.scale)
            Layout.fillWidth: true
            Label {
                Layout.fillWidth: true
                text: root.t(field.modelData.label)
                textFormat: Text.PlainText
                color: Theme.textSecondary
            }
            InputField {
                objectName: "convolution_" + field.key
                Layout.preferredWidth: 92
                horizontalAlignment: TextInput.AlignRight
                text: String(field.saved)
                readOnly: root.loading
                validator: DoubleValidator {
                    bottom: field.modelData.min; top: field.modelData.max
                    decimals: 2; notation: DoubleValidator.StandardNotation; locale: "C"
                }
                Accessible.name: root.t(field.modelData.label) + " " + field.modelData.unit
                onEditingFinished: {
                    const value = Number(text)
                    if (acceptableInput && value !== field.saved)
                        root.submit({[field.key]: value / field.modelData.scale})
                    text = Qt.binding(() => String(field.saved))
                }
            }
            Label {
                Layout.preferredWidth: 28
                text: field.modelData.unit
                textFormat: Text.PlainText
                color: Theme.textSecondary
            }
        }
    }
}
