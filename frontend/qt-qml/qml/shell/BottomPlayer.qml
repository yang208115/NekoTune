pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../components"

// Floating frosted-glass bottom playback dock.
// Preserves transport centering and playerSecondaryControls geometry contracts.
Item {
    id: bar
    required property var shell
    required property var controller
    required property var translator
    signal editRequested(var song)
    property bool addPending: false
    property string addError: ""
    readonly property int leftWidth: shell.width < 1200 ? 204 : 248
    readonly property int rightWidth: shell.width < 1200 ? 160 : 220
    readonly property int compactBtnWidth: shell.width < 1200 ? 26 : 30
    readonly property bool eqSupported: Boolean(bar.controller && bar.controller.audioSettings && bar.controller.audioSettings.equalizer_supported !== false)
    readonly property bool eqEnabled: Boolean(bar.controller && bar.controller.audioSettings && bar.controller.audioSettings.equalizer && bar.controller.audioSettings.equalizer.enabled)
    readonly property var playlists: shell.app && shell.app.playlists ? shell.app.playlists : null
    readonly property string coverUrl: String(shell.song.cover_url || "")
    Layout.fillWidth: true
    Layout.preferredHeight: Theme.bottomBarHeight + 8

    function t(key) { return translator.text(key, translator.language) }
    function formatTime(ms, isDuration) {
        if (isDuration && Number(ms) <= 0) return "--:--"
        const seconds = Math.max(0, Math.floor(Number(ms || 0) / 1000))
        return Math.floor(seconds / 60) + ":" + ("0" + seconds % 60).slice(-2)
    }

    GlassCard {
        anchors.fill: parent
        anchors.leftMargin: 14
        anchors.rightMargin: 14
        anchors.bottomMargin: 10
        elevated: true
        radius: Theme.glassRadiusLg
    }

    RowLayout {
        anchors.left: parent.left
        anchors.leftMargin: 28
        anchors.verticalCenter: parent.verticalCenter
        anchors.verticalCenterOffset: 7
        width: bar.leftWidth
        spacing: 10
        Button {
            objectName: "nowPlayingCoverButton"
            implicitWidth: 42; implicitHeight: 42
            enabled: bar.shell.hasSong
            Accessible.name: bar.t("now_playing")
            background: Rectangle { color: Theme.glassSurface; radius: Theme.glassRadiusSm; border.color: Theme.glassBorder }
            contentItem: Item {
                CoverImage {
                    anchors.fill: parent
                    radius: Theme.glassRadiusSm
                    hasSong: bar.shell.hasSong
                    source: bar.coverUrl
                    imageObjectName: "nowPlayingCover"
                }
            }
            onClicked: bar.shell.openNowPlaying()
            ToolTip.visible: visible && (hovered || activeFocus)
            ToolTip.text: bar.t("now_playing")
        }
        Button {
            Layout.fillWidth: true
            enabled: bar.shell.hasSong
            padding: 0
            Accessible.name: bar.shell.hasSong ? String(bar.shell.song.title) : bar.t("no_track_selected")
            background: Item {}
            contentItem: ColumnLayout {
                spacing: 2
                Label {
                    Layout.fillWidth: true
                    text: bar.shell.hasSong ? bar.shell.song.title || bar.t("untitled") : bar.t("no_track_selected")
                    color: Theme.textPrimary; font.pixelSize: Theme.fontBody; font.weight: Font.DemiBold
                    elide: Text.ElideRight; textFormat: Text.PlainText
                }
                ArtistNames {
                    id: nowPlayingArtists
                    objectName: "nowPlayingArtists"
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    summarizeOverflow: true
                    remainingTextTemplate: bar.t("additional_artists")
                    artist: bar.shell.hasSong ? String(bar.shell.song.artist || "") : ""
                    fallbackText: bar.t(bar.shell.hasSong ? "unknown_artist" : "browse_library")
                }
            }
            onClicked: bar.shell.openNowPlaying()
            ToolTip.visible: visible && (hovered || activeFocus)
            ToolTip.text: String(bar.shell.song.title || "")
                + (nowPlayingArtists.names.length ? "\n" + nowPlayingArtists.names.join(" · ") : "")
        }
        IconButton {
            id: songMore
            kind: "more"; implicitWidth: 32; implicitHeight: 36; cornerRadius: Theme.radiusFull
            enabled: bar.shell.hasSong
            tooltipText: bar.t("track_actions")
            onClicked: songMenu.openAt(songMore)
        }
    }

    Item {
        objectName: "transportControls"
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.verticalCenter: parent.verticalCenter
        anchors.verticalCenterOffset: 7
        width: Math.min(480, bar.width - 2 * (Math.max(bar.leftWidth, bar.rightWidth) + 44))
        height: 44
        RowLayout {
            anchors.centerIn: parent
            spacing: 10
            PlaybackModeButton {
                translator: bar.translator
                controllers: bar.shell.app && bar.shell.app.extensions ? bar.shell.app : null
                hostWindow: bar.shell
                playbackMode: bar.controller && bar.controller.playbackMode !== undefined ? bar.controller.playbackMode : "sequential"
                shuffleStrategies: bar.controller && bar.controller.shuffleStrategies !== undefined ? bar.controller.shuffleStrategies : []
                shuffleStrategy: bar.controller && bar.controller.shuffleStrategy !== undefined ? bar.controller.shuffleStrategy : "shuffle_bag"
                effectiveShuffleStrategy: bar.controller && bar.controller.effectiveShuffleStrategy !== undefined ? bar.controller.effectiveShuffleStrategy : "shuffle_bag"
                shuffleSettings: bar.shell.app && bar.shell.app.extensions ? bar.shell.app.extensions.settingsPages : []
                enabled: bar.shell.transport.connected
                onModeRequested: mode => bar.controller.setPlaybackMode(mode)
                onStrategyRequested: id => bar.controller.setShuffleStrategy(id)
            }
            IconButton {
                objectName: "previousTrackButton"; kind: "previous"; cornerRadius: Theme.radiusFull
                tooltipText: bar.t("previous")
                enabled: bar.shell.transport.connected && bar.shell.queue.length > 0
                onClicked: bar.controller.previous()
            }
            IconButton {
                objectName: "mainPlayButton"
                kind: bar.shell.isPlaying ? "pause" : "play"
                tooltipText: bar.t(bar.shell.isPlaying ? "pause" : "play")
                implicitWidth: 42; implicitHeight: 42; iconSize: 20; cornerRadius: Theme.radiusFull
                fillColor: Theme.accentPrimary; hoverColor: Theme.accentHover; pressedColor: Theme.accentPressed
                glyphColor: Theme.textOnAccent; hoverGlyphColor: Theme.textOnAccent
                enabled: bar.shell.transport.connected && (bar.shell.hasSong || bar.shell.queue.length > 0)
                onClicked: bar.controller.togglePlayPause()
            }
            IconButton {
                objectName: "nextTrackButton"; kind: "next"; cornerRadius: Theme.radiusFull
                tooltipText: bar.t("next")
                enabled: bar.shell.transport.connected && bar.shell.queue.length > 0
                onClicked: bar.controller.next()
            }
            PlaybackRateButton {
                translator: bar.translator
                playbackRate: bar.controller && bar.controller.playbackRate !== undefined ? bar.controller.playbackRate : 1.0
                enabled: bar.shell.transport.connected && Boolean(bar.controller && bar.controller.playbackRateSupported)
                onRateRequested: rate => bar.controller.setPlaybackRate(rate)
            }
        }
    }

    RowLayout {
        anchors.left: parent.left; anchors.right: parent.right; anchors.top: parent.top
        anchors.leftMargin: 32; anchors.rightMargin: 32; anchors.topMargin: 4
        height: 22
        spacing: Theme.spaceSm
        Label { Layout.preferredWidth: 40; text: bar.formatTime(timeline.pressed ? timeline.valueAt(timeline.position) : timeline.value, false); color: Theme.textMuted; font.pixelSize: Theme.fontCaption; font.family: Theme.fontFamilyMonospace; horizontalAlignment: Text.AlignRight }
        SeekSlider {
            id: timeline; objectName: "playbackSeekSlider"
            Layout.fillWidth: true
            duration: bar.shell.duration; playbackPosition: bar.shell.position
            enabled: bar.shell.transport.connected && duration > 0
                && (bar.controller && (!bar.controller.capabilities || bar.controller.capabilities.can_seek !== false))
            onSeekRequested: value => bar.controller.seek(value)
            Accessible.name: bar.t("playback_progress")
        }
        Label { Layout.preferredWidth: 40; text: bar.formatTime(bar.shell.duration, true); color: Theme.textMuted; font.pixelSize: Theme.fontCaption; font.family: Theme.fontFamilyMonospace }
    }

    Item {
        id: rightControls
        objectName: "playerSecondaryControls"
        anchors.right: parent.right; anchors.rightMargin: 28; anchors.verticalCenter: parent.verticalCenter; anchors.verticalCenterOffset: 7
        width: bar.rightWidth
        height: 60
        RowLayout {
            anchors.left: parent.left
            y: 0
            width: parent.width
            height: 28
            spacing: Theme.spaceXs
            IconButton { objectName: "volumeMuteButton"; kind: bar.shell.volume > 0 ? "volume" : "mute"; cornerRadius: Theme.radiusFull; tooltipText: bar.t("volume"); enabled: bar.shell.transport.connected; implicitWidth: 30; implicitHeight: 28; onClicked: bar.controller.toggleMute() }
            PlayerSlider {
                objectName: "volumeSlider"
                Layout.fillWidth: true; Layout.minimumWidth: 72
                from: 0; to: 1; value: bar.shell.volume
                enabled: bar.shell.transport.connected
                onMoved: bar.controller.setVolume(value)
                Accessible.name: bar.t("volume")
            }
        }
        RowLayout {
            id: viewControls
            anchors.right: parent.right; anchors.bottom: parent.bottom
            width: implicitWidth
            spacing: bar.shell.width < 1200 ? 2 : Theme.spaceXs
            AudioOutputButton {
                implicitWidth: bar.compactBtnWidth; implicitHeight: 28
                controller: bar.shell.app ? bar.shell.app.audioOutput || null : null
                translator: bar.translator; connected: bar.shell.transport.connected
            }
            IconButton {
                id: equalizerQuickButton
                objectName: "equalizerQuickButton"
                kind: "audio_engine"
                cornerRadius: Theme.radiusFull
                implicitWidth: bar.compactBtnWidth; implicitHeight: 28
                iconSize: 16
                glyphColor: bar.eqEnabled ? Theme.accentPrimary : Theme.textMuted
                fillColor: bar.eqEnabled ? Theme.glassSurfaceActive : "transparent"
                enabled: bar.shell.transport.connected
                tooltipText: bar.t(bar.eqEnabled ? "audio_eq_quick_on" : "audio_eq_quick_off")
                onClicked: {
                    if (bar.shell && typeof bar.shell.openAudioModule === "function")
                        bar.shell.openAudioModule("equalizer")
                    else if (bar.shell && typeof bar.shell.navigate === "function")
                        bar.shell.navigate("audio_engine")
                }
            }
            IconButton {
                id: windowModesButton
                objectName: "windowModesButton"
                kind: "mini"; cornerRadius: Theme.radiusFull; tooltipText: bar.t("window_modes")
                implicitWidth: bar.compactBtnWidth; implicitHeight: 28
                visible: Boolean(bar.shell.windowModes)
                onClicked: windowModesMenu.openAt(windowModesButton)
            }
            ActionMenu {
                id: windowModesMenu
                readonly property var manager: bar.shell.windowModes || null
                actions: [
                    {key: "mini", label: bar.t("mini_mode"), enabled: manager !== null},
                    {key: "lyrics", label: bar.t(manager && manager.desktopLyricsVisible ? "desktop_lyrics_hide" : "desktop_lyrics_show"), enabled: manager !== null && manager.desktopLyricsSupported},
                    {key: "lock", label: bar.t(manager && manager.desktopLyricsLocked ? "desktop_lyrics_unlock" : "desktop_lyrics_lock"), enabled: manager !== null && manager.desktopLyricsVisible && manager.canLockDesktopLyrics}
                ]
                onChosen: action => {
                    if (!manager) return
                    if (action === "mini") manager.miniMode = true
                    else if (action === "lyrics") manager.desktopLyricsVisible = !manager.desktopLyricsVisible
                    else manager.desktopLyricsLocked = !manager.desktopLyricsLocked
                }
            }
            IconButton {
                objectName: "nowPlayingButton"
                implicitWidth: bar.compactBtnWidth; implicitHeight: 28; cornerRadius: Theme.radiusFull
                kind: "lyrics"; tooltipText: bar.t("now_playing")
                glyphColor: bar.shell.nowPlayingOpen ? Theme.accentPrimary : Theme.textMuted
                enabled: bar.shell.hasSong
                onClicked: bar.shell.nowPlayingOpen ? bar.shell.closeNowPlaying() : bar.shell.openNowPlaying()
            }
            Button {
                id: queueToggle
                objectName: "queueToggleButton"
                hoverEnabled: true
                implicitHeight: 28
                implicitWidth: queueContent.implicitWidth + (bar.shell.width < 1200 ? 6 : Theme.spaceSm) * 2
                Accessible.role: Accessible.Button
                Accessible.name: bar.t("queue") + " (" + bar.shell.queue.length + ")"
                ToolTip.visible: hovered && ToolTip.text.length > 0
                ToolTip.text: bar.t("queue") + " (" + bar.shell.queue.length + ")"
                ToolTip.delay: 400
                onClicked: bar.shell.queueOpen = !bar.shell.queueOpen
                contentItem: RowLayout {
                    id: queueContent
                    spacing: Theme.spaceXs
                    Glyph { Layout.preferredWidth: 18; Layout.preferredHeight: 18; size: 18; kind: "queue"; color: bar.shell.queueOpen ? Theme.accentPrimary : queueToggle.hovered ? Theme.textPrimary : Theme.textMuted }
                    Label {
                        visible: bar.shell.queue.length > 0
                        text: String(bar.shell.queue.length)
                        color: bar.shell.queueOpen ? Theme.accentPrimary : Theme.textSecondary
                        font.pixelSize: Theme.fontCaption
                        font.weight: Font.DemiBold
                    }
                }
                background: Rectangle {
                    radius: Theme.radiusFull
                    color: queueToggle.down ? Theme.glassSurfaceActive : queueToggle.hovered || bar.shell.queueOpen ? Theme.glassSurfaceHover : "transparent"
                    Rectangle {
                        anchors.fill: parent; anchors.margins: -4; radius: parent.radius + 4
                        color: "transparent"; border.color: Theme.accentPrimary; border.width: 2
                        visible: queueToggle.activeFocus
                    }
                }
            }
        }
    }

    ActionMenu {
        id: songMenu
        actions: [
            {key: "edit", label: bar.t("edit_info"), enabled: bar.shell.transport.connected},
            {key: "playlist", label: bar.t("add_to_playlist"), enabled: bar.shell.transport.connected},
            {key: "stop", label: bar.t("stop"), enabled: bar.shell.transport.connected}
        ]
        onChosen: action => {
            if (action === "edit") bar.editRequested(bar.shell.song)
            else if (action === "stop") bar.controller.stop()
            else { bar.addError = ""; picker.open() }
        }
    }
    Popup {
        id: picker
        parent: Overlay.overlay; anchors.centerIn: parent
        width: 360; height: Math.min(400, parent.height - 40); padding: 20
        modal: true; focus: true
        closePolicy: bar.addPending ? Popup.NoAutoClose : Popup.CloseOnEscape | Popup.CloseOnPressOutside
        background: Rectangle { objectName: "shortcutBlocker"; color: Theme.glassIsland; radius: Theme.glassRadiusLg; border.color: Theme.glassBorder }
        ColumnLayout {
            anchors.fill: parent; spacing: Theme.spaceMd
            Label { text: bar.t("add_to_playlist"); color: Theme.textPrimary; font.pixelSize: Theme.fontDialogTitle }
            ListView {
                Layout.fillWidth: true; Layout.fillHeight: true; clip: true
                model: bar.playlists ? bar.playlists.model : null
                ScrollBar.vertical: ScrollBar {}
                delegate: TextButton {
                    required property var modelData
                    width: ListView.view.width; text: modelData.name; subtle: true
                    enabled: !bar.addPending && bar.shell.transport.connected
                    onClicked: { bar.addPending = true; bar.playlists.managePlaylist("add", {id: Number(modelData.id), song_id: Number(bar.shell.song.song_id)}) }
                }
                Label { width: parent.width; anchors.centerIn: parent; wrapMode: Text.WordWrap; visible: (!bar.playlists || bar.playlists.model.count === 0); text: bar.t("no_playlists"); color: Theme.textMuted }
            }
            Label { Layout.fillWidth: true; text: bar.addError; visible: Boolean(bar.addError); color: Theme.statusError; wrapMode: Text.WordWrap; textFormat: Text.PlainText }
            TextButton { Layout.alignment: Qt.AlignRight; text: bar.t("cancel"); subtle: true; enabled: !bar.addPending; onClicked: picker.close() }
        }
    }
    Connections {
        target: bar.playlists
        function onRequestSucceeded(method) { if (method === "playlist.add" && bar.addPending) { bar.addPending = false; picker.close() } }
        function onRequestFailed(method, message) { if (method === "playlist.add" && bar.addPending) { bar.addPending = false; bar.addError = message } }
    }
}
