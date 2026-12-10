pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../components"

// Layout 3 Bento home workspace: 4 frosted-glass Bento cards (Now Playing,
// Playlists 2x2 grid, Recent tracks, Listening footprint -> History).
Item {
    id: page
    required property var shell
    required property var controllers
    required property var translator
    required property var transport
    signal importRequested(int playlistId)

    readonly property var theme: shell.theme
    readonly property bool compact: shell.width < 1200
    readonly property var songs: controllers.library.songs.items
    readonly property var playlists: controllers.playlists.model.items
    readonly property var navidrome: controllers && controllers.navidrome ? controllers.navidrome : null
    readonly property bool navidromeConfigured: Boolean(navidrome && navidrome.configured)
    readonly property var navidromeAlbums: navidrome ? (navidrome.homeAlbums || []).slice(0, 4) : []
    readonly property string navidromeServerName: {
        if (!navidrome || !navidrome.servers) return ""
        const active = navidrome.servers.find(s => s.id === navidrome.activeServerId) || navidrome.servers[0]
        return active ? String(active.name || active.base_url || "") : ""
    }
    property string recentView: "added"
    readonly property var recentSongs: recentView === "played"
        ? songs.filter(song => Number.isFinite(Date.parse(String(song.last_played_at || ""))))
            .sort((a, b) => Date.parse(b.last_played_at) - Date.parse(a.last_played_at) || Number(a.song_id) - Number(b.song_id)).slice(0, 5)
        : songs.slice().sort((a, b) => Number(b.song_id) - Number(a.song_id)).slice(0, 5)
    readonly property bool hasPlayableSongs: songs.some(song => song.available)
    readonly property bool initialLoading: !controllers.library.loaded && controllers.library.loading
    readonly property bool initialFailed: !controllers.library.loaded && !controllers.library.loading
    readonly property string primaryAction: shell.hasSong ? (shell.isPlaying ? "pause" : shell.playbackState === "paused" ? "home_resume" : "play")
                                           : shell.queue.length ? "home_play_queue"
                                           : hasPlayableSongs ? "home_play_library" : "import_music"
    property int selectedSongId: 0
    property int skippedCount: 0
    property bool playbackPending: false
    property alias contentY: scroll.contentY

    function t(key) { return translator.text(key, translator.language) }
    function showLibrary() {
        controllers.library.searchText = ""
        controllers.library.selectedTagIds = []
        shell.navigate("library")
    }
    function newPlaylist() {
        if (transport.connected && shell.queuePage()) shell.queuePage().newPlaylist()
    }
    function playSongs(items, startSongId) {
        skippedCount = 0
        playbackPending = true
        controllers.library.playSongs(items.map(song => Number(song.song_id)), startSongId)
    }
    function activatePrimary() {
        if (!transport.connected) return
        if (shell.hasSong) controllers.playback.togglePlayPause()
        else if (shell.queue.length) controllers.playback.play()
        else if (hasPlayableSongs) playSongs(songs, 0)
        else if (controllers.library.loaded) importRequested(0)
    }
    function playRecent(song, toggleCurrent) {
        if (!transport.connected || !song.available || playbackPending) return
        if (toggleCurrent && Number(song.song_id) === Number(shell.song.song_id)) controllers.playback.togglePlayPause()
        else playSongs(recentSongs, Number(song.song_id))
    }
    function playlistCover(playlist) {
        for (const item of playlist.items || []) {
            const record = songs.find(song => Number(song.song_id) === Number(item.song_id))
            if (record && record.cover_url) return String(record.cover_url)
            if (item.cover_url) return String(item.cover_url)
        }
        return ""
    }
    function currentLyricPreview() {
        const lyr = page.shell.lyrics
        if (!lyr || !lyr.lines || !lyr.lines.length) return ""
        const pos = Number(page.shell.position || 0)
        let activeLine = lyr.lines[0]
        for (const line of lyr.lines) {
            if (Number(line.time_ms || 0) <= pos) activeLine = line
            else break
        }
        return activeLine ? String(activeLine.text || "") : ""
    }
    onRecentSongsChanged: {
        if (!recentSongs.some(song => Number(song.song_id) === selectedSongId)) selectedSongId = 0
    }
    Connections {
        target: page.controllers.library
        function onLibraryPlaybackSkipped(count) { if (page.playbackPending) page.skippedCount = count }
        function onRequestSucceeded(method) { if (method === "library.play") page.playbackPending = false }
        function onRequestFailed(method, message) { if (method === "library.play") page.playbackPending = false }
    }

    Flickable {
        id: scroll
        objectName: "homeScroll"
        anchors.fill: parent
        clip: true
        contentWidth: width
        contentHeight: content.implicitHeight + 24
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {}

        ColumnLayout {
            id: content
            x: 6; y: 4
            width: scroll.width - 12
            spacing: 14

            // Top summary strip
            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                Label {
                    objectName: "homeSummary"
                    Layout.fillWidth: true
                    text: page.controllers.library.loaded
                        ? page.t("home_counts").replace("%1", page.songs.length).replace("%2", page.playlists.length)
                        : page.t(!page.transport.connected ? "home_offline" : page.initialFailed ? "home_load_failed" : "home_loading")
                    color: Theme.textMuted; font.pixelSize: Theme.fontBodySecondary
                    elide: Text.ElideRight
                }
                TextButton {
                    objectName: "homeImportButton"
                    text: page.t("import_music"); subtle: true
                    enabled: page.transport.connected
                    onClicked: page.importRequested(0)
                }
            }

            Label {
                Layout.fillWidth: true
                visible: page.skippedCount > 0
                text: page.t("unavailable_skipped").replace("%1", page.skippedCount)
                color: Theme.statusWarning; wrapMode: Text.WordWrap
            }

            // 12-column Bento grid (stacks cleanly in compact mode without cyclic sizing)
            GridLayout {
                id: bentoGrid
                Layout.fillWidth: true
                columns: page.compact ? 1 : 12
                columnSpacing: 14
                rowSpacing: 14

                // 1. Top-Left Bento (5 cols): Now Playing Hero Card
                GlassCard {
                    objectName: "homeNowPlaying"
                    Layout.fillWidth: true
                    Layout.fillHeight: !page.compact
                    Layout.columnSpan: page.compact ? 1 : 5
                    Layout.preferredWidth: 1
                    Layout.minimumWidth: 0
                    implicitHeight: Math.max(220, heroCol.implicitHeight + 36)

                    ColumnLayout {
                        id: heroCol
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.margins: 18
                        spacing: 16

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 16
                            CoverImage {
                                Layout.preferredWidth: 104
                                Layout.preferredHeight: 104
                                radius: Theme.glassRadiusMd
                                hasSong: page.shell.hasSong
                                source: page.shell.hasSong ? String(page.shell.song.cover_url || "") : ""
                                imageObjectName: "homeCurrentCover"
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                spacing: 5
                                Rectangle {
                                    implicitWidth: stateLbl.implicitWidth + 16
                                    implicitHeight: 22
                                    radius: Theme.radiusFull
                                    color: Theme.glassSurfaceHover
                                    border.color: Theme.glassBorder
                                    Label {
                                        id: stateLbl
                                        anchors.centerIn: parent
                                        text: page.t(page.shell.hasSong ? (page.shell.isPlaying ? "now_playing" : page.shell.playbackState) : "home_welcome")
                                        color: page.shell.isPlaying ? Theme.accentPrimary : Theme.textSecondary
                                        font.pixelSize: 11
                                        font.weight: Font.Medium
                                    }
                                }
                                Label {
                                    id: heroTitle
                                    Layout.fillWidth: true
                                    text: page.shell.hasSong ? String(page.shell.song.title || page.t("untitled")) : page.t("home_make_time")
                                    textFormat: Text.PlainText; color: Theme.textPrimary
                                    font.pixelSize: Theme.fontSongTitle; font.weight: Font.DemiBold
                                    elide: Text.ElideRight
                                    HoverHandler { id: titleHover }
                                    ToolTip.visible: titleHover.hovered
                                    ToolTip.text: heroTitle.text
                                }
                                ArtistNames {
                                    objectName: "homeCurrentArtists"
                                    Layout.fillWidth: true; Layout.minimumWidth: 0
                                    summarizeOverflow: true
                                    remainingTextTemplate: page.t("additional_artists")
                                    artist: page.shell.hasSong ? String(page.shell.song.artist || "") : ""
                                    fallbackText: page.shell.hasSong ? page.t("unknown_artist") : page.t(page.shell.queue.length ? "home_queue_ready" : "home_choose_music")
                                    color: Theme.textSecondary
                                    font: Qt.font({family: Theme.fontFamily, pixelSize: Theme.fontBodySecondary})
                                }
                                Label {
                                    Layout.fillWidth: true
                                    visible: text.length > 0
                                    text: page.currentLyricPreview()
                                    color: Theme.textMuted
                                    font.pixelSize: 11
                                    elide: Text.ElideRight
                                    textFormat: Text.PlainText
                                }
                            }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            Layout.topMargin: 4
                            spacing: 10
                            TextButton {
                                objectName: "homePrimaryButton"
                                text: page.t(page.primaryAction)
                                enabled: page.transport.connected && !page.playbackPending
                                    && (page.shell.hasSong || page.shell.queue.length > 0 || page.controllers.library.loaded)
                                onClicked: page.activatePrimary()
                            }
                            TextButton {
                                objectName: "homeLyricsButton"
                                text: page.t("home_view_lyrics"); subtle: true
                                visible: page.shell.hasSong
                                onClicked: page.shell.openNowPlaying()
                            }
                        }
                    }
                }

                // 2. Top-Right Bento (7 cols): 2x2 Frosted Playlist Cards
                GlassCard {
                    objectName: "homePlaylistsSection"
                    Layout.fillWidth: true
                    Layout.fillHeight: !page.compact
                    Layout.columnSpan: page.compact ? 1 : 7
                    Layout.preferredWidth: 1
                    Layout.minimumWidth: 0
                    implicitHeight: Math.max(220, playlistsCol.implicitHeight + 36)

                    ColumnLayout {
                        id: playlistsCol
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.margins: 18
                        spacing: 12

                        RowLayout {
                            Layout.fillWidth: true
                            Label {
                                Layout.fillWidth: true
                                text: page.t("home_my_playlists")
                                color: Theme.textPrimary
                                font.pixelSize: Theme.fontDialogTitle
                                font.weight: Font.DemiBold
                            }
                            TextButton {
                                visible: page.playlists.length > 4
                                text: page.t("home_all_playlists") + " →"
                                subtle: true
                                subtleBg: "transparent"
                                subtleBorder: "transparent"
                                onClicked: page.shell.navigateTo("queue", Number(page.playlists[0].id))
                            }
                            IconButton {
                                objectName: "homeNewPlaylistButton"
                                kind: "plus"; cornerRadius: Theme.radiusFull
                                fillColor: Theme.glassSurface
                                borderColor: Theme.glassBorder
                                tooltipText: page.t("new_playlist")
                                enabled: page.transport.connected
                                onClicked: page.newPlaylist()
                            }
                        }

                        GridLayout {
                            Layout.fillWidth: true
                            columns: page.width < 560 ? 1 : 2
                            columnSpacing: 10; rowSpacing: 10
                            Repeater {
                                model: page.playlists.slice(0, 4)
                                delegate: Button {
                                    id: card
                                    required property var modelData
                                    Layout.fillWidth: true; Layout.preferredWidth: 1; Layout.minimumWidth: 0
                                    implicitHeight: 72; padding: 10; hoverEnabled: true
                                    objectName: "homePlaylist" + modelData.id
                                    Accessible.name: String(modelData.name)
                                    onClicked: page.shell.navigateTo("queue", Number(modelData.id))
                                    ToolTip.visible: hovered || activeFocus
                                    ToolTip.text: String(modelData.name)
                                    background: Rectangle {
                                        radius: Theme.glassRadiusMd
                                        color: card.hovered ? Theme.glassSurfaceHover : Theme.glassSurface
                                        border.color: card.activeFocus ? Theme.accentPrimary : Theme.glassBorder
                                        border.width: card.activeFocus ? 2 : 1
                                        Behavior on color { ColorAnimation { duration: Theme.reducedMotion ? 0 : Theme.durationFast } }
                                    }
                                    contentItem: RowLayout {
                                        spacing: 12
                                        CoverImage {
                                            Layout.preferredWidth: 52; Layout.preferredHeight: 52
                                            radius: Theme.glassRadiusSm
                                            source: page.playlistCover(card.modelData)
                                            imageObjectName: "homePlaylistCover"
                                        }
                                        ColumnLayout {
                                            Layout.fillWidth: true; Layout.minimumWidth: 0
                                            spacing: 3
                                            Label {
                                                Layout.fillWidth: true
                                                text: String(card.modelData.name)
                                                textFormat: Text.PlainText; color: Theme.textPrimary
                                                font.pixelSize: Theme.fontBody; font.weight: Font.Medium
                                                elide: Text.ElideRight
                                            }
                                            Label {
                                                Layout.fillWidth: true
                                                text: page.translator.countText("tracks", (card.modelData.items || []).length, page.translator.language)
                                                color: Theme.textMuted; font.pixelSize: Theme.fontCaption; elide: Text.ElideRight
                                            }
                                        }
                                        IconButton {
                                            objectName: "homePlayPlaylist" + card.modelData.id
                                            kind: "play"; cornerRadius: Theme.radiusFull
                                            fillColor: card.hovered ? Theme.accentPrimary : Theme.glassSurfaceHover
                                            hoverColor: Theme.accentHover
                                            glyphColor: card.hovered ? Theme.textOnAccent : Theme.textPrimary
                                            hoverGlyphColor: Theme.textOnAccent
                                            tooltipText: page.t("play")
                                            implicitWidth: 32; implicitHeight: 32
                                            enabled: page.transport.connected && (card.modelData.items || []).length > 0
                                            onClicked: page.controllers.playlists.managePlaylist("play", {id: Number(card.modelData.id)})
                                        }
                                    }
                                }
                            }
                        }

                        Label {
                            objectName: "homeEmptyPlaylists"
                            Layout.fillWidth: true
                            visible: page.playlists.length === 0
                            text: page.t(page.transport.connected ? "no_playlists" : "home_offline")
                            color: Theme.textMuted; wrapMode: Text.WordWrap
                        }
                    }
                }

                // 3. Bottom-Left Bento (7 cols): Recent Tracks
                GlassCard {
                    objectName: "homeRecentSection"
                    Layout.fillWidth: true
                    Layout.fillHeight: !page.compact
                    Layout.columnSpan: page.compact ? 1 : 7
                    Layout.preferredWidth: 1
                    Layout.minimumWidth: 0
                    implicitHeight: recentCol.implicitHeight + 36

                    ColumnLayout {
                        id: recentCol
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.margins: 18
                        spacing: 8

                        RowLayout {
                            Layout.fillWidth: true
                            ChoiceField {
                                objectName: "homeRecentPicker"
                                Layout.preferredWidth: 184
                                textRole: "label"; valueRole: "value"
                                model: [{value: "added", label: page.t("home_recent")}, {value: "played", label: page.t("home_recent_played")}]
                                currentIndex: page.recentView === "played" ? 1 : 0
                                onActivated: page.recentView = currentValue
                                Accessible.name: page.t("home_recent_view")
                            }
                            Item { Layout.fillWidth: true }
                            TextButton {
                                objectName: "homeViewAllButton"
                                text: page.t("home_view_all") + " →"; subtle: true
                                subtleBg: "transparent"; subtleBorder: "transparent"
                                onClicked: page.showLibrary()
                            }
                        }

                        Repeater {
                            model: page.recentSongs
                            delegate: TrackRow {
                                required property var modelData
                                required property int index
                                Layout.fillWidth: true; Layout.minimumWidth: 0
                                Layout.preferredHeight: implicitHeight
                                objectName: "homeRecentSong" + modelData.song_id
                                song: modelData; rowIndex: index
                                selected: page.selectedSongId === Number(modelData.song_id)
                                current: Number(page.shell.song.song_id) === Number(modelData.song_id)
                                playing: page.shell.isPlaying
                                available: Boolean(modelData.available)
                                connected: page.transport.connected && !page.playbackPending
                                playObjectName: "homePlaySong" + modelData.song_id
                                menuActions: [
                                    {key: "next", label: page.t("play_next"), enabled: Boolean(modelData.available) && page.transport.connected},
                                    {key: "queue", label: page.t("add_to_queue_end"), enabled: Boolean(modelData.available) && page.transport.connected}
                                ]
                                onActionRequested: action => page.controllers.queue.addSongs([Number(modelData.song_id)], action === "next")
                                onSelectedRequested: modifiers => page.selectedSongId = Number(modelData.song_id)
                                onActivated: page.playRecent(modelData)
                                onPlayClicked: page.playRecent(modelData, true)
                            }
                        }

                        Label {
                            objectName: "homeLibraryState"
                            Layout.fillWidth: true; Layout.topMargin: 12
                            visible: page.recentSongs.length === 0
                            text: page.t(!page.transport.connected ? "home_offline" : page.initialLoading ? "home_loading" : page.initialFailed ? "home_load_failed" : page.songs.length && page.recentView === "played" ? "home_empty_recent_played" : "home_empty_library")
                            color: Theme.textMuted; wrapMode: Text.WordWrap
                        }
                        TextButton {
                            objectName: "homeRetryButton"
                            visible: page.initialFailed && page.transport.connected
                            text: page.t("home_retry"); subtle: true
                            onClicked: page.controllers.library.refreshLibrary()
                        }
                    }
                }

                // 4. Bottom-Right Bento (5 cols): Listening Footprint -> History
                GlassCard {
                    Layout.fillWidth: true
                    Layout.fillHeight: !page.compact
                    Layout.columnSpan: page.compact ? 1 : 5
                    Layout.preferredWidth: 1
                    Layout.minimumWidth: 0
                    implicitHeight: summaryWidget.implicitHeight + 36

                    ListeningSummary {
                        id: summaryWidget
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.margins: 18
                        history: page.controllers.history || null
                        translator: page.translator
                        transport: page.transport
                        onOpenHistory: page.shell.navigate("history")
                    }
                }

                // 5. Navidrome quick card (shown only when at least one Navidrome server is configured)
                GlassCard {
                    objectName: "homeNavidromeCard"
                    visible: page.navidromeConfigured
                    Layout.fillWidth: true
                    Layout.columnSpan: page.compact ? 1 : 12
                    Layout.preferredWidth: 1
                    Layout.minimumWidth: 0
                    implicitHeight: navidromeCol.implicitHeight + 36

                    ColumnLayout {
                        id: navidromeCol
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.margins: 18
                        spacing: 10

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 10
                            Glyph { kind: "navidrome"; size: 18; color: Theme.accentPrimary }
                            Label {
                                text: page.t("navidrome") + (page.navidromeServerName ? " · " + page.navidromeServerName : "")
                                color: Theme.textPrimary
                                font.pixelSize: Theme.fontDialogTitle
                                font.weight: Font.DemiBold
                                textFormat: Text.PlainText
                            }
                            Item { Layout.fillWidth: true }
                            TextButton {
                                objectName: "homeNavidromeRandomButton"
                                text: page.t("navidrome_random_play")
                                subtle: true
                                enabled: page.transport.connected
                                onClicked: if (page.navidrome) page.navidrome.playRandomNow(30)
                            }
                            TextButton {
                                objectName: "homeNavidromeOpenButton"
                                text: page.t("home_view_all") + " →"
                                subtle: true
                                subtleBg: "transparent"
                                subtleBorder: "transparent"
                                onClicked: page.shell.navigate("navidrome")
                            }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 12
                            visible: page.navidromeAlbums.length > 0
                            Repeater {
                                model: page.navidromeAlbums
                                delegate: TextButton {
                                    id: albumTile
                                    required property var modelData
                                    Layout.fillWidth: true
                                    Layout.preferredWidth: 1
                                    Layout.minimumWidth: 0
                                    implicitHeight: 72
                                    subtle: true
                                    cornerRadius: Theme.glassRadiusSm
                                    onClicked: {
                                        if (page.navidrome)
                                            page.navidrome.openAlbum(String(albumTile.modelData.id || ""), String(albumTile.modelData.server_id || ""))
                                        page.shell.navigate("navidrome")
                                    }
                                    contentItem: RowLayout {
                                        spacing: 10
                                        CoverImage {
                                            Layout.preferredWidth: 50
                                            Layout.preferredHeight: 50
                                            hasSong: true
                                            source: String(albumTile.modelData.cover_url || "")
                                        }
                                        ColumnLayout {
                                            Layout.fillWidth: true
                                            Layout.minimumWidth: 0
                                            spacing: 2
                                            Label {
                                                Layout.fillWidth: true
                                                text: String(albumTile.modelData.name || "")
                                                color: Theme.textPrimary
                                                font.weight: Font.DemiBold
                                                elide: Text.ElideRight
                                                textFormat: Text.PlainText
                                            }
                                            Label {
                                                Layout.fillWidth: true
                                                text: String(albumTile.modelData.artist || "")
                                                color: Theme.textMuted
                                                font.pixelSize: Theme.fontCaption
                                                elide: Text.ElideRight
                                                textFormat: Text.PlainText
                                            }
                                        }
                                    }
                                }
                            }
                        }

                        Label {
                            Layout.fillWidth: true
                            visible: page.navidromeAlbums.length === 0
                            text: page.t("navidrome_home_ready_hint")
                            color: Theme.textMuted
                            font.pixelSize: Theme.fontCaption
                        }
                    }
                }
            }
        }
    }
}
