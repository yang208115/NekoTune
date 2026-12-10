import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import "../dialogs" as Dialogs

// Presentation state complements controller-owned filtering/selection.
// Rows identify songs by song_id; current playback is a separate marker.
// Confirmation snapshots selected IDs so refreshes cannot change its target.
// API file cleanup is sent explicitly from the checkbox choice.
// Cleanup leftovers remain visible after an otherwise successful deletion.
// Busy/error state belongs to the particular dialog operation.
Item {
    id: root
    required property var controller
    property var storage: null
    property var navidrome: null
    property bool externalSearch: false
    property var exportingIds: []
    signal searchInNavidromeRequested(string query)
    FolderDialog {
        id: exportFolder
        title: i18n.text("storage_export", i18n.language)
        onAccepted: if (root.storage) root.storage.exportSongs(root.exportingIds, selectedFolder.toString())
    }
    readonly property var selectedTagIds: controller.selectedTagIds
    property var playlists: []
    property var addingSong: ({})
    readonly property var selectedSongIds: controller.selectedSongIds
    property var deletingSongIds: []
    property bool deletePending: false
    property string deleteError: ""
    property string cleanupWarning: ""
    property bool cleanManagedFiles: true
    property int skippedCount: 0

    signal importRequested()
    signal playRequested(var tagIds, int songId)
    signal editRequested(var song)
    signal playlistRequested(string action, var params)
    signal deleteRequested(var songIds, bool cleanFiles)

    readonly property var filteredSongs: controller.filteredSongs.items
    readonly property bool showingAlbums: controller.albumView && !controller.selectedAlbumId
    readonly property bool hasFilters: Boolean(controller.searchText.trim()) || selectedTagIds.length > 0
        || controller.playFilter !== "all" || controller.importSource !== "" || controller.selectedAlbumId !== ""
    readonly property var sourceOptions: {
        const sources = controller.importSources.slice()
        if (controller.importSource && sources.indexOf(controller.importSource) === -1)
            sources.push(controller.importSource)
        return [{value: "", label: i18n.text("library_all_sources", i18n.language)}].concat(
            sources.map(source => ({value: source, label: source === "local"
                ? i18n.text("library_local_source", i18n.language) : source})))
    }
    readonly property int playableCount: filteredSongs.filter(song => Boolean(song.available)).length
    readonly property bool allFilteredSelected: filteredSongs.length > 0
        && filteredSongs.every(song => selectedSongIds.indexOf(Number(song.song_id)) !== -1)

    function toggleSelection(songId) {
        controller.toggleSelection(songId)
    }

    function toggleSelectAll() {
        controller.toggleSelectAll()
    }

    // Copy selection when opening the confirmation rather than reading it later.
    // Library updates can otherwise change which songs a confirmation removes.
    // Each new confirmation starts with the UI's managed-cleanup default.
    // The backend still validates every ID and enforces its transaction rules.
    function openDelete() {
        if (selectedSongIds.length === 0 || deletePending) return
        deletingSongIds = selectedSongIds.slice()
        cleanManagedFiles = true
        deleteError = ""
        cleanupWarning = ""
        deletePopup.open()
    }
    function confirmDelete() {
        if (deletingSongIds.length === 0 || deletePending) return
        deleteError = ""
        deletePending = true
        deleteRequested(deletingSongIds, cleanManagedFiles)
    }

    // The library transaction has already committed when this callback arrives.
    // Residual file cleanup errors are warnings, not grounds to restore selection.
    // Close the dialog and keep the warning available on the page.
    // This differs from deleteFailed, which leaves retry context intact.
    function deleteSucceeded(errors) {
        deletePending = false
        cleanupWarning = errors && errors.length ? i18n.text("cleanup_partial_warning", i18n.language)
            + "\n" + errors.join("\n") : ""
        controller.clearSelection()
        deletingSongIds = []
        deletePopup.close()
    }

    function deleteFailed(message) {
        deletePending = false
        deleteError = message
    }

    function addToPlaylist(song) {
        addingSong = song
        operationError = ""
        addPopup.open()
    }

    function addSongToPlaylist(playlistId) {
        if (addPending) return
        addPending = true
        operationError = ""
        playlistRequested("add", {id: Number(playlistId), song_id: Number(addingSong.song_id)})
    }

    function requestPlay(songId) {
        skippedCount = 0
        playRequested(selectedTagIds, songId)
    }

    property bool connected: true
    property var currentSong: ({})
    property bool playing: false
    property real currentDuration: 0
    property string operationError: ""
    property bool addPending: false
    signal queueAddRequested(string path)
    signal queueSongsRequested(var songIds, bool next)
    signal togglePlayPauseRequested()
    signal newTagRequested()
    signal editTagRequested(var tag)
    function focusSearch() { search.forceActiveFocus(); search.selectAll() }
    function songActions(song) {
        const isLocal = !song.source || song.source.kind === "local"
        const actions = [
            {key: "play", label: i18n.text("play", i18n.language), enabled: Boolean(song.available) && root.connected},
            {key: "next", label: i18n.text("play_next", i18n.language), enabled: Boolean(song.available) && root.connected},
            {key: "queue", label: i18n.text("add_to_queue_end", i18n.language), enabled: Boolean(song.available) && root.connected},
            {key: "playlist", label: i18n.text("add_to_playlist", i18n.language), enabled: Boolean(song.available) && root.connected}
        ]
        if (root.navidrome && root.navidrome.configured) {
            actions.push({
                key: "sync_navidrome",
                label: i18n.text("navidrome_sync_to_remote", i18n.language),
                enabled: Boolean(song.available) && isLocal && root.connected && !root.navidrome.syncRunning
            })
        }
        actions.push({key: "edit", label: i18n.text("edit_info", i18n.language), enabled: root.connected})
        actions.push({key: "delete", label: i18n.text("delete", i18n.language), destructive: true, enabled: root.connected && !root.deletePending})
        return actions
    }
    function songAction(action, song) {
        if (action === "play") requestPlay(Number(song.song_id))
        else if (action === "queue" || action === "next") queueSongsRequested([Number(song.song_id)], action === "next")
        else if (action === "playlist") addToPlaylist(song)
        else if (action === "sync_navidrome") {
            if (root.navidrome) root.navidrome.syncSongs([Number(song.song_id)], true)
        }
        else if (action === "edit") editRequested(song)
        else if (action === "delete") {
            controller.selectRow(Number(song.song_id))
            openDelete()
        }
    }
    function playlistSucceeded() { addPending = false; addPopup.close() }
    function playlistFailed(message) { addPending = false; operationError = message }

    ColumnLayout {
        anchors.fill: parent
        spacing: Theme.spaceLg
        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.spaceLg
            PageHeading {
                Layout.fillWidth: true; Layout.minimumWidth: 0
                title: root.controller.selectedAlbumId ? root.controller.selectedAlbum.title || i18n.text("library_unknown_album", i18n.language) : i18n.text("local_music", i18n.language)
                subtitle: i18n.countText("tracks", root.filteredSongs.length, i18n.language)
            }
            TextButton { objectName: "libraryAlbumsBack"; visible: Boolean(root.controller.selectedAlbumId); text: i18n.text("library_all_albums", i18n.language); subtle: true; onClicked: root.controller.closeAlbum() }
            TextButton { objectName: "playFilteredButton"; text: i18n.text("play_all", i18n.language); enabled: root.playableCount > 0 && root.connected; onClicked: root.requestPlay(0) }
            TextButton { text: i18n.text("import_music", i18n.language); subtle: true; enabled: root.connected; onClicked: root.importRequested() }
        }
        RowLayout {
            Layout.fillWidth: true; spacing: 4
            TextButton {
                objectName: "librarySongsTab"
                text: i18n.text("library_songs_view", i18n.language)
                subtle: root.controller.albumView
                onClicked: root.controller.albumView = false
                Accessible.selected: !root.controller.albumView
            }
            TextButton {
                objectName: "libraryAlbumsTab"
                text: i18n.text("library_albums_view", i18n.language)
                subtle: !root.controller.albumView
                onClicked: root.controller.albumView = true
                Accessible.selected: root.controller.albumView
            }
            Item { Layout.fillWidth: true }
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.spaceSm
            TextButton {
                objectName: "libraryExportSelected"
                text: i18n.text("storage_export", i18n.language)
                subtle: true
                visible: root.storage !== null
                enabled: root.connected && root.selectedSongIds.length > 0 && root.storage && !root.storage.busy
                onClicked: { root.exportingIds = root.selectedSongIds.slice(); exportFolder.open() }
            }
            TextButton {
                objectName: "librarySyncNavidromeSelected"
                text: i18n.text("navidrome_sync_to_remote", i18n.language)
                subtle: true
                visible: Boolean(root.navidrome && root.navidrome.configured)
                enabled: root.connected && root.selectedSongIds.length > 0 && root.navidrome && !root.navidrome.syncRunning
                onClicked: if (root.navidrome) root.navidrome.syncSongs(root.selectedSongIds.slice(), true)
            }
            InputField {
                id: search
                objectName: "librarySearchField"
                visible: !root.externalSearch
                Layout.fillWidth: true
                Layout.maximumWidth: 360
                placeholderText: i18n.text("local_search_hint", i18n.language)
                text: root.controller.searchText
                onTextEdited: root.controller.searchText = text
                Accessible.name: placeholderText
            }
            TextButton {
                id: tagButton
                text: i18n.text("tags", i18n.language) + (root.selectedTagIds.length ? " (" + root.selectedTagIds.length + ")" : "")
                subtle: true
                onClicked: { const point = tagButton.mapToItem(Overlay.overlay, 0, height); tagPopup.x = Math.min(point.x, Overlay.overlay.width - tagPopup.width - 12); tagPopup.y = point.y + 8; tagPopup.open() }
            }
            TextButton {
                objectName: "libraryResetFiltersButton"
                text: i18n.text("library_reset_view", i18n.language)
                subtle: true
                visible: root.hasFilters || root.controller.sortOrder !== "added_asc"
                onClicked: root.controller.resetFilters()
            }
            Item { Layout.fillWidth: true }
            TextButton { objectName: "librarySelectAllButton"; text: i18n.text(root.allFilteredSelected ? "deselect_all" : "select_all_filtered", i18n.language); subtle: true; enabled: !root.showingAlbums && root.filteredSongs.length > 0 && !root.deletePending; onClicked: root.toggleSelectAll() }
            IconButton {
                objectName: "libraryBatchEditButton"
                kind: "edit"
                tooltipText: i18n.text("batch_metadata_title", i18n.language).replace("%1", root.selectedSongIds.length)
                enabled: root.selectedSongIds.length > 0 && root.connected && !root.deletePending
                onClicked: batchEditor.openForSongs(root.selectedSongIds)
            }
            IconButton {
                objectName: "libraryDeleteSelectedButton"
                kind: "trash"
                enabled: root.selectedSongIds.length > 0 && !root.deletePending && root.connected
                tooltipText: i18n.text("delete_selected", i18n.language).replace("%1", root.selectedSongIds.length)
                onClicked: root.openDelete()
            }
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.spaceMd
            ChoiceField {
                id: sortPicker
                objectName: "librarySortPicker"
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                Layout.minimumWidth: 150
                prefix: i18n.text("library_sort", i18n.language)
                textRole: "label"
                valueRole: "value"
                model: ["added_asc", "added_desc", "title", "artist", "album", "duration_asc", "duration_desc", "most_played", "least_played", "track", "recently_played"]
                    .map(value => ({value: value, label: i18n.text("library_sort_" + value, i18n.language)}))
                currentIndex: model.findIndex(option => option.value === root.controller.sortOrder)
                onActivated: root.controller.sortOrder = currentValue
                Accessible.name: i18n.text("library_sort", i18n.language)
            }
            ChoiceField {
                objectName: "libraryPlayFilterPicker"
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                Layout.minimumWidth: 150
                prefix: i18n.text("library_play_filter", i18n.language)
                textRole: "label"
                valueRole: "value"
                model: ["all", "played", "never_played", "last_7_days", "last_30_days"]
                    .map(value => ({value: value, label: i18n.text("library_play_" + value, i18n.language)}))
                currentIndex: model.findIndex(option => option.value === root.controller.playFilter)
                onActivated: root.controller.playFilter = currentValue
                Accessible.name: i18n.text("library_play_filter", i18n.language)
            }
            ChoiceField {
                objectName: "librarySourcePicker"
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                Layout.minimumWidth: 150
                prefix: i18n.text("song_import_source", i18n.language)
                textRole: "label"
                valueRole: "value"
                model: root.sourceOptions
                currentIndex: root.sourceOptions.findIndex(option => option.value === root.controller.importSource)
                onActivated: root.controller.importSource = currentValue
                Accessible.name: i18n.text("song_import_source", i18n.language)
                ToolTip.visible: hovered
                ToolTip.text: currentText
            }
        }
        RowLayout {
            Layout.fillWidth: true
            visible: root.selectedTagIds.length > 0 || root.selectedSongIds.length > 0
            Label {
                Layout.fillWidth: true
                text: root.selectedTagIds.length ? root.controller.tags.items.filter(tag => root.selectedTagIds.indexOf(Number(tag.id)) !== -1).map(tag => tag.name).join(" + ") : ""
                color: Theme.textSecondary; font.pixelSize: Theme.fontCaption; elide: Text.ElideRight; textFormat: Text.PlainText
            }
            Label { text: root.selectedSongIds.length ? i18n.text("selected_count", i18n.language).replace("%1", root.selectedSongIds.length) : ""; color: Theme.accentPrimary; font.pixelSize: Theme.fontCaption }
        }
        Label { Layout.fillWidth: true; visible: root.skippedCount > 0; text: i18n.text("unavailable_skipped", i18n.language).replace("%1", root.skippedCount); color: Theme.statusWarning; wrapMode: Text.WordWrap }
        Label {
            objectName: "libraryCleanupWarning"
            Layout.fillWidth: true
            visible: root.cleanupWarning.length > 0
            text: root.cleanupWarning
            textFormat: Text.PlainText
            color: Theme.statusWarning
            wrapMode: Text.WrapAnywhere
        }
        NavidromeSyncBanner {
            Layout.fillWidth: true
            navidrome: root.navidrome
            translator: i18n
            connected: root.connected
        }
        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.glassBorder }
        GlassCard {
            Layout.fillWidth: true
            Layout.fillHeight: true
            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 12
                spacing: 8
                LibraryAlbums {
                    Layout.fillWidth: true; Layout.fillHeight: true
                    visible: root.showingAlbums
                    controller: root.controller
                    translator: i18n
                    connected: root.connected
                    onQueueRequested: (songIds, next) => root.queueSongsRequested(songIds, next)
                }
                RowLayout {
                    Layout.fillWidth: true; Layout.leftMargin: 12; Layout.rightMargin: 12
                    visible: !root.showingAlbums
                    spacing: Theme.spaceMd
                    Item { Layout.preferredWidth: 28 }
                    Label { Layout.preferredWidth: 32; text: "#"; color: Theme.textMuted; font.pixelSize: Theme.fontCaption; horizontalAlignment: Text.AlignHCenter }
                    Item { Layout.preferredWidth: Math.max(36, Theme.songThumbnailSize) }
                    Label { Layout.fillWidth: true; Layout.preferredWidth: 3; Layout.minimumWidth: 0; text: i18n.text("desktop_track_title", i18n.language); color: Theme.textMuted; font.pixelSize: Theme.fontCaption }
                    Label { Layout.fillWidth: true; Layout.preferredWidth: 2; Layout.minimumWidth: 0; visible: songList.width >= 900; text: i18n.text("desktop_artist", i18n.language); color: Theme.textMuted; font.pixelSize: Theme.fontCaption }
                    Label { Layout.fillWidth: true; Layout.preferredWidth: 2; Layout.minimumWidth: 0; visible: songList.width >= 900; text: i18n.text("album", i18n.language); color: Theme.textMuted; font.pixelSize: Theme.fontCaption }
                    Label { Layout.preferredWidth: 80; text: i18n.text("desktop_play_count", i18n.language); color: Theme.textMuted; font.pixelSize: Theme.fontCaption; horizontalAlignment: Text.AlignRight }
                    Label { Layout.preferredWidth: 44; text: i18n.text("duration", i18n.language); color: Theme.textMuted; font.pixelSize: Theme.fontCaption; horizontalAlignment: Text.AlignRight }
                    Item { Layout.preferredWidth: 32 }
                }
                ListView {
                    id: songList
                    objectName: "librarySongList"
                    visible: !root.showingAlbums
                    Layout.fillWidth: true; Layout.fillHeight: true; clip: true; spacing: Theme.spaceSm
                    header: Item { height: 4 }
                    footer: Item { height: 4 }
                    leftMargin: 4
                    rightMargin: 4
                    model: root.controller.filteredSongs
                    ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                    delegate: TrackRow {
                        required property var modelData
                        required property int index
                        objectName: "libraryRow" + modelData.song_id
                        width: songList.width - 8
                        song: current && root.currentDuration > 0 ? Object.assign({}, modelData, {duration: root.currentDuration}) : modelData
                        rowIndex: index
                        available: Boolean(modelData.available); connected: root.connected
                        selected: root.selectedSongIds.indexOf(Number(modelData.song_id)) !== -1
                        current: Number(root.currentSong.song_id || 0) === Number(modelData.song_id)
                        playing: root.playing; showCheckbox: true
                        showPlayCount: true
                        showAlbum: songList.width >= 900
                        selectionActive: root.selectedSongIds.length > 0
                        playObjectName: "playLibrarySongButton" + modelData.song_id
                        checkboxObjectName: "librarySelectSong" + modelData.song_id
                        menuActions: root.songActions(modelData)
                        onSelectedRequested: modifiers => root.controller.selectRow(Number(modelData.song_id), Boolean(modifiers & Qt.ControlModifier), Boolean(modifiers & Qt.ShiftModifier))
                        onCheckboxRequested: root.toggleSelection(Number(modelData.song_id))
                        onActivated: root.requestPlay(Number(modelData.song_id))
                        onPlayClicked: current ? root.togglePlayPauseRequested() : root.requestPlay(Number(modelData.song_id))
                        onActionRequested: action => root.songAction(action, modelData)
                    }
                    Column {
                        anchors.centerIn: parent; visible: songList.count === 0; spacing: Theme.spaceLg
                        EmptyStateCat {
                            anchors.horizontalCenter: parent.horizontalCenter
                            visible: !root.hasFilters
                            width: 120; height: 120
                        }
                        Label { objectName: "libraryEmptyMessage"; anchors.horizontalCenter: parent.horizontalCenter; text: i18n.text(root.hasFilters ? "library_no_filter_matches" : "empty_library", i18n.language); color: Theme.textMuted }
                        TextButton { objectName: "libraryEmptyResetButton"; anchors.horizontalCenter: parent.horizontalCenter; visible: root.hasFilters; text: i18n.text("library_reset_view", i18n.language); subtle: true; onClicked: root.controller.resetFilters() }
                        TextButton { anchors.horizontalCenter: parent.horizontalCenter; visible: !root.hasFilters; text: i18n.text("import_music", i18n.language); enabled: root.connected; onClicked: root.importRequested() }
                    }
                }
                GlassCard {
                    objectName: "libraryNavidromeSearchBanner"
                    Layout.fillWidth: true
                    visible: Boolean(root.navidrome && root.navidrome.configured && root.controller.searchText.trim().length > 0)
                    implicitHeight: navBridgeRow.implicitHeight + 16
                    radius: Theme.glassRadiusSm
                    RowLayout {
                        id: navBridgeRow
                        anchors.fill: parent
                        anchors.margins: 8
                        spacing: 10
                        Glyph { kind: "navidrome"; size: 16; color: Theme.accentPrimary }
                        Label {
                            Layout.fillWidth: true
                            text: i18n.text("library_search_in_navidrome", i18n.language).replace("%1", root.controller.searchText.trim())
                            color: Theme.textSecondary
                            elide: Text.ElideRight
                            textFormat: Text.PlainText
                        }
                        TextButton {
                            objectName: "librarySearchNavidromeButton"
                            text: i18n.text("navidrome_open_search")
                            subtle: true
                            enabled: root.connected
                            onClicked: root.searchInNavidromeRequested(root.controller.searchText.trim())
                        }
                    }
                }
            }
        }
    }
    Dialogs.BatchMetadataEditor { id: batchEditor; controller: root.controller; translator: i18n }
    Popup {
        id: tagPopup
        parent: Overlay.overlay
        width: 320; height: Math.min(400, parent.height - 100)
        focus: true; padding: 16
        background: Rectangle { objectName: "shortcutBlocker"; color: Theme.glassIsland; radius: Theme.glassRadiusMd; border.color: Theme.glassBorder }
        ColumnLayout {
            anchors.fill: parent; spacing: 10
            Label { text: i18n.text("tag_filter_all", i18n.language); color: Theme.textMuted; font.pixelSize: Theme.fontCaption }
            TextButton { Layout.fillWidth: true; text: i18n.text("all_songs", i18n.language); subtle: true; onClicked: root.controller.selectedTagIds = [] }
            ListView {
                Layout.fillWidth: true; Layout.fillHeight: true; clip: true
                model: root.controller.tags
                ScrollBar.vertical: ScrollBar {}
                delegate: RowLayout {
                    required property var modelData
                    width: ListView.view.width
                    TextButton { Layout.fillWidth: true; text: modelData.name; subtle: root.selectedTagIds.indexOf(Number(modelData.id)) === -1; onClicked: root.controller.toggleTag(Number(modelData.id)) }
                    IconButton { kind: "edit"; tooltipText: i18n.text("rename_tag", i18n.language); enabled: root.connected; onClicked: { tagPopup.close(); root.editTagRequested(modelData) } }
                }
            }
            TextButton { Layout.fillWidth: true; text: i18n.text("new_tag", i18n.language); subtle: true; enabled: root.connected; onClicked: { tagPopup.close(); root.newTagRequested() } }
        }
    }

    Popup {
        id: deletePopup
        objectName: "libraryDeletePopup"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(430, parent.width - 40)
        height: Math.min(parent.height - 40, 330 + (root.deleteError ? 64 : 0))
        modal: true
        focus: true
        closePolicy: Popup.NoAutoClose
        padding: 18
        background: Rectangle { objectName: "shortcutBlocker"; color: Theme.glassIsland; radius: Theme.glassRadiusLg; border.color: Theme.glassBorder }
        ColumnLayout {
            anchors.fill: parent
            spacing: 10
            Label {
                text: i18n.text("delete_selected_title", i18n.language)
                    .replace("%1", root.deletingSongIds.length)
                color: Theme.textPrimary
                font.pixelSize: Theme.fontDialogTitle
                font.weight: Font.DemiBold
            }
            Label {
                Layout.fillWidth: true
                text: i18n.text("delete_selected_hint", i18n.language)
                color: Theme.textMuted
                wrapMode: Text.WordWrap
            }
            CheckBox {
                id: cleanupChoice
                objectName: "libraryCleanFilesCheckBox"
                Layout.fillWidth: true
                text: i18n.text("clean_managed_files", i18n.language)
                checked: root.cleanManagedFiles
                enabled: !root.deletePending
                onToggled: root.cleanManagedFiles = checked
                palette.windowText: Theme.textPrimary
                indicator: Rectangle {
                    width: 18; height: 18; radius: 4
                    x: cleanupChoice.leftPadding
                    y: (cleanupChoice.height - height) / 2
                    color: cleanupChoice.checked ? Theme.accentPrimary : Theme.bgSurface
                    border.color: Theme.borderControl
                    Rectangle { anchors.centerIn: parent; width: 8; height: 8; radius: 2; color: Theme.textOnAccent; visible: cleanupChoice.checked }
                }
            }
            Label {
                Layout.fillWidth: true
                visible: root.cleanManagedFiles
                text: i18n.text("clean_managed_files_hint", i18n.language)
                color: Theme.statusWarning
                wrapMode: Text.WordWrap
            }
            Label {
                Layout.fillWidth: true
                visible: root.deleteError.length > 0
                text: root.deleteError
                color: Theme.statusError
                wrapMode: Text.WordWrap
            }
            Item { Layout.fillHeight: true }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                TextButton {
                    text: i18n.text("cancel", i18n.language)
                    subtle: true
                    enabled: !root.deletePending
                    onClicked: deletePopup.close()
                }
                TextButton {
                    objectName: "libraryConfirmDeleteButton"
                    text: i18n.text("confirm_delete", i18n.language)
                    enabled: !root.deletePending && root.deletingSongIds.length > 0
                    onClicked: root.confirmDelete()
                }
            }
        }
    }

    Popup {
        id: addPopup
        closePolicy: root.addPending ? Popup.NoAutoClose : Popup.CloseOnEscape | Popup.CloseOnPressOutside
        objectName: "libraryPlaylistPopup"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 330
        height: Math.min(380, parent.height - 40)
        modal: true
        focus: true
        padding: 16
        background: Rectangle { objectName: "shortcutBlocker"; color: Theme.glassIsland; radius: Theme.glassRadiusLg; border.color: Theme.glassBorder }
        ColumnLayout {
            anchors.fill: parent
            spacing: Theme.spaceSm
            Label {
                text: i18n.text("add_to_playlist", i18n.language)
                color: Theme.textPrimary
                font.pixelSize: Theme.fontDialogTitle
            }
            ListView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                model: root.playlists
                clip: true
                delegate: TextButton {
                    required property var modelData
                    objectName: "libraryDestination" + modelData.id
                    width: ListView.view.width
                    text: modelData.name
                    subtle: true
                    enabled: !root.addPending && root.connected
                    onClicked: root.addSongToPlaylist(modelData.id)
                }
                Label {
                    anchors.centerIn: parent
                    visible: root.playlists.length === 0
                    text: i18n.text("no_playlists", i18n.language)
                    color: Theme.textMuted
                    wrapMode: Text.WordWrap
                }
            }
            Label { Layout.fillWidth: true; visible: root.operationError.length > 0; text: root.operationError; color: Theme.statusError; wrapMode: Text.WordWrap; textFormat: Text.PlainText }
            TextButton {
                Layout.alignment: Qt.AlignRight
                text: i18n.text("cancel", i18n.language)
                subtle: true
                enabled: !root.addPending
                onClicked: addPopup.close()
            }
        }
    }
}
