import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: root

    property int topInset: 0
    property var lyricsController: null
    property var playbackController: null
    property var appControllers: null
    property var hostWindow: null
    property var translator: null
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
    readonly property bool isPlaying: root.playbackState === "playing"
    readonly property string coverUrl: String(root.song.cover_url || "")
    readonly property real targetArtSize: Math.max(140, Math.min(root.width < 1200 ? Theme.artworkCompact : Theme.artworkWide, height - topInset - 260))

    function formatTime(ms, isDuration) {
        if (isDuration && Number(ms) <= 0) return "--:--"
        const seconds = Math.max(0, Math.floor(Number(ms || 0) / 1000))
        return Math.floor(seconds / 60) + ":" + ("0" + seconds % 60).slice(-2)
    }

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
        anchors.topMargin: root.topInset + 12
        spacing: 32
        Item {
            Layout.preferredWidth: Math.min(380, root.width * 0.36)
            Layout.fillHeight: true
            ColumnLayout {
                anchors.centerIn: parent
                width: parent.width
                spacing: 16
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
                    spacing: 6
                    Label {
                        Layout.fillWidth: true
                        text: root.hasSong ? (root.song.title || i18n.text("untitled", i18n.language)) : i18n.text("no_track_selected", i18n.language)
                        textFormat: Text.PlainText
                        color: root.textStrongColor
                        font.pixelSize: Theme.fontSongTitle
                        font.weight: Font.DemiBold
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.Wrap
                        maximumLineCount: 2
                        elide: Text.ElideRight
                    }
                    ArtistNames {
                        objectName: "playerArtists"
                        Layout.fillWidth: true; Layout.minimumWidth: 0
                        Layout.alignment: Qt.AlignHCenter
                        summarizeOverflow: true
                        remainingTextTemplate: i18n.text("additional_artists", i18n.language)
                        artist: root.hasSong ? String(root.song.artist || "") : ""
                        fallbackText: i18n.text(root.hasSong ? "artist_author" : "choose_audio", i18n.language)
                        color: root.textSoftColor
                        font: Qt.font({family: Theme.fontFamily, pixelSize: Theme.fontBody})
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: root.hasSong && Boolean(root.song.album)
                        text: root.song.album || ""
                        textFormat: Text.PlainText
                        color: root.textMutedColor
                        font.pixelSize: Theme.fontBodySecondary
                        horizontalAlignment: Text.AlignHCenter
                        elide: Text.ElideRight
                    }
                }

                // Immersive stage seek bar
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 4
                    SeekSlider {
                        id: stageTimeline
                        Layout.fillWidth: true
                        duration: root.duration
                        playbackPosition: root.position
                        enabled: root.connected && root.duration > 0
                        onSeekRequested: value => root.seekRequested(value)
                        Accessible.name: i18n.text("playback_progress", i18n.language)
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        Label {
                            text: root.formatTime(stageTimeline.pressed ? stageTimeline.valueAt(stageTimeline.position) : stageTimeline.value, false)
                            color: root.textMutedColor; font.pixelSize: Theme.fontCaption; font.family: Theme.fontFamilyMonospace
                        }
                        Item { Layout.fillWidth: true }
                        Label {
                            text: root.formatTime(root.duration, true)
                            color: root.textMutedColor; font.pixelSize: Theme.fontCaption; font.family: Theme.fontFamilyMonospace
                        }
                    }
                }

                // Centered transport buttons with playback mode & rate
                RowLayout {
                    Layout.alignment: Qt.AlignHCenter
                    spacing: 12
                    PlaybackModeButton {
                        visible: root.playbackController !== null
                        translator: root.translator || i18n
                        controllers: root.appControllers && root.appControllers.extensions ? root.appControllers : null
                        hostWindow: root.hostWindow
                        playbackMode: root.playbackController && root.playbackController.playbackMode !== undefined ? root.playbackController.playbackMode : "sequential"
                        shuffleStrategies: root.playbackController && root.playbackController.shuffleStrategies !== undefined ? root.playbackController.shuffleStrategies : []
                        shuffleStrategy: root.playbackController && root.playbackController.shuffleStrategy !== undefined ? root.playbackController.shuffleStrategy : "shuffle_bag"
                        effectiveShuffleStrategy: root.playbackController && root.playbackController.effectiveShuffleStrategy !== undefined ? root.playbackController.effectiveShuffleStrategy : "shuffle_bag"
                        shuffleSettings: root.appControllers && root.appControllers.extensions ? root.appControllers.extensions.settingsPages : []
                        enabled: root.connected
                        onModeRequested: mode => { if (root.playbackController) root.playbackController.setPlaybackMode(mode) }
                        onStrategyRequested: id => { if (root.playbackController) root.playbackController.setShuffleStrategy(id) }
                    }
                    IconButton {
                        kind: "previous"; cornerRadius: Theme.radiusFull
                        implicitWidth: 38; implicitHeight: 38
                        tooltipText: i18n.text("previous", i18n.language)
                        enabled: root.connected && root.queue.length > 0
                        onClicked: root.previousRequested()
                    }
                    IconButton {
                        kind: root.isPlaying ? "pause" : "play"
                        cornerRadius: Theme.radiusFull
                        implicitWidth: 48; implicitHeight: 48; iconSize: 22
                        fillColor: Theme.accentPrimary; hoverColor: Theme.accentHover; pressedColor: Theme.accentPressed
                        glyphColor: Theme.textOnAccent; hoverGlyphColor: Theme.textOnAccent
                        tooltipText: i18n.text(root.isPlaying ? "pause" : "play", i18n.language)
                        enabled: root.connected && (root.hasSong || root.queue.length > 0)
                        onClicked: root.togglePlayPauseRequested()
                    }
                    IconButton {
                        kind: "next"; cornerRadius: Theme.radiusFull
                        implicitWidth: 38; implicitHeight: 38
                        tooltipText: i18n.text("next", i18n.language)
                        enabled: root.connected && root.queue.length > 0
                        onClicked: root.nextRequested()
                    }
                    PlaybackRateButton {
                        visible: root.playbackController !== null
                        translator: root.translator || i18n
                        playbackRate: root.playbackController && root.playbackController.playbackRate !== undefined ? root.playbackController.playbackRate : root.playbackRate
                        enabled: root.connected && Boolean(root.playbackController && root.playbackController.playbackRateSupported)
                        onRateRequested: rate => { if (root.playbackController) root.playbackController.setPlaybackRate(rate) }
                    }
                }

                // Volume + Metadata edit row
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 10
                    IconButton {
                        kind: root.volume > 0 ? "volume" : "mute"
                        cornerRadius: Theme.radiusFull
                        implicitWidth: 30; implicitHeight: 30
                        tooltipText: i18n.text("volume", i18n.language)
                        enabled: root.connected
                        onClicked: root.volumeRequested(root.volume > 0 ? 0 : 0.8)
                    }
                    PlayerSlider {
                        Layout.fillWidth: true
                        from: 0; to: 1; value: root.volume
                        enabled: root.connected
                        onMoved: root.volumeRequested(value)
                        Accessible.name: i18n.text("volume", i18n.language)
                    }
                    TextButton {
                        text: i18n.text("edit_info", i18n.language)
                        subtle: true
                        enabled: root.hasSong && root.connected
                        onClicked: root.editMetadataRequested()
                    }
                }
            }
        }
        Item { Layout.preferredWidth: 16 }
        GlassCard {
            Layout.fillWidth: true; Layout.fillHeight: true
            ColumnLayout {
                anchors.fill: parent; anchors.margins: 20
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
}
