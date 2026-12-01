import QtQuick
import QtQuick.Layouts
import QtQuick.Controls
import "../components"
// Playback detail consumes the same confirmed controller state as the bottom bar.
// Its Return action closes the overlay and restores the browse surface.
// Transport/seek/volume commands still go through feature controllers.
// The detail view introduces no separate queue or lyric source policy.
PlayerPanel {
    id: page
    required property var shell
    required property var controllers
    required property var translator
    required property var transport
    signal importRequested(int playlistId)
    signal editRequested(var song)
    lyricsController: controllers.lyrics
    playbackController: controllers.playback
    appControllers: controllers
    hostWindow: shell
    translator: translator
    song: shell.song
    lyrics: shell.lyrics
    queue: shell.queue
    duration: shell.duration
    position: shell.position
    playbackRate: controllers.playback.playbackRate
    volume: shell.volume
    playbackState: shell.playbackState
    connected: transport.connected
    errorText: transport.error
    topInset: 68
    GlassCard {
        anchors.left: parent.left; anchors.right: parent.right; anchors.top: parent.top
        anchors.margins: 16
        height: 48
        radius: Theme.radiusFull
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 10; anchors.rightMargin: 14
            spacing: 8
            IconButton {
                kind: "return"; cornerRadius: Theme.radiusFull
                tooltipText: page.translator.text("return_to_browse", page.translator.language)
                onClicked: page.shell.closeNowPlaying()
            }
            Label {
                Layout.fillWidth: true
                text: page.translator.text("now_playing", page.translator.language)
                color: Theme.textSecondary; font.pixelSize: Theme.fontBody; font.weight: Font.Medium
            }
            AudioOutputButton {
                implicitHeight: 30
                controller: page.controllers && page.controllers.audioOutput ? page.controllers.audioOutput : null
                translator: page.translator
                connected: page.transport.connected
            }
            IconButton {
                id: stageWindowModesButton
                kind: "mini"; cornerRadius: Theme.radiusFull
                tooltipText: page.translator.text("window_modes", page.translator.language)
                implicitWidth: 32; implicitHeight: 30
                visible: Boolean(page.shell.windowModes)
                onClicked: stageWindowModesMenu.openAt(stageWindowModesButton)
            }
            ActionMenu {
                id: stageWindowModesMenu
                readonly property var manager: page.shell.windowModes || null
                actions: [
                    {key: "mini", label: page.translator.text("mini_mode", page.translator.language), enabled: manager !== null},
                    {key: "lyrics", label: page.translator.text(manager && manager.desktopLyricsVisible ? "desktop_lyrics_hide" : "desktop_lyrics_show", page.translator.language), enabled: manager !== null && manager.desktopLyricsSupported},
                    {key: "lock", label: page.translator.text(manager && manager.desktopLyricsLocked ? "desktop_lyrics_unlock" : "desktop_lyrics_lock", page.translator.language), enabled: manager !== null && manager.desktopLyricsVisible && manager.canLockDesktopLyrics}
                ]
                onChosen: action => {
                    if (!manager) return
                    if (action === "mini") manager.miniMode = true
                    else if (action === "lyrics") manager.desktopLyricsVisible = !manager.desktopLyricsVisible
                    else manager.desktopLyricsLocked = !manager.desktopLyricsLocked
                }
            }
            Button {
                id: stageQueueBtn
                hoverEnabled: true
                implicitHeight: 30
                implicitWidth: stageQueueContent.implicitWidth + 16
                Accessible.role: Accessible.Button
                Accessible.name: page.translator.text("queue", page.translator.language) + " (" + page.shell.queue.length + ")"
                ToolTip.visible: visible && hovered
                ToolTip.text: Accessible.name
                onClicked: page.shell.queueOpen = !page.shell.queueOpen
                contentItem: RowLayout {
                    id: stageQueueContent
                    spacing: 4
                    Glyph { Layout.preferredWidth: 18; Layout.preferredHeight: 18; size: 18; kind: "queue"; color: page.shell.queueOpen ? Theme.accentPrimary : stageQueueBtn.hovered ? Theme.textPrimary : Theme.textMuted }
                    Label {
                        visible: page.shell.queue.length > 0
                        text: String(page.shell.queue.length)
                        color: page.shell.queueOpen ? Theme.accentPrimary : Theme.textSecondary
                        font.pixelSize: Theme.fontCaption
                        font.weight: Font.DemiBold
                    }
                }
                background: Rectangle {
                    radius: Theme.radiusFull
                    color: stageQueueBtn.down ? Theme.glassSurfaceActive : stageQueueBtn.hovered || page.shell.queueOpen ? Theme.glassSurfaceHover : "transparent"
                }
            }
        }
    }
    onAddRequested: page.importRequested(0)
    onTogglePlayPauseRequested: controllers.playback.togglePlayPause()
    onNextRequested: controllers.playback.next()
    onPreviousRequested: controllers.playback.previous()
    onSeekRequested: value => controllers.playback.seek(value)
    onVolumeRequested: value => controllers.playback.setVolume(value)
    onEditMetadataRequested: page.editRequested(shell.song)
}
