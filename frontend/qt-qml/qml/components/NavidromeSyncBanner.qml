pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

GlassCard {
    id: banner
    required property var navidrome
    required property var translator
    property bool connected: true

    readonly property var sync: navidrome && navidrome.syncStatus ? navidrome.syncStatus : ({})
    readonly property string syncState: String(sync.state || "idle")
    readonly property string phase: String(sync.phase || "")
    readonly property int completed: Number(sync.completed || 0)
    readonly property int total: Number(sync.total || 0)
    readonly property int uploaded: Number(sync.uploaded || 0)
    readonly property int skipped: Number(sync.skipped || 0)
    readonly property int matched: Number(sync.matched || 0)
    readonly property int failed: Number(sync.failed || 0)
    readonly property int playlistsSynced: Number(sync.playlists_synced || 0)
    readonly property int scanCount: Number(sync.scan_count || 0)
    readonly property var warnings: sync.warnings || []
    readonly property var unmatched: sync.unmatched || []

    visible: Boolean(navidrome && !navidrome.syncDismissed && syncState.length > 0 && syncState !== "idle")
    radius: Theme.glassRadiusSm
    implicitHeight: row.implicitHeight + 16

    function t(key) {
        return translator.text(key, translator.language) || key
    }

    function summaryText() {
        if (syncState === "running") {
            let phaseText = t("navidrome_sync_phase_" + phase)
            if (total > 0)
                phaseText += " (" + completed + "/" + total + ")"
            const current = String(sync.current_item || "")
            return current.length > 0 ? (phaseText + " · " + current) : phaseText
        }
        if (syncState === "failed") {
            const msg = String(sync.message || "")
            return t("navidrome_sync_failed").replace("%1", msg.length > 0 ? t(msg) : "")
        }
        if (syncState === "cancelled")
            return t("navidrome_sync_cancelled")

        let base = t("navidrome_sync_finished_summary")
            .replace("%1", String(uploaded))
            .replace("%2", String(matched))
            .replace("%3", String(playlistsSynced))
            .replace("%4", String(skipped))
        if (scanCount > 0)
            base += " · " + t("navidrome_sync_scan_count").replace("%1", String(scanCount))
        if (unmatched.length > 0)
            base += " · " + t("navidrome_sync_unmatched_count").replace("%1", String(unmatched.length))
        if (warnings.length > 0)
            base += " · " + t(String(warnings[0]))
        return base
    }

    RowLayout {
        id: row
        anchors.fill: parent
        anchors.margins: 8
        spacing: 10

        Glyph {
            kind: "navidrome"
            size: 16
            color: banner.syncState === "failed" ? Theme.statusError
                 : banner.syncState === "running" ? Theme.accentPrimary
                 : Theme.textSecondary
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 4

            Label {
                objectName: "navidromeSyncBannerText"
                Layout.fillWidth: true
                text: banner.summaryText()
                color: banner.syncState === "failed" ? Theme.statusError : Theme.textPrimary
                font.pixelSize: Theme.fontCaption
                wrapMode: Text.WordWrap
                textFormat: Text.PlainText
            }

            ProgressBar {
                Layout.fillWidth: true
                visible: banner.syncState === "running"
                indeterminate: banner.total <= 0
                from: 0
                to: Math.max(1, banner.total)
                value: Math.min(banner.total, banner.completed)
            }
        }

        TextButton {
            objectName: "navidromeSyncCancelButton"
            visible: banner.syncState === "running"
            text: banner.t("cancel")
            subtle: true
            enabled: banner.connected
            onClicked: if (banner.navidrome) banner.navidrome.cancelSync()
        }

        IconButton {
            objectName: "navidromeSyncDismissButton"
            visible: banner.syncState !== "running"
            kind: "close"
            tooltipText: banner.t("close")
            onClicked: if (banner.navidrome) banner.navidrome.dismissSyncBanner()
        }
    }
}
