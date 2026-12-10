pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../components"

Item {
    id: page
    required property var shell
    required property var controllers
    required property var translator
    required property var transport

    readonly property var navidrome: controllers && controllers.navidrome ? controllers.navidrome : null
    readonly property var localPlaylists: controllers && controllers.playlists && controllers.playlists.model ? controllers.playlists.model.items : []
    readonly property bool connected: Boolean(transport && transport.connected)
    readonly property bool configured: Boolean(navidrome && navidrome.configured)
    readonly property string activeTab: navidrome ? navidrome.activeTab : "albums"
    readonly property bool showingDetail: Boolean(navidrome && navidrome.detailKind.length > 0)

    property string selectedTrackId: ""
    property var pendingPlaylistSongs: []
    property string playlistDialogMode: "create"
    property string editingPlaylistId: ""
    property string pendingDeletePlaylistId: ""
    property string pendingDeletePlaylistName: ""

    function t(key) { return translator.text(key, translator.language) || key }

    function focusSearch() {
        if (!navidrome) return
        if (navidrome.detailKind.length > 0) navidrome.closeDetail()
        navidrome.setActiveTab("search")
        pageSearchField.forceActiveFocus()
        pageSearchField.selectAll()
    }

    function openSearch(query) {
        if (!navidrome) return
        navidrome.closeDetail()
        navidrome.setActiveTab("search")
        navidrome.search(query || "")
    }

    function openSettings() {
        if (typeof page.shell.openSettingsCategory === "function")
            page.shell.openSettingsCategory("navidrome")
        else
            page.shell.navigate("settings")
    }

    function isCurrentTrack(song) {
        const cur = page.shell && page.shell.song ? page.shell.song : ({})
        const src = cur.source || ({})
        return String(src.provider_id || "") === "navidrome" &&
               String(src.track_id || "") === String(song.track_id || "")
    }

    function songActions(song, list, index) {
        const downloads = navidrome ? navidrome.downloads : ({})
        const dl = downloads[String(song.track_id || "")] || ({})
        const running = dl.state === "running"
        return [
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
    }

    function handleSongAction(action, song, list, index) {
        if (!navidrome) return
        if (action === "play") navidrome.playSongs(list, index)
        else if (action === "next") navidrome.enqueueSongs([song], true)
        else if (action === "queue") navidrome.enqueueSongs([song], false)
        else if (action === "star") navidrome.toggleStar("song", String(song.id || ""), !song.starred, String(song.server_id || ""))
        else if (action === "server_playlist") {
            pendingPlaylistSongs = [song]
            if (navidrome.playlists.length === 0) navidrome.loadPlaylists()
            serverPlaylistPopup.open()
        } else if (action === "local_playlist") {
            pendingPlaylistSongs = [song]
            localPlaylistPopup.open()
        } else if (action === "download") {
            navidrome.downloadSong(song)
        } else if (action === "cancel_download") {
            const dl = navidrome.downloads[String(song.track_id || "")] || ({})
            if (dl.task) navidrome.cancelDownload(String(dl.task))
        }
    }

    onVisibleChanged: {
        if (visible && navidrome && configured && connected) {
            if (activeTab === "albums" && navidrome.albums.length === 0)
                navidrome.loadAlbums(true)
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 6
        anchors.bottomMargin: 4
        spacing: 12

        RowLayout {
            Layout.fillWidth: true
            spacing: 10

            PageHeading {
                Layout.fillWidth: true
                title: page.t("navidrome")
                subtitle: page.t("navidrome_subtitle")
            }

            ChoiceField {
                id: serverPicker
                objectName: "navidromeServerPicker"
                visible: page.configured
                Layout.preferredWidth: 200
                textRole: "name"
                valueRole: "id"
                model: page.navidrome ? page.navidrome.servers : []
                currentIndex: page.navidrome ? page.navidrome.servers.findIndex(s => s.id === page.navidrome.activeServerId) : -1
                enabled: page.connected
                onActivated: {
                    if (page.navidrome && currentValue)
                        page.navidrome.activateServer(String(currentValue))
                }
            }

            TextButton {
                objectName: "navidromeSyncLocalButton"
                visible: page.configured
                text: page.t("navidrome_sync_from_local")
                subtle: true
                enabled: page.connected
                onClicked: syncLocalPopup.open()
            }

            IconButton {
                visible: page.configured
                objectName: "navidromeRefreshButton"
                kind: "reset"
                tooltipText: page.t("refresh")
                enabled: page.connected && !(page.navidrome && page.navidrome.busy)
                onClicked: if (page.navidrome) page.navidrome.refreshCurrentView()
            }

            TextButton {
                objectName: "navidromeManageServersButton"
                text: page.t("navidrome_manage_servers")
                subtle: true
                onClicked: page.openSettings()
            }
        }

        GlassCard {
            objectName: "navidromeUnconfiguredState"
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: !page.configured
            radius: Theme.glassRadiusLg

            ColumnLayout {
                anchors.centerIn: parent
                width: Math.min(440, parent.width - 40)
                spacing: 14

                EmptyStateCat {
                    Layout.alignment: Qt.AlignHCenter
                    Layout.preferredWidth: 120
                    Layout.preferredHeight: 120
                }
                Label {
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    text: page.t("navidrome_empty_title")
                    color: Theme.textPrimary
                    font.pixelSize: Theme.fontDialogTitle
                    font.weight: Font.DemiBold
                    wrapMode: Text.WordWrap
                }
                Label {
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    text: page.t("navidrome_empty_hint")
                    color: Theme.textMuted
                    wrapMode: Text.WordWrap
                }
                TextButton {
                    objectName: "navidromeAddServerCta"
                    Layout.alignment: Qt.AlignHCenter
                    text: page.t("navidrome_add_server")
                    onClicked: page.openSettings()
                }
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: page.configured
            spacing: 10

            Label {
                objectName: "navidromeErrorBanner"
                Layout.fillWidth: true
                visible: Boolean(page.navidrome && page.navidrome.error.length > 0)
                text: page.navidrome ? page.t(page.navidrome.error) : ""
                color: Theme.statusError
                wrapMode: Text.WordWrap
                textFormat: Text.PlainText
            }

            Label {
                objectName: "navidromeStatusBanner"
                Layout.fillWidth: true
                visible: Boolean(page.navidrome && page.navidrome.statusMessage.length > 0 && page.navidrome.error.length === 0)
                text: page.navidrome ? page.t(page.navidrome.statusMessage) : ""
                color: Theme.textSecondary
                wrapMode: Text.WordWrap
                textFormat: Text.PlainText
            }

            NavidromeSyncBanner {
                objectName: "navidromePageSyncBanner"
                Layout.fillWidth: true
                navidrome: page.navidrome
                translator: page.translator
                connected: page.connected
            }

            RowLayout {
                Layout.fillWidth: true
                visible: !page.showingDetail
                spacing: 8

                Repeater {
                    model: [
                        {id: "albums", label: "albums"},
                        {id: "artists", label: "artists"},
                        {id: "playlists", label: "playlists"},
                        {id: "starred", label: "navidrome_starred"},
                        {id: "random", label: "navidrome_random"},
                        {id: "search", label: "search"}
                    ]
                    delegate: TextButton {
                        required property var modelData
                        objectName: "navidromeTab_" + modelData.id
                        text: page.t(modelData.label)
                        subtle: page.activeTab !== modelData.id
                        onClicked: if (page.navidrome) page.navidrome.setActiveTab(modelData.id)
                    }
                }

                Item { Layout.fillWidth: true }

                ChoiceField {
                    objectName: "navidromeAlbumFilter"
                    visible: page.activeTab === "albums"
                    Layout.preferredWidth: 190
                    textRole: "label"
                    valueRole: "value"
                    model: [
                        {value: "newest", label: page.t("navidrome_albums_newest")},
                        {value: "recent", label: page.t("navidrome_albums_recent")},
                        {value: "frequent", label: page.t("navidrome_albums_frequent")},
                        {value: "random", label: page.t("navidrome_albums_random")},
                        {value: "alphabeticalByName", label: page.t("navidrome_albums_alpha")},
                        {value: "starred", label: page.t("navidrome_albums_starred")}
                    ]
                    currentIndex: page.navidrome ? model.findIndex(o => o.value === page.navidrome.albumListType) : 0
                    onActivated: if (page.navidrome) page.navidrome.setAlbumListType(String(currentValue))
                }

                TextButton {
                    objectName: "navidromeNewPlaylistButton"
                    visible: page.activeTab === "playlists"
                    text: page.t("navidrome_create_playlist")
                    enabled: page.connected
                    onClicked: {
                        page.playlistDialogMode = "create"
                        page.editingPlaylistId = ""
                        playlistNameField.text = ""
                        playlistDialog.open()
                    }
                }

                TextButton {
                    visible: page.activeTab === "random"
                    text: page.t("navidrome_random_refresh")
                    subtle: true
                    enabled: page.connected
                    onClicked: if (page.navidrome) page.navidrome.loadRandomSongs(30)
                }
                TextButton {
                    visible: page.activeTab === "random" && page.navidrome && page.navidrome.randomSongs.length > 0
                    text: page.t("play_all")
                    enabled: page.connected
                    onClicked: if (page.navidrome) page.navidrome.playSongs(page.navidrome.randomSongs, 0)
                }
            }

            NavidromeDetailView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                visible: page.showingDetail
                navidrome: page.navidrome
                translator: page.translator
                currentSong: page.shell ? page.shell.song : ({})
                playing: Boolean(page.shell && page.shell.isPlaying)
                connected: page.connected
                localPlaylists: page.localPlaylists
                onBackRequested: if (page.navidrome) page.navidrome.closeDetail()
                onAddToLocalPlaylistRequested: songs => {
                    page.pendingPlaylistSongs = songs
                    localPlaylistPopup.open()
                }
                onAddToServerPlaylistRequested: songs => {
                    page.pendingPlaylistSongs = songs
                    if (page.navidrome && page.navidrome.playlists.length === 0)
                        page.navidrome.loadPlaylists()
                    serverPlaylistPopup.open()
                }
                onRenamePlaylistRequested: (playlistId, currentName) => {
                    page.playlistDialogMode = "rename"
                    page.editingPlaylistId = playlistId
                    playlistNameField.text = currentName
                    playlistDialog.open()
                }
                onDeletePlaylistRequested: (playlistId, currentName) => {
                    page.pendingDeletePlaylistId = playlistId
                    page.pendingDeletePlaylistName = currentName
                    deletePlaylistConfirm.open()
                }
            }

            GlassCard {
                Layout.fillWidth: true
                Layout.fillHeight: true
                visible: !page.showingDetail
                radius: Theme.glassRadiusMd

                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 12
                    spacing: 10

                    RowLayout {
                        Layout.fillWidth: true
                        visible: page.activeTab === "search"
                        spacing: 8

                        InputField {
                            id: pageSearchField
                            objectName: "navidromeSearchField"
                            Layout.fillWidth: true
                            placeholderText: page.t("navidrome_search_placeholder")
                            text: page.navidrome ? page.navidrome.searchText : ""
                            enabled: page.connected
                            onTextEdited: if (page.navidrome) page.navidrome.setSearchText(text)
                            onAccepted: if (page.navidrome) page.navidrome.search(text)
                        }
                        TextButton {
                            objectName: "navidromeSearchButton"
                            text: page.t("search")
                            enabled: page.connected && pageSearchField.text.trim().length > 0
                            onClicked: if (page.navidrome) page.navidrome.search(pageSearchField.text)
                        }
                    }

                    // 1. Albums tab
                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        visible: page.activeTab === "albums"
                        spacing: 8
                        NavidromeAlbumGrid {
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            items: page.navidrome ? page.navidrome.albums : []
                            kind: "album"
                            translator: page.translator
                            connected: page.connected
                            onOpened: item => page.navidrome.openAlbum(String(item.id || ""), String(item.server_id || ""))
                            onPlayRequested: item => page.navidrome.playAlbum(String(item.id || ""), String(item.server_id || ""))
                            onStarToggled: item => page.navidrome.toggleStar("album", String(item.id || ""), !item.starred, String(item.server_id || ""))
                        }
                        TextButton {
                            Layout.alignment: Qt.AlignHCenter
                            visible: Boolean(page.navidrome && page.navidrome.albumsHasMore)
                            text: page.t("navidrome_load_more")
                            subtle: true
                            enabled: page.connected && !(page.navidrome && page.navidrome.busy)
                            onClicked: page.navidrome.loadAlbums(false)
                        }
                    }

                    // 2. Artists tab
                    NavidromeAlbumGrid {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        visible: page.activeTab === "artists"
                        items: page.navidrome ? page.navidrome.artists : []
                        kind: "artist"
                        translator: page.translator
                        connected: page.connected
                        onOpened: item => page.navidrome.openArtist(String(item.id || ""), String(item.server_id || ""))
                        onStarToggled: item => page.navidrome.toggleStar("artist", String(item.id || ""), !item.starred, String(item.server_id || ""))
                    }

                    // 3. Server Playlists tab
                    ListView {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        visible: page.activeTab === "playlists"
                        clip: true
                        spacing: 6
                        model: page.navidrome ? page.navidrome.playlists : []
                        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                        delegate: Rectangle {
                            id: plRow
                            required property var modelData
                            required property int index
                            width: ListView.view.width
                            height: 60
                            radius: Theme.glassRadiusSm
                            color: plHover.hovered ? Theme.glassSurfaceHover : Theme.glassSurface
                            border.color: Theme.glassBorder
                            HoverHandler { id: plHover }
                            MouseArea {
                                anchors.fill: parent
                                onClicked: page.navidrome.openPlaylist(String(plRow.modelData.id || ""), String(plRow.modelData.server_id || ""))
                            }
                            RowLayout {
                                anchors.fill: parent
                                anchors.margins: 10
                                spacing: 10
                                CoverImage {
                                    Layout.preferredWidth: 40
                                    Layout.preferredHeight: 40
                                    hasSong: true
                                    source: String(plRow.modelData.cover_url || "")
                                }
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2
                                    Label {
                                        Layout.fillWidth: true
                                        text: String(plRow.modelData.name || "")
                                        color: Theme.textPrimary
                                        font.weight: Font.DemiBold
                                        elide: Text.ElideRight
                                        textFormat: Text.PlainText
                                    }
                                    Label {
                                        Layout.fillWidth: true
                                        text: page.translator.countText("tracks", Number(plRow.modelData.song_count || 0), page.translator.language)
                                        color: Theme.textMuted
                                        font.pixelSize: Theme.fontCaption
                                    }
                                }
                                IconButton {
                                    kind: "edit"
                                    tooltipText: page.t("navidrome_rename_playlist")
                                    enabled: page.connected
                                    onClicked: {
                                        page.playlistDialogMode = "rename"
                                        page.editingPlaylistId = String(plRow.modelData.id || "")
                                        playlistNameField.text = String(plRow.modelData.name || "")
                                        playlistDialog.open()
                                    }
                                }
                                IconButton {
                                    kind: "trash"
                                    tooltipText: page.t("delete")
                                    enabled: page.connected
                                    onClicked: {
                                        page.pendingDeletePlaylistId = String(plRow.modelData.id || "")
                                        page.pendingDeletePlaylistName = String(plRow.modelData.name || "")
                                        deletePlaylistConfirm.open()
                                    }
                                }
                            }
                        }
                    }

                    // 4. Starred tab
                    Flickable {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        visible: page.activeTab === "starred"
                        clip: true
                        contentWidth: width
                        contentHeight: starredCol.implicitHeight + 12
                        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                        ColumnLayout {
                            id: starredCol
                            width: parent.width
                            spacing: 12

                            Label {
                                visible: Boolean(page.navidrome && page.navidrome.starredAlbums.length > 0)
                                text: page.t("albums")
                                color: Theme.textPrimary
                                font.weight: Font.DemiBold
                            }
                            Flow {
                                Layout.fillWidth: true
                                spacing: 10
                                visible: Boolean(page.navidrome && page.navidrome.starredAlbums.length > 0)
                                Repeater {
                                    model: page.navidrome ? page.navidrome.starredAlbums : []
                                    delegate: TextButton {
                                        required property var modelData
                                        subtle: true
                                        text: String(modelData.name || "") + " — " + String(modelData.artist || "")
                                        onClicked: page.navidrome.openAlbum(String(modelData.id || ""), String(modelData.server_id || ""))
                                    }
                                }
                            }
                            Label {
                                visible: Boolean(page.navidrome && page.navidrome.starredArtists.length > 0)
                                text: page.t("artists")
                                color: Theme.textPrimary
                                font.weight: Font.DemiBold
                            }
                            Flow {
                                Layout.fillWidth: true
                                spacing: 10
                                visible: Boolean(page.navidrome && page.navidrome.starredArtists.length > 0)
                                Repeater {
                                    model: page.navidrome ? page.navidrome.starredArtists : []
                                    delegate: TextButton {
                                        required property var modelData
                                        subtle: true
                                        text: String(modelData.name || "")
                                        onClicked: page.navidrome.openArtist(String(modelData.id || ""), String(modelData.server_id || ""))
                                    }
                                }
                            }
                            RowLayout {
                                Layout.fillWidth: true
                                visible: Boolean(page.navidrome && page.navidrome.starredSongs.length > 0)
                                Label { Layout.fillWidth: true; text: page.t("tracks_label"); color: Theme.textPrimary; font.weight: Font.DemiBold }
                                TextButton {
                                    text: page.t("play_all")
                                    subtle: true
                                    enabled: page.connected
                                    onClicked: page.navidrome.playSongs(page.navidrome.starredSongs, 0)
                                }
                            }
                            Repeater {
                                model: page.navidrome ? page.navidrome.starredSongs : []
                                delegate: TrackRow {
                                    required property var modelData
                                    required property int index
                                    Layout.fillWidth: true
                                    song: modelData
                                    rowIndex: index
                                    available: true
                                    connected: page.connected
                                    selected: page.selectedTrackId === String(modelData.track_id || "")
                                    current: page.isCurrentTrack(modelData)
                                    playing: Boolean(page.shell && page.shell.isPlaying)
                                    menuActions: page.songActions(modelData, page.navidrome.starredSongs, index)
                                    onSelectedRequested: page.selectedTrackId = String(modelData.track_id || "")
                                    onActivated: page.navidrome.playSongs(page.navidrome.starredSongs, index)
                                    onPlayClicked: page.navidrome.playSongs(page.navidrome.starredSongs, index)
                                    onActionRequested: action => page.handleSongAction(action, modelData, page.navidrome.starredSongs, index)
                                }
                            }
                            Label {
                                Layout.fillWidth: true
                                visible: Boolean(page.navidrome && page.navidrome.starredSongs.length === 0 && page.navidrome.starredAlbums.length === 0 && page.navidrome.starredArtists.length === 0)
                                text: page.t("navidrome_empty_starred")
                                color: Theme.textMuted
                            }
                        }
                    }

                    // 5. Random songs tab
                    ListView {
                        id: randomList
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        visible: page.activeTab === "random"
                        clip: true
                        spacing: Theme.spaceSm
                        model: page.navidrome ? page.navidrome.randomSongs : []
                        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                        delegate: TrackRow {
                            required property var modelData
                            required property int index
                            width: randomList.width - 8
                            song: modelData
                            rowIndex: index
                            showAlbum: randomList.width >= 860
                            available: true
                            connected: page.connected
                            selected: page.selectedTrackId === String(modelData.track_id || "")
                            current: page.isCurrentTrack(modelData)
                            playing: Boolean(page.shell && page.shell.isPlaying)
                            menuActions: page.songActions(modelData, page.navidrome.randomSongs, index)
                            onSelectedRequested: page.selectedTrackId = String(modelData.track_id || "")
                            onActivated: page.navidrome.playSongs(page.navidrome.randomSongs, index)
                            onPlayClicked: page.navidrome.playSongs(page.navidrome.randomSongs, index)
                            onActionRequested: action => page.handleSongAction(action, modelData, page.navidrome.randomSongs, index)
                        }
                    }

                    // 6. Search tab
                    Flickable {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        visible: page.activeTab === "search"
                        clip: true
                        contentWidth: width
                        contentHeight: searchCol.implicitHeight + 12
                        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                        ColumnLayout {
                            id: searchCol
                            width: parent.width
                            spacing: 10

                            Label {
                                visible: Boolean(page.navidrome && page.navidrome.searchAlbums.length > 0)
                                text: page.t("albums")
                                color: Theme.textPrimary
                                font.weight: Font.DemiBold
                            }
                            Flow {
                                Layout.fillWidth: true
                                spacing: 8
                                visible: Boolean(page.navidrome && page.navidrome.searchAlbums.length > 0)
                                Repeater {
                                    model: page.navidrome ? page.navidrome.searchAlbums : []
                                    delegate: TextButton {
                                        required property var modelData
                                        subtle: true
                                        text: String(modelData.name || "") + " — " + String(modelData.artist || "")
                                        onClicked: page.navidrome.openAlbum(String(modelData.id || ""), String(modelData.server_id || ""))
                                    }
                                }
                            }
                            Label {
                                visible: Boolean(page.navidrome && page.navidrome.searchArtists.length > 0)
                                text: page.t("artists")
                                color: Theme.textPrimary
                                font.weight: Font.DemiBold
                            }
                            Flow {
                                Layout.fillWidth: true
                                spacing: 8
                                visible: Boolean(page.navidrome && page.navidrome.searchArtists.length > 0)
                                Repeater {
                                    model: page.navidrome ? page.navidrome.searchArtists : []
                                    delegate: TextButton {
                                        required property var modelData
                                        subtle: true
                                        text: String(modelData.name || "")
                                        onClicked: page.navidrome.openArtist(String(modelData.id || ""), String(modelData.server_id || ""))
                                    }
                                }
                            }
                            Label {
                                visible: Boolean(page.navidrome && page.navidrome.searchSongs.length > 0)
                                text: page.t("tracks_label")
                                color: Theme.textPrimary
                                font.weight: Font.DemiBold
                            }
                            Repeater {
                                model: page.navidrome ? page.navidrome.searchSongs : []
                                delegate: TrackRow {
                                    required property var modelData
                                    required property int index
                                    Layout.fillWidth: true
                                    song: modelData
                                    rowIndex: index
                                    available: true
                                    connected: page.connected
                                    selected: page.selectedTrackId === String(modelData.track_id || "")
                                    current: page.isCurrentTrack(modelData)
                                    playing: Boolean(page.shell && page.shell.isPlaying)
                                    menuActions: page.songActions(modelData, page.navidrome.searchSongs, index)
                                    onSelectedRequested: page.selectedTrackId = String(modelData.track_id || "")
                                    onActivated: page.navidrome.playSongs(page.navidrome.searchSongs, index)
                                    onPlayClicked: page.navidrome.playSongs(page.navidrome.searchSongs, index)
                                    onActionRequested: action => page.handleSongAction(action, modelData, page.navidrome.searchSongs, index)
                                }
                            }
                            Label {
                                Layout.fillWidth: true
                                visible: Boolean(page.navidrome && page.navidrome.searchSongs.length === 0 && page.navidrome.searchAlbums.length === 0 && page.navidrome.searchArtists.length === 0)
                                text: page.t(pageSearchField.text.trim().length > 0 ? "navidrome_search_empty" : "navidrome_search_prompt")
                                color: Theme.textMuted
                            }
                        }
                    }
                }
            }
        }
    }

    Popup {
        id: playlistDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(360, parent ? parent.width - 40 : 360)
        modal: true
        focus: true
        padding: 18
        background: Rectangle { objectName: "shortcutBlocker"; color: Theme.glassIsland; radius: Theme.glassRadiusLg; border.color: Theme.glassBorder }
        ColumnLayout {
            width: parent.width
            spacing: 12
            Label {
                text: page.t(page.playlistDialogMode === "rename" ? "navidrome_rename_playlist" : "navidrome_create_playlist")
                color: Theme.textPrimary
                font.pixelSize: Theme.fontDialogTitle
                font.weight: Font.DemiBold
            }
            InputField {
                id: playlistNameField
                Layout.fillWidth: true
                placeholderText: page.t("playlist_name_placeholder")
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                spacing: 8
                TextButton { text: page.t("cancel"); subtle: true; onClicked: playlistDialog.close() }
                TextButton {
                    text: page.t("save")
                    enabled: playlistNameField.text.trim().length > 0
                    onClicked: {
                        if (page.navidrome) {
                            if (page.playlistDialogMode === "rename")
                                page.navidrome.renamePlaylist(page.editingPlaylistId, playlistNameField.text.trim())
                            else
                                page.navidrome.createPlaylist(playlistNameField.text.trim())
                        }
                        playlistDialog.close()
                    }
                }
            }
        }
    }

    Popup {
        id: serverPlaylistPopup
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 320
        height: Math.min(360, parent ? parent.height - 40 : 360)
        modal: true
        focus: true
        padding: 16
        background: Rectangle { objectName: "shortcutBlocker"; color: Theme.glassIsland; radius: Theme.glassRadiusLg; border.color: Theme.glassBorder }
        ColumnLayout {
            anchors.fill: parent
            spacing: 8
            Label { text: page.t("navidrome_add_to_server_playlist"); color: Theme.textPrimary; font.pixelSize: Theme.fontDialogTitle }
            ListView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                spacing: 6
                model: page.navidrome ? page.navidrome.playlists : []
                delegate: TextButton {
                    required property var modelData
                    width: ListView.view.width
                    subtle: true
                    text: String(modelData.name || "")
                    onClicked: {
                        if (page.navidrome && page.pendingPlaylistSongs.length > 0) {
                            const ids = page.pendingPlaylistSongs.map(s => String(s.id || ""))
                            page.navidrome.addSongsToServerPlaylist(String(modelData.id || ""), ids, String(modelData.server_id || ""))
                        }
                        serverPlaylistPopup.close()
                    }
                }
            }
        }
    }

    Popup {
        id: localPlaylistPopup
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 320
        height: Math.min(360, parent ? parent.height - 40 : 360)
        modal: true
        focus: true
        padding: 16
        background: Rectangle { objectName: "shortcutBlocker"; color: Theme.glassIsland; radius: Theme.glassRadiusLg; border.color: Theme.glassBorder }
        ColumnLayout {
            anchors.fill: parent
            spacing: 8
            Label { text: page.t("add_to_playlist"); color: Theme.textPrimary; font.pixelSize: Theme.fontDialogTitle }
            ListView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                spacing: 6
                model: page.localPlaylists
                delegate: TextButton {
                    required property var modelData
                    width: ListView.view.width
                    subtle: true
                    text: String(modelData.name || "")
                    onClicked: {
                        if (page.navidrome && page.pendingPlaylistSongs.length > 0)
                            page.navidrome.addSongsToLocalPlaylist(Number(modelData.id || 0), page.pendingPlaylistSongs)
                        localPlaylistPopup.close()
                    }
                }
            }
        }
    }

    ConfirmationDialog {
        id: deletePlaylistConfirm
        title: page.t("navidrome_delete_playlist_title")
        message: page.t("navidrome_delete_playlist_confirm").replace("%1", page.pendingDeletePlaylistName)
        confirmText: page.t("delete")
        onConfirmed: {
            if (page.navidrome && page.pendingDeletePlaylistId.length > 0)
                page.navidrome.deleteServerPlaylist(page.pendingDeletePlaylistId)
            page.pendingDeletePlaylistId = ""
            page.pendingDeletePlaylistName = ""
        }
    }

    Popup {
        id: syncLocalPopup
        objectName: "navidromeSyncLocalPopup"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(480, parent ? parent.width - 40 : 480)
        height: Math.min(580, parent ? parent.height - 40 : 580)
        modal: true
        focus: true
        padding: 18
        background: Rectangle { objectName: "shortcutBlocker"; color: Theme.glassIsland; radius: Theme.glassRadiusLg; border.color: Theme.glassBorder }

        readonly property bool uploadConfigured: Boolean(page.navidrome && page.navidrome.activeServerUploadConfigured)
        readonly property bool syncRunning: Boolean(page.navidrome && page.navidrome.syncRunning)

        ColumnLayout {
            anchors.fill: parent
            spacing: 10

            RowLayout {
                Layout.fillWidth: true
                Label {
                    Layout.fillWidth: true
                    text: page.t("navidrome_sync_from_local")
                    color: Theme.textPrimary
                    font.pixelSize: Theme.fontDialogTitle
                    font.weight: Font.DemiBold
                }
                IconButton {
                    kind: "close"
                    tooltipText: page.t("close")
                    onClicked: syncLocalPopup.close()
                }
            }

            Rectangle {
                Layout.fillWidth: true
                implicitHeight: uploadWarnRow.implicitHeight + 16
                radius: Theme.glassRadiusSm
                color: Theme.glassSurface
                border.color: syncLocalPopup.uploadConfigured ? Theme.glassBorder : Theme.statusWarning
                RowLayout {
                    id: uploadWarnRow
                    anchors.fill: parent
                    anchors.margins: 8
                    spacing: 8
                    Label {
                        Layout.fillWidth: true
                        text: page.t(syncLocalPopup.uploadConfigured ? "navidrome_sync_upload_ready" : "navidrome_sync_upload_missing_hint")
                        color: syncLocalPopup.uploadConfigured ? Theme.textSecondary : Theme.statusWarning
                        font.pixelSize: Theme.fontCaption
                        wrapMode: Text.WordWrap
                    }
                    TextButton {
                        visible: !syncLocalPopup.uploadConfigured
                        text: page.t("settings")
                        subtle: true
                        onClicked: {
                            syncLocalPopup.close()
                            page.openSettings()
                        }
                    }
                }
            }

            ToggleSwitch {
                id: syncUploadMissingSwitch
                Layout.fillWidth: true
                text: page.t("navidrome_sync_upload_missing")
                checked: syncLocalPopup.uploadConfigured
                enabled: syncLocalPopup.uploadConfigured && !syncLocalPopup.syncRunning
            }

            ToggleSwitch {
                id: syncTriggerScanSwitch
                Layout.fillWidth: true
                text: page.t("navidrome_sync_trigger_scan")
                checked: true
                enabled: !syncLocalPopup.syncRunning
            }

            ToggleSwitch {
                id: syncIncrementalSwitch
                objectName: "navidromeSyncIncrementalSwitch"
                Layout.fillWidth: true
                text: page.t("navidrome_sync_incremental")
                checked: true
                enabled: syncLocalPopup.uploadConfigured && !syncLocalPopup.syncRunning
            }

            Flow {
                Layout.fillWidth: true
                Layout.preferredHeight: childrenRect.height
                spacing: Theme.spaceSm
                TextButton {
                    objectName: "navidromeSyncAllSongsButton"
                    text: page.t("navidrome_sync_all_songs")
                    enabled: page.connected && !syncLocalPopup.syncRunning && syncLocalPopup.uploadConfigured
                    onClicked: {
                        if (page.navidrome)
                            page.navidrome.syncAllLocalSongs(syncTriggerScanSwitch.checked, syncIncrementalSwitch.checked)
                        syncLocalPopup.close()
                    }
                }
                TextButton {
                    objectName: "navidromeSyncAllPlaylistsButton"
                    text: page.t("navidrome_sync_all_playlists")
                    subtle: true
                    enabled: page.connected && !syncLocalPopup.syncRunning && page.localPlaylists.length > 0
                    onClicked: {
                        if (page.navidrome)
                            page.navidrome.syncAllPlaylists(syncUploadMissingSwitch.checked && syncLocalPopup.uploadConfigured, syncTriggerScanSwitch.checked, syncIncrementalSwitch.checked)
                        syncLocalPopup.close()
                    }
                }
                TextButton {
                    objectName: "navidromeTriggerScanButton"
                    text: page.t("navidrome_scan_now")
                    subtle: true
                    enabled: page.connected && !syncLocalPopup.syncRunning
                    onClicked: {
                        if (page.navidrome)
                            page.navidrome.startScan()
                        syncLocalPopup.close()
                    }
                }
            }

            Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.glassBorder }

            Label {
                text: page.t("navidrome_sync_choose_playlist")
                color: Theme.textSecondary
                font.pixelSize: Theme.fontCaption
            }

            ListView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                spacing: 6
                model: page.localPlaylists
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                delegate: Rectangle {
                    id: localPlRow
                    required property var modelData
                    width: ListView.view.width
                    height: 46
                    radius: Theme.glassRadiusSm
                    color: Theme.glassSurface
                    border.color: Theme.glassBorder
                    RowLayout {
                        anchors.fill: parent
                        anchors.margins: 8
                        spacing: 8
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 1
                            Label {
                                Layout.fillWidth: true
                                text: String(localPlRow.modelData.name || "")
                                color: Theme.textPrimary
                                elide: Text.ElideRight
                                textFormat: Text.PlainText
                            }
                            Label {
                                Layout.fillWidth: true
                                text: page.translator.countText("tracks", (localPlRow.modelData.items || []).length, page.translator.language)
                                color: Theme.textMuted
                                font.pixelSize: Theme.fontCaption
                            }
                        }
                        TextButton {
                            objectName: "navidromeSyncPlaylist_" + String(localPlRow.modelData.id || "")
                            text: page.t("navidrome_sync_action")
                            subtle: true
                            enabled: page.connected && !syncLocalPopup.syncRunning
                            onClicked: {
                                if (page.navidrome) {
                                    page.navidrome.syncPlaylists([Number(localPlRow.modelData.id || 0)],
                                        syncUploadMissingSwitch.checked && syncLocalPopup.uploadConfigured,
                                        syncTriggerScanSwitch.checked,
                                        syncIncrementalSwitch.checked)
                                }
                                syncLocalPopup.close()
                            }
                        }
                    }
                }
                Label {
                    anchors.centerIn: parent
                    visible: page.localPlaylists.length === 0
                    text: page.t("no_playlists")
                    color: Theme.textMuted
                }
            }
        }
    }
}
