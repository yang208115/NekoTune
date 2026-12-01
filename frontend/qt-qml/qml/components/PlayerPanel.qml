import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: root

    property int topInset: 0
    property var lyricsController: null
    property var song: ({})
    property var lyrics: ({})
    property var queue: []
    property real duration: 0
    property real position: 0
    property real playbackRate: 1.0
    property real volume: 0.8
    property string playbackState: "stopped"
    property bool connected: false
    property string errorText: ""

    property color panelColor: Theme.bgSurface
    property color lineColor: Theme.borderSubtle
    property color textStrongColor: Theme.textPrimary
    property color textSoftColor: Theme.textSecondary
    property color textMutedColor: Theme.textMuted
    property color lavenderColor: Theme.accentPrimary
    property color roseColor: Theme.accentSecondary

    readonly property bool hasSong: Boolean(root.song && root.song.song_id)
    readonly property string coverUrl: String(root.song.cover_url || "")
    readonly property real targetArtSize: Math.max(140, Math.min(root.width < 1200 ? Theme.artworkCompact : Theme.artworkWide, height - topInset - 180))

    signal addRequested()
    signal togglePlayPauseRequested()
    signal nextRequested()
    signal previousRequested()
    signal seekRequested(real positionMs)
    signal volumeRequested(real value)
    signal editMetadataRequested()

    RowLayout {
        anchors.fill: parent
        anchors.margins: 32
        anchors.topMargin: root.topInset + 16
        spacing: 40
        Item {
            Layout.preferredWidth: Math.min(340, root.width * 0.34)
            Layout.fillHeight: true
            ColumnLayout {
                anchors.centerIn: parent
                width: parent.width
                spacing: 20
                AlbumArt {
                    Layout.alignment: Qt.AlignHCenter
                    Layout.preferredWidth: root.targetArtSize
                    Layout.preferredHeight: root.targetArtSize
                    maxDimension: root.targetArtSize
                    hasSong: root.hasSong
                    coverUrl: root.coverUrl
                    playbackState: root.playbackState
                    lavenderColor: root.lavenderColor
                    roseColor: root.roseColor
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    Label {
                        Layout.fillWidth: true
                        text: root.hasSong ? (root.song.title || i18n.text("untitled", i18n.language)) : i18n.text("no_track_selected", i18n.language)
                        textFormat: Text.PlainText
                        color: root.textStrongColor
                        font.pixelSize: Theme.fontSongTitle
                        font.weight: Font.DemiBold
                        wrapMode: Text.Wrap
                        maximumLineCount: 2
                        elide: Text.ElideRight
                    }
                    ArtistNames {
                        objectName: "playerArtists"
                        Layout.fillWidth: true; Layout.minimumWidth: 0
                        artist: root.hasSong ? String(root.song.artist || "") : ""
                        fallbackText: i18n.text(root.hasSong ? "artist_author" : "choose_audio", i18n.language)
                        color: root.textSoftColor
                        font.pixelSize: Theme.fontBody
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: root.hasSong && Boolean(root.song.album)
                        text: root.song.album || ""
                        textFormat: Text.PlainText
                        color: root.textMutedColor
                        font.pixelSize: Theme.fontBodySecondary
                        elide: Text.ElideRight
                    }
                    TextButton {
                        Layout.topMargin: 8
                        text: i18n.text("edit_info", i18n.language)
                        subtle: true
                        enabled: root.hasSong && root.connected
                        onClicked: root.editMetadataRequested()
                    }
                }
            }
        }
        Rectangle { Layout.fillHeight: true; Layout.preferredWidth: 1; color: root.lineColor }
        ColumnLayout {
            Layout.fillWidth: true; Layout.fillHeight: true
            spacing: 12
            LyricsPanel {
                controller: root.lyricsController
                Layout.fillWidth: true; Layout.fillHeight: true
                song: root.song; lyrics: root.lyrics
                position: root.position; playbackRate: root.playbackRate
                playing: root.playbackState === "playing"
                connected: root.connected
                onSeekRequested: pos => root.seekRequested(pos)
            }
            Label {
                Layout.fillWidth: true
                visible: root.errorText.length > 0
                text: root.errorText
                textFormat: Text.PlainText
                color: Theme.statusError
                wrapMode: Text.WordWrap
                font.pixelSize: Theme.fontCaption
            }
        }
    }
}
