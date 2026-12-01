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
    topInset: 52
    RowLayout {
        anchors.left: parent.left; anchors.right: parent.right; anchors.top: parent.top
        anchors.margins: 16
        spacing: 12
        IconButton {
            kind: "return"; tooltipText: page.translator.text("return_to_browse", page.translator.language)
            onClicked: page.shell.closeNowPlaying()
        }
        Label {
            Layout.fillWidth: true
            text: page.translator.text("now_playing", page.translator.language)
            color: Theme.textMuted; font.pixelSize: Theme.fontBody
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
