pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

GridView {
    id: root
    required property var items
    required property var translator
    property string kind: "album"
    property bool connected: true
    signal opened(var item)
    signal playRequested(var item)
    signal starToggled(var item)

    function t(key) { return translator.text(key, translator.language) || key }

    clip: true
    cellWidth: width / Math.max(1, Math.floor(width / 188))
    cellHeight: 248
    model: items
    ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

    delegate: TextButton {
        id: card
        required property var modelData
        required property int index
        objectName: "navidromeGridCard_" + root.kind + "_" + index
        width: root.cellWidth - 12
        height: root.cellHeight - 12
        subtle: true
        cornerRadius: Theme.glassRadiusMd
        text: modelData.name || root.t("library_unknown_album")
        onClicked: root.opened(modelData)

        contentItem: ColumnLayout {
            spacing: Theme.spaceSm
            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                radius: Theme.glassRadiusSm
                color: Theme.glassSurface
                border.color: Theme.glassBorder
                clip: true
                SizedImage { anchors.fill: parent; source: "qrc:/artwork/default-cover.png"; fillMode: Image.PreserveAspectCrop }
                SizedImage { anchors.fill: parent; source: String(card.modelData.cover_url || ""); fillMode: Image.PreserveAspectCrop; asynchronous: true; visible: status === Image.Ready }
            }
            Label {
                Layout.fillWidth: true
                text: card.text
                textFormat: Text.PlainText
                color: Theme.textPrimary
                elide: Text.ElideRight
                font.weight: Font.DemiBold
            }
            Label {
                Layout.fillWidth: true
                text: root.kind === "artist"
                    ? (Number(card.modelData.album_count || 0) === 1
                        ? root.t("navidrome_album_count_one")
                        : root.t("navidrome_album_count").replace("%1", Number(card.modelData.album_count || 0)))
                    : (card.modelData.artist || root.t("unknown_artist"))
                textFormat: Text.PlainText
                color: Theme.textMuted
                elide: Text.ElideRight
                font.pixelSize: Theme.fontCaption
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 4
                Label {
                    Layout.fillWidth: true
                    text: root.kind === "album"
                        ? root.translator.countText("tracks", Number(card.modelData.song_count || 0), root.translator.language)
                        : ""
                    color: Theme.textMuted
                    font.pixelSize: Theme.fontCaption
                    elide: Text.ElideRight
                }
                IconButton {
                    visible: root.kind === "album"
                    kind: "play"
                    tooltipText: root.t("play")
                    enabled: root.connected
                    onClicked: root.playRequested(card.modelData)
                }
                IconButton {
                    kind: card.modelData.starred ? "heart_filled" : "heart"
                    tooltipText: root.t(card.modelData.starred ? "navidrome_unstar" : "navidrome_star")
                    enabled: root.connected
                    onClicked: root.starToggled(card.modelData)
                }
            }
        }
    }
}
