pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs as Native
import QtQuick.Layouts

Dialog {
    id: transfer
    property bool exporting: false
    property bool busy: false
    property var report: ({})
    required property var controller
    required property var translator
    signal importStarted()
    signal imported()
    function t(key) { return translator.text(key, translator.language) }
    property string errorText: ""
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(585, parent ? parent.width - 24 : 585)
    title: transfer.t(exporting ? "audio_eq_export" : "audio_eq_import")
    modal: true
    closePolicy: busy ? Popup.NoAutoClose : Popup.CloseOnEscape
    background: Rectangle { objectName: "shortcutBlocker"; color: Theme.glassIsland; radius: Theme.glassRadiusMd; border.color: Theme.glassBorder }
    function show(asExport) {
        exporting = asExport
        busy = asExport
        errorText = ""
        report = ({})
        transferName.text = ""
        transferText.text = ""
        open()
        if (asExport) transfer.controller.exportEqualizerPreset()
    }
    contentItem: ColumnLayout {
        InputField {
            id: transferName
            objectName: "parametricEqPresetName"
            Layout.fillWidth: true; visible: !transfer.exporting
            placeholderText: transfer.t("audio_eq_name"); Accessible.name: placeholderText
            maximumLength: 80
        }
        ScrollView {
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(180, transfer.parent ? transfer.parent.height * .28 : 180)
            TextArea {
                id: transferText
                objectName: "parametricEqPresetText"
                textFormat: TextEdit.PlainText; readOnly: transfer.exporting || transfer.busy
                font.family: Theme.fontFamilyMonospace; selectByMouse: true; wrapMode: TextEdit.Wrap
                placeholderText: transfer.t("audio_eq_apo_text"); Accessible.name: placeholderText
            }
        }
        Label {
            objectName: "parametricEqImportReport"
            Layout.fillWidth: true; visible: transfer.report.bands !== undefined
            textFormat: Text.PlainText; wrapMode: Text.Wrap
            text: {
                const report = transfer.report
                if (report.bands === undefined) return ""
                const preamp = transfer.t(report.preamp ? "audio_eq_import_preamp_yes" : "audio_eq_import_preamp_no")
                return (report.name ? transfer.t("audio_eq_imported").replace("%1", () => report.name) : transfer.t("audio_eq_import_empty"))
                    + "\n" + transfer.t("audio_eq_import_counts").replace("%1", report.bands).replace("%2", preamp)
                          .replace("%3", report.skipped).replace("%4", report.unsupported)
            }
        }
        ScrollView {
            Layout.fillWidth: true
            Layout.preferredHeight: visible ? Math.min(90, warnings.implicitHeight + 8) : 0
            visible: (transfer.report.warnings || []).length > 0
            TextArea {
                id: warnings; readOnly: true; textFormat: TextEdit.PlainText; wrapMode: TextEdit.Wrap
                text: (transfer.report.warnings || []).map(w => transfer.t("audio_eq_import_warning")
                        .replace("%1", w.line).replace("%2", transfer.t("audio_eq_warning_" + w.reason))).join("\n")
            }
        }
        Label { Layout.fillWidth: true; visible: !!transfer.errorText; text: transfer.errorText
            textFormat: Text.PlainText; wrapMode: Text.Wrap; color: Theme.statusError }
        Flow {
            Layout.fillWidth: true; spacing: Theme.spaceXs
            enabled: !transfer.busy
            TextButton { text: transfer.t("audio_eq_open_file"); visible: !transfer.exporting; subtle: true; onClicked: openFile.open() }
            TextButton { text: transfer.t("audio_eq_save_file"); visible: transfer.exporting; subtle: true; enabled: !!transferText.text; onClicked: saveFile.open() }
            TextButton { text: transfer.t("audio_eq_copy"); visible: transfer.exporting; subtle: true; enabled: !!transferText.text
                onClicked: { transferText.selectAll(); transferText.copy() } }
            TextButton {
                objectName: "parametricEqImportSubmit"
                text: transfer.t("audio_eq_import"); visible: !transfer.exporting
                enabled: !!transferName.text.trim() && !!transferText.text.trim()
                onClicked: {
                    transfer.busy = true
                    transfer.errorText = ""
                    transfer.importStarted()
                    transfer.controller.importEqualizerPreset(transferName.text, transferText.text)
                }
            }
            TextButton { objectName: "parametricEqTransferClose"; text: transfer.t("audio_eq_close"); subtle: true; onClicked: transfer.close() }
        }
    }
    Connections {
        target: transfer.controller
        ignoreUnknownSignals: true
        function onEqualizerImportFinished(report, error) {
            if (!transfer.visible || transfer.exporting)
                return
            transfer.busy = false
            transfer.errorText = error || ""
            transfer.report = report
            if (!error && report.name) transfer.imported()
        }
        function onEqualizerExportFinished(text, error) {
            if (!transfer.visible || !transfer.exporting)
                return
            transfer.busy = false
            transfer.errorText = error
            transferText.text = text
        }
    }
    Native.FileDialog {
        id: openFile
        title: transfer.t("audio_eq_open_file"); nameFilters: [transfer.t("audio_eq_text_files") + " (*.txt *.apo)"]
        onAccepted: {
            const file = transfer.controller.readEqualizerFile(selectedFile)
            transfer.errorText = file.ok ? "" : transfer.t("audio_eq_file_read_error")
            if (file.ok) {
                transferText.text = file.text
                if (!transferName.text) {
                    const name = String(selectedFile).split("/").pop()
                    transferName.text = decodeURIComponent(name).replace(/\.[^.]+$/, "").slice(0, 80)
                }
            }
        }
    }
    Native.FileDialog {
        id: saveFile
        title: transfer.t("audio_eq_save_file"); fileMode: Native.FileDialog.SaveFile
        nameFilters: [transfer.t("audio_eq_text_files") + " (*.txt)"]; defaultSuffix: "txt"
        onAccepted: transfer.errorText = transfer.controller.saveEqualizerFile(selectedFile, transferText.text)
            ? "" : transfer.t("audio_eq_file_write_error")
    }
}
