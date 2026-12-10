pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id: root
    required property var navidrome
    required property var translator
    required property var currentSong
    required property bool playing
    required property bool connected
    required property var localPlaylists

    signal backRequested()
    signal addToLocalPlaylistRequested(var songs)
    signal addToServerPlaylistRequested(var songs)
    signal renamePlaylistRequested(string playlistId, string currentName)
    signal deletePlaylistRequested(string playlistId, string currentName)

    property string selectedTrackId: ""
    readonly property string kind: navidrome ? navidrome.detailKind : ""
    readonly property var detail: navidrome ? navidrome.detailData : ({})
    readonly property var tracks: kind === "album" ? (detail.songs || []) : kind === "playlist" ? (detail.entries || []) : []
    readonly property var artistAlbums: kind === "artist" ? (detail.albums || []) : []
    readonly property var downloads: navidrome ? navidrome.downloads : ({})

    function t(key) { return translator.text(key, translator.language) || key }

    function isCurrentTrack(song) {
        const src = currentSong && currentSong.source ? currentSong.source : ({})
        return String(src.provider_id || "") === "navidrome" &&
               String(src.track_id || "") === String(song.track_id || "")
    }

    function trackActions(song, index) {
        const dl = downloads[String(song.track_id || "")] || ({})
        const running = dl.state === "running"
        const actions = [
            {key: "play", label: t("play"), enabled: connected},
            {key: "next", label: t("play_next"), enabled: connected},
            {key: "queue", label: t("add_to_queue_end"), enabled: connected},
            {key: "star", label: t(song.starred ? "navidrome_unstar" : "navidrome_star"), enabled: connected},
            {key: "server_playlist", label: t("navidrome_add_to_server_playlist"), enabled: connected},
            {key: "local_playlist", label: t("add_to_playlist"), enabled: connected && localPlaylists.length > 0},
            running
                ? {key: "cancel_download", label: t("navidrome_cancel_download"), enabled: connected}
                : {key: "download", label: t(dl.state === "finished" ? "navidrome_downloaded" : "extension_download"), enabled: connected && dl.state !== "finished"}
        ]
        if (kind === "playlist")
            actions.push({key: "remove_from_playlist", label: t("navidrome_remove_from_playlist"), enabled: connected})
        return actions
    }

    function handleTrackAction(action, song, index) {
        if (!navidrome) return
        if (action === "play") navidrome.playSongs(tracks, index)
        else if (action === "next") navidrome.enqueueSongs([song], true)
        else if (action === "queue") navidrome.enqueueSongs([song], false)
        else if (action === "star") navidrome.toggleStar("song", String(song.id || ""), !song.starred, String(song.server_id || ""))
        else if (action === "server_playlist") addToServerPlaylistRequested([song])
        else if (action === "local_playlist") addToLocalPlaylistRequested([song])
        else if (action === "download") navidrome.downloadSong(song)
        else if (action === "cancel_download") {
            const dl = downloads[String(song.track_id || "")] || ({})
            if (dl.task) navidrome.cancelDownload(String(dl.task))
        } else if (action === "remove_from_playlist" && kind === "playlist") {
            navidrome.removeSongFromServerPlaylist(String(detail.id || ""), index, String(detail.server_id || ""))
        }
    }

    spacing: 12

    GlassCard {
        Layout.fillWidth: true
        implicitHeight: headerRow.implicitHeight + 28
        radius: Theme.glassRadiusMd

        RowLayout {
            id: headerRow
            anchors.fill: parent
            anchors.margins: 14
            spacing: 14

            IconButton {
                objectName: "navidromeDetailBackButton"
                kind: "return"
                tooltipText: root.t("back")
                onClicked: root.backRequested()
            }

            CoverImage {
                Layout.preferredWidth: 84
                Layout.preferredHeight: 84
                radius: Theme.glassRadiusSm
                hasSong: true
                source: String(root.detail.cover_url || "")
            }

            ColumnLayout {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                spacing: 4

                Label {
                    Layout.fillWidth: true
                    text: String(root.detail.name || "")
                    color: Theme.textPrimary
                    font.pixelSize: Theme.fontDialogTitle
                    font.weight: Font.DemiBold
                    elide: Text.ElideRight
                    textFormat: Text.PlainText
                }
                Label {
                    Layout.fillWidth: true
                    visible: root.kind === "album"
                    text: [root.detail.artist || root.t("unknown_artist"),
                           root.detail.year > 0 ? String(root.detail.year) : "",
                           root.detail.genre || ""].filter(x => x.length > 0).join(" · ")
                    color: Theme.textMuted
                    font.pixelSize: Theme.fontBodySecondary
                    elide: Text.ElideRight
                    textFormat: Text.PlainText
                }
                Label {
                    Layout.fillWidth: true
                    visible: root.kind === "artist"
                    text: root.artistAlbums.length === 1
                        ? root.t("navidrome_album_count_one")
                        : root.t("navidrome_album_count").replace("%1", root.artistAlbums.length)
                    color: Theme.textMuted
                    font.pixelSize: Theme.fontBodySecondary
                }
                Label {
                    Layout.fillWidth: true
                    visible: root.kind === "playlist"
                    text: [root.detail.owner || "", root.translator.countText("tracks", root.tracks.length, root.translator.language)].filter(x => x.length > 0).join(" · ")
                    color: Theme.textMuted
                    font.pixelSize: Theme.fontBodySecondary
                    textFormat: Text.PlainText
                }

                Flow {
                    Layout.fillWidth: true
                    Layout.topMargin: 4
                    spacing: 8

                    TextButton {
                        visible: root.tracks.length > 0
                        objectName: "navidromeDetailPlayAll"
                        text: root.t("play_all")
                        enabled: root.connected
                        onClicked: root.navidrome.playSongs(root.tracks, 0)
                    }
                    TextButton {
                        visible: root.tracks.length > 0
                        text: root.t("add_to_queue_end")
                        subtle: true
                        enabled: root.connected
                        onClicked: root.navidrome.enqueueSongs(root.tracks, false)
                    }
                    TextButton {
                        visible: root.tracks.length > 0 && root.localPlaylists.length > 0
                        text: root.t("add_to_playlist")
                        subtle: true
                        enabled: root.connected
                        onClicked: root.addToLocalPlaylistRequested(root.tracks)
                    }
                    IconButton {
                        visible: root.kind === "album" || root.kind === "artist"
                        kind: root.detail.starred ? "heart_filled" : "heart"
                        tooltipText: root.t(root.detail.starred ? "navidrome_unstar" : "navidrome_star")
                        enabled: root.connected
                        onClicked: root.navidrome.toggleStar(root.kind, String(root.detail.id || ""), !root.detail.starred, String(root.detail.server_id || ""))
                    }
                    TextButton {
                        visible: root.kind === "playlist"
                        text: root.t("navidrome_rename_playlist")
                        subtle: true
                        enabled: root.connected
                        onClicked: root.renamePlaylistRequested(String(root.detail.id || ""), String(root.detail.name || ""))
                    }
                    TextButton {
                        visible: root.kind === "playlist"
                        text: root.t("delete")
                        subtle: true
                        enabled: root.connected
                        onClicked: root.deletePlaylistRequested(String(root.detail.id || ""), String(root.detail.name || ""))
                    }
                }
            }
        }
    }

    GlassCard {
        Layout.fillWidth: true
        Layout.fillHeight: true
        radius: Theme.glassRadiusMd

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 12
            spacing: 8

            NavidromeAlbumGrid {
                Layout.fillWidth: true
                Layout.fillHeight: true
                visible: root.kind === "artist"
                items: root.artistAlbums
                kind: "album"
                translator: root.translator
                connected: root.connected
                onOpened: item => root.navidrome.openAlbum(String(item.id || ""), String(item.server_id || ""))
                onPlayRequested: item => root.navidrome.playAlbum(String(item.id || ""), String(item.server_id || ""))
                onStarToggled: item => root.navidrome.toggleStar("album", String(item.id || ""), !item.starred, String(item.server_id || ""))
            }

            ListView {
                id: trackList
                objectName: "navidromeDetailTrackList"
                Layout.fillWidth: true
                Layout.fillHeight: true
                visible: root.kind === "album" || root.kind === "playlist"
                clip: true
                spacing: Theme.spaceSm
                model: root.tracks
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                delegate: TrackRow {
                    required property var modelData
                    required property int index
                    width: trackList.width - 8
                    objectName: "navidromeDetailTrack_" + index
                    song: modelData
                    rowIndex: index
                    showAlbum: trackList.width >= 860
                    available: true
                    connected: root.connected
                    selected: root.selectedTrackId === String(modelData.track_id || "")
                    current: root.isCurrentTrack(modelData)
                    playing: root.playing
                    menuActions: root.trackActions(modelData, index)
                    onSelectedRequested: root.selectedTrackId = String(modelData.track_id || "")
                    onActivated: root.navidrome.playSongs(root.tracks, index)
                    onPlayClicked: root.navidrome.playSongs(root.tracks, index)
                    onActionRequested: action => root.handleTrackAction(action, modelData, index)
                }

                Label {
                    anchors.centerIn: parent
                    visible: trackList.count === 0
                    text: root.t("navidrome_empty_tracks")
                    color: Theme.textMuted
                }
            }
        }
    }
}
