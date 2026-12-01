pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id: root
    required property var history
    required property var translator
    required property var transport
    signal openHistory()
    spacing: Theme.spaceMd
    readonly property var stats: history ? history.stats : ({})
    readonly property var days: stats.days || []
    readonly property int leading: days.length ? (new Date(days[0].date + "T12:00:00").getDay() + 6) % 7 : 0
    function t(key) { return translator.text(key, translator.language) }
    function duration(ms) { return t("history_duration").replace("%1", Math.floor((ms || 0) / 3600000)).replace("%2", Math.floor((ms || 0) / 60000) % 60) }

    RowLayout {
        Layout.fillWidth: true
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 2
            Label {
                text: root.t("history_listening")
                color: Theme.textMuted
                font.pixelSize: Theme.fontCaption
            }
            Label {
                text: root.duration(root.stats.week_ms)
                color: Theme.textPrimary
                font.pixelSize: Theme.fontTitle
                font.weight: Font.Bold
                font.family: Theme.fontFamilyMonospace
            }
        }
        TextButton {
            objectName: "homeHistoryButton"
            text: root.t("home_full_history") + " →"
            subtle: true
            onClicked: root.openHistory()
        }
    }

    Label {
        Layout.fillWidth: true
        visible: !root.transport.connected || !root.history || Boolean(root.history.statsError) || root.days.length === 0
        text: root.t(!root.transport.connected ? "home_offline" : root.history && root.history.statsError ? "home_load_failed" : "home_loading")
        color: Theme.textMuted
    }
    TextButton {
        visible: root.transport.connected && root.history && Boolean(root.history.statsError)
        text: root.t("home_retry"); subtle: true; onClicked: root.history.refresh()
    }

    // Compact glowing Bento heatmap
    ColumnLayout {
        Layout.fillWidth: true
        spacing: 6
        visible: root.days.length > 0
        GridLayout {
            id: heatmapGrid
            objectName: "homeListeningHeatmap"
            Layout.fillWidth: true
            columns: 7; columnSpacing: 5; rowSpacing: 5
            Repeater {
                model: root.t("history_weekdays").split(",")
                Label {
                    required property string modelData
                    Layout.fillWidth: true
                    text: modelData
                    horizontalAlignment: Text.AlignHCenter
                    color: Theme.textMuted
                    font.pixelSize: 10
                }
            }
            Repeater {
                model: root.leading + root.days.length
                delegate: Rectangle {
                    id: cell
                    required property int index
                    readonly property var day: index >= root.leading ? root.days[index - root.leading] : ({})
                    readonly property real minutes: (day.listened_ms || 0) / 60000
                    Layout.fillWidth: true
                    implicitHeight: 16
                    radius: 4
                    visible: true
                    opacity: index < root.leading ? 0 : 1
                    color: minutes === 0
                        ? Theme.glassSurface
                        : Qt.rgba(Theme.accentPrimary.r, Theme.accentPrimary.g, Theme.accentPrimary.b, Math.min(1, 0.28 + minutes / 110))
                    border.color: activeFocus ? Theme.accentPrimary : Theme.glassBorder
                    border.width: activeFocus ? 2 : 1
                    activeFocusOnTab: index >= root.leading
                    Accessible.role: Accessible.StaticText
                    Accessible.name: String(day.date || "") + " · " + root.duration(day.listened_ms)
                    HoverHandler { id: hover }
                    ToolTip.visible: cell.index >= root.leading && (hover.hovered || cell.activeFocus)
                    ToolTip.text: cell.Accessible.name
                }
            }
        }
        Label {
            text: root.days.length ? root.days[0].date + " — " + root.days[root.days.length - 1].date : ""
            color: Theme.textMuted
            font.pixelSize: 10
            font.family: Theme.fontFamilyMonospace
        }
    }

    Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.glassBorder }

    ColumnLayout {
        Layout.fillWidth: true
        spacing: 8
        Label {
            text: root.t("history_favorites")
            color: Theme.textSecondary
            font.pixelSize: Theme.fontCaption
            font.weight: Font.DemiBold
        }
        Repeater {
            model: (root.stats.top_songs || []).slice(0, 3)
            delegate: RowLayout {
                id: ranking
                required property var modelData
                required property int index
                Layout.fillWidth: true; Layout.minimumWidth: 0
                spacing: 8
                Label {
                    text: String(ranking.index + 1)
                    color: Theme.accentPrimary
                    font.pixelSize: Theme.fontCaption
                    font.weight: Font.DemiBold
                    font.family: Theme.fontFamilyMonospace
                    Layout.preferredWidth: 16
                }
                ColumnLayout {
                    Layout.fillWidth: true; Layout.minimumWidth: 0; spacing: 1
                    Label {
                        Layout.fillWidth: true
                        text: ranking.modelData.title
                        textFormat: Text.PlainText
                        color: Theme.textPrimary
                        elide: Text.ElideRight
                        font.pixelSize: Theme.fontBodySecondary
                    }
                    Label {
                        Layout.fillWidth: true
                        text: ranking.modelData.artist || root.t("unknown_artist")
                        textFormat: Text.PlainText
                        color: Theme.textMuted
                        elide: Text.ElideRight
                        font.pixelSize: 11
                    }
                }
                Label {
                    text: root.duration(ranking.modelData.listened_ms)
                    color: Theme.textMuted
                    font.pixelSize: 11
                    font.family: Theme.fontFamilyMonospace
                }
            }
        }
        Label {
            objectName: "homeHistoryEmpty"
            Layout.fillWidth: true
            visible: root.days.length > 0 && (root.stats.top_songs || []).length === 0
            text: root.t(root.stats.total_sessions > 0 ? "history_month_empty" : "history_first_use")
            color: Theme.textMuted; wrapMode: Text.WordWrap; font.pixelSize: Theme.fontBodySecondary
        }
    }
}
