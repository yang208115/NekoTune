import QtQuick
import QtQuick.Controls
import QtTest
import "../../frontend/qt-qml/qml/pages" as Pages
import "../../frontend/qt-qml/qml/components" as Components

Rectangle {
    id: scene
    width: 1180
    height: 760
    color: "#0E0D14"

    QtObject { id: songModel; property var items: [] }
    QtObject { id: filteredModel; property var items: [] }
    QtObject { id: tagModel; property var items: [] }
    QtObject { id: playlistModel; property var items: [{id: 1, name: "Local Mix", items: []}] }
    QtObject { id: fakeTransport; property bool connected: true }

    QtObject {
        id: fakeLibrary
        property var songs: songModel
        property var filteredSongs: filteredModel
        property var tags: tagModel
        property bool loading: false
        property bool loaded: true
        property string searchText: ""
        property var selectedTagIds: []
        property var selectedSongIds: []
        property bool albumView: false
        property string selectedAlbumId: ""
        property string sortBy: "id"
        property string sortOrder: "asc"
        property string playFilter: "all"
        property string importSource: ""
        property var importSources: ["local"]
        property var albums: []
        signal libraryPlaybackSkipped(int count)
        signal libraryDeletionFinished(var errors)
        signal batchMetadataSaved(var ids)
        signal requestSucceeded(string method)
        signal requestFailed(string method, string message)
        function refreshLibrary() {}
        function playLibrary(tags, song) {}
        function playSongs(ids, start) {}
        function resetFilters() { searchText = "" }
    }

    QtObject {
        id: fakeNavidrome
        property var servers: []
        property string activeServerId: ""
        readonly property bool configured: servers.length > 0
        property string activeTab: "albums"
        property string albumListType: "newest"
        property string searchText: ""
        property var albums: []
        property bool albumsHasMore: false
        property var artists: []
        property var playlists: []
        property var starredSongs: []
        property var starredAlbums: []
        property var starredArtists: []
        property var randomSongs: []
        property var searchSongs: []
        property var searchAlbums: []
        property var searchArtists: []
        property var homeAlbums: []
        property string detailKind: ""
        property var detailData: ({})
        property var downloads: ({})
        property bool busy: false
        property bool saving: false
        property bool testing: false
        property bool testingUpload: false
        property bool uploadTestConnected: false
        property string uploadTestMessage: ""
        property bool scanning: false
        property int scanCount: 0
        property var syncStatus: ({state: "idle"})
        property bool syncRunning: syncStatus.state === "running"
        property bool syncDismissed: false
        readonly property bool activeServerUploadConfigured: {
            const s = servers.find(item => item.id === activeServerId)
            return Boolean(s && s.upload && s.upload.configured)
        }
        property bool testConnected: false
        property string error: ""
        property string statusMessage: ""

        property var lastSaved: null
        property var lastUploadTested: null
        property var lastOpenedAlbum: ""
        property int randomPlayCalls: 0
        property string lastSearchQuery: ""
        property var lastStarCall: null
        property var lastSyncCall: null
        property int scanStartCalls: 0
        property int syncCancelCalls: 0

        function refreshServers() {}
        function clearFeedback() { error = ""; statusMessage = ""; uploadTestConnected = false; uploadTestMessage = "" }
        function saveServer(data) { lastSaved = data }
        function removeServer(id) {}
        function activateServer(id) { activeServerId = id }
        function testServer(data) {}
        function testUpload(data) { lastUploadTested = data }
        function startScan(srv) { scanStartCalls++ }
        function syncSongs(ids, scan, incremental) { lastSyncCall = {kind: "songs", ids: ids, scan: scan, incremental: incremental} }
        function syncAllLocalSongs(scan, incremental) { lastSyncCall = {kind: "all_songs", scan: scan, incremental: incremental} }
        function syncPlaylists(ids, uploadMissing, scan, incremental) { lastSyncCall = {kind: "playlists", ids: ids, uploadMissing: uploadMissing, scan: scan, incremental: incremental} }
        function syncAllPlaylists(uploadMissing, scan, incremental) { lastSyncCall = {kind: "all_playlists", uploadMissing: uploadMissing, scan: scan, incremental: incremental} }
        function cancelSync() { syncCancelCalls++ }
        function dismissSyncBanner() { syncDismissed = true }
        function setActiveTab(tab) { activeTab = tab }
        function setAlbumListType(t) { albumListType = t }
        function setSearchText(t) { searchText = t }
        function loadAlbums(reset) {}
        function openAlbum(id, srv) { lastOpenedAlbum = id; detailKind = "album"; detailData = {id: id, server_id: srv, name: "Starlight", artist: "Neko", songs: [{id: "s1", server_id: srv, track_id: srv + ":s1", title: "Moon", artist: "Neko", duration_ms: 120000, starred: false}]} }
        function loadArtists() {}
        function openArtist(id, srv) {}
        function loadPlaylists() {}
        function openPlaylist(id, srv) {}
        function loadStarred() {}
        function loadRandomSongs(sz) {}
        function search(q) { lastSearchQuery = q; searchText = q }
        function refreshHome() {}
        function refreshCurrentView() {}
        function closeDetail() { detailKind = ""; detailData = ({}) }
        function toggleStar(kind, id, starred, srv) { lastStarCall = {kind: kind, id: id, starred: starred, srv: srv} }
        function createPlaylist(name, ids) {}
        function renamePlaylist(id, name, srv) {}
        function addSongsToServerPlaylist(id, ids, srv) {}
        function removeSongFromServerPlaylist(id, idx, srv) {}
        function deleteServerPlaylist(id, srv) {}
        function playSongs(songs, startIndex) {}
        function playAlbum(id, srv) {}
        function playRandomNow(sz) { randomPlayCalls++ }
        function enqueueSongs(songs, playNext) {}
        function addSongsToLocalPlaylist(pid, songs) {}
        function downloadSong(song) {}
        function cancelDownload(task) {}
    }

    QtObject {
        id: fakePlaylists
        property var model: playlistModel
        function managePlaylist(action, params) {}
    }
    QtObject {
        id: fakePlayback
        function togglePlayPause() {}
        function play() {}
    }
    QtObject {
        id: fakeQueue
        function addPath(p) {}
        function addSongs(ids, next) {}
    }

    QtObject {
        id: fakeControllers
        property var library: fakeLibrary
        property var playlists: fakePlaylists
        property var playback: fakePlayback
        property var queue: fakeQueue
        property var navidrome: fakeNavidrome
    }

    QtObject {
        id: fakeShell
        property var theme: Components.Theme
        property int width: 1360
        property var song: ({})
        property var queue: []
        property string playbackState: "stopped"
        readonly property bool hasSong: false
        readonly property bool isPlaying: false
        property string viewMode: "navidrome"
        property int currentPlaylist: 0
        property bool nowPlayingOpen: false
        property string settingsCategory: ""
        function navigate(id) { viewMode = id }
        function navigateTo(id, pid) { viewMode = id }
        function openSettingsCategory(cat) { settingsCategory = cat; viewMode = "settings" }
        function openNavidromeSearch(q) { viewMode = "navidrome"; fakeNavidrome.setActiveTab("search"); fakeNavidrome.search(q) }
        function queuePage() { return null }
    }

    Component {
        id: navPageComp
        Pages.NavidromePage {
            width: scene.width; height: scene.height
            shell: fakeShell; controllers: fakeControllers; translator: testTranslator; transport: fakeTransport
        }
    }

    Component {
        id: settingsComp
        Components.NavidromeSettingsPanel {
            width: 600
            navidrome: fakeNavidrome; translator: testTranslator; connected: true
        }
    }

    Component {
        id: homeComp
        Pages.HomePage {
            width: scene.width; height: scene.height
            shell: fakeShell; controllers: fakeControllers; translator: testTranslator; transport: fakeTransport
        }
    }

    Component {
        id: libraryPanelComp
        Components.LibraryPanel {
            width: scene.width; height: scene.height
            controller: fakeLibrary; navidrome: fakeNavidrome; connected: true
            playlists: playlistModel.items
        }
    }

    TestCase {
        id: tests
        name: "Navidrome"
        when: windowShown

        function findByObjectName(root, name) {
            if (!root) return null
            if (root.objectName === name) return root
            const kids = root.children || []
            for (let i = 0; i < kids.length; ++i) {
                const found = findByObjectName(kids[i], name)
                if (found) return found
            }
            const res = root.resources || []
            for (let i = 0; i < res.length; ++i) {
                const found = findByObjectName(res[i], name)
                if (found) return found
            }
            if (root.contentItem) {
                const found = findByObjectName(root.contentItem, name)
                if (found) return found
            }
            return null
        }

        function init() {
            fakeNavidrome.servers = []
            fakeNavidrome.activeServerId = ""
            fakeNavidrome.activeTab = "albums"
            fakeNavidrome.albums = []
            fakeNavidrome.homeAlbums = []
            fakeNavidrome.detailKind = ""
            fakeNavidrome.detailData = ({})
            fakeNavidrome.lastSaved = null
            fakeNavidrome.lastUploadTested = null
            fakeNavidrome.lastOpenedAlbum = ""
            fakeNavidrome.randomPlayCalls = 0
            fakeNavidrome.lastSearchQuery = ""
            fakeNavidrome.lastStarCall = null
            fakeNavidrome.lastSyncCall = null
            fakeNavidrome.scanStartCalls = 0
            fakeNavidrome.syncCancelCalls = 0
            fakeNavidrome.syncStatus = ({state: "idle"})
            fakeNavidrome.syncDismissed = false
            fakeLibrary.searchText = ""
            fakeShell.settingsCategory = ""
        }

        function test_unconfiguredOnboardingAndSettingsCta() {
            const page = createTemporaryObject(navPageComp, scene)
            verify(page !== null)
            const emptyState = findByObjectName(page, "navidromeUnconfiguredState")
            verify(emptyState && emptyState.visible)
            const cta = findByObjectName(page, "navidromeAddServerCta")
            verify(cta !== null)
            cta.clicked()
            compare(fakeShell.settingsCategory, "navidrome")
        }

        function test_configuredBrowseDetailAndSearch() {
            fakeNavidrome.servers = [{id: "s1", name: "Home NAS", base_url: "https://nas.example.com", username: "alice", active: true}]
            fakeNavidrome.activeServerId = "s1"
            fakeNavidrome.albums = [{id: "a1", server_id: "s1", name: "Starlight", artist: "Neko", song_count: 1, starred: false, cover_url: ""}]
            const page = createTemporaryObject(navPageComp, scene)
            verify(page !== null)

            const emptyState = findByObjectName(page, "navidromeUnconfiguredState")
            verify(!emptyState.visible)

            let card = null
            tryVerify(() => {
                card = findByObjectName(page, "navidromeGridCard_album_0")
                return card !== null
            })
            card.clicked()
            compare(fakeNavidrome.lastOpenedAlbum, "a1")
            compare(fakeNavidrome.detailKind, "album")

            const backBtn = findByObjectName(page, "navidromeDetailBackButton")
            verify(backBtn !== null)
            backBtn.clicked()
            compare(fakeNavidrome.detailKind, "")

            page.openSearch("Moonlight")
            compare(fakeNavidrome.activeTab, "search")
            compare(fakeNavidrome.lastSearchQuery, "Moonlight")
        }

        function test_settingsWriteOnlyPasswordClearedOnSubmit() {
            const panel = createTemporaryObject(settingsComp, scene)
            verify(panel !== null)
            const urlField = findByObjectName(panel, "navidromeUrlField")
            const userField = findByObjectName(panel, "navidromeUserField")
            const pwField = findByObjectName(panel, "navidromePasswordField")
            const saveBtn = findByObjectName(panel, "navidromeSaveButton")
            verify(urlField && userField && pwField && saveBtn)

            urlField.text = "https://music.example.com"
            userField.text = "alice"
            pwField.text = "secret-pw"
            verify(saveBtn.enabled)
            saveBtn.clicked()

            compare(pwField.text, "")
            verify(fakeNavidrome.lastSaved !== null)
            compare(fakeNavidrome.lastSaved.password, "secret-pw")
        }

        function test_homeCardAndLibrarySearchBridge() {
            const home = createTemporaryObject(homeComp, scene)
            verify(home !== null)
            const card = findByObjectName(home, "homeNavidromeCard")
            verify(card !== null)
            verify(!card.visible)

            fakeNavidrome.servers = [{id: "s1", name: "Home NAS", base_url: "https://nas.example.com", username: "alice", active: true}]
            fakeNavidrome.activeServerId = "s1"
            fakeNavidrome.homeAlbums = [{id: "a1", server_id: "s1", name: "Starlight", artist: "Neko", cover_url: ""}]
            verify(card.visible)

            const rndBtn = findByObjectName(home, "homeNavidromeRandomButton")
            verify(rndBtn !== null)
            rndBtn.clicked()
            compare(fakeNavidrome.randomPlayCalls, 1)

            const lib = createTemporaryObject(libraryPanelComp, scene)
            verify(lib !== null)
            const banner = findByObjectName(lib, "libraryNavidromeSearchBanner")
            verify(banner !== null && !banner.visible)

            fakeLibrary.searchText = "Starlight"
            verify(banner.visible)
            const spy = createTemporaryQmlObject('import QtTest; SignalSpy { }', tests)
            spy.target = lib
            spy.signalName = "searchInNavidromeRequested"
            const goBtn = findByObjectName(lib, "librarySearchNavidromeButton")
            verify(goBtn !== null)
            goBtn.clicked()
            compare(spy.count, 1)
            compare(spy.signalArguments[0][0], "Starlight")
        }

        function test_settingsUploadChannelConfig() {
            const panel = createTemporaryObject(settingsComp, scene)
            verify(panel !== null)
            panel.uploadMode = "ssh"
            const hostField = findByObjectName(panel, "navidromeUploadHostField")
            const portField = findByObjectName(panel, "navidromeUploadPortField")
            const pathField = findByObjectName(panel, "navidromeUploadRemotePathField")
            const testUploadBtn = findByObjectName(panel, "navidromeTestUploadButton")
            verify(hostField && portField && pathField && testUploadBtn)

            hostField.text = "main-vps"
            portField.text = "4691"
            pathField.text = "/data/music"
            verify(testUploadBtn.enabled)
            testUploadBtn.clicked()

            verify(fakeNavidrome.lastUploadTested !== null)
            compare(fakeNavidrome.lastUploadTested.upload.mode, "ssh")
            compare(fakeNavidrome.lastUploadTested.upload.host, "main-vps")
            compare(fakeNavidrome.lastUploadTested.upload.port, 4691)
            compare(fakeNavidrome.lastUploadTested.upload.remote_path, "/data/music")
        }

        function test_settingsAutoLoadsActiveServerForEditing() {
            fakeNavidrome.servers = [{
                id: "s1",
                name: "VPS",
                base_url: "https://8.138.213.8:9554",
                username: "alice",
                active: true,
                scrobble_enabled: true
            }]
            fakeNavidrome.activeServerId = "s1"

            const panel = createTemporaryObject(settingsComp, scene)
            verify(panel !== null)
            compare(panel.editingId, "s1")

            panel.uploadMode = "ssh"
            const hostField = findByObjectName(panel, "navidromeUploadHostField")
            const pathField = findByObjectName(panel, "navidromeUploadRemotePathField")
            const saveBtn = findByObjectName(panel, "navidromeSaveButton")
            verify(hostField && pathField && saveBtn)

            hostField.text = "main-vps"
            pathField.text = "/data/music"
            verify(saveBtn.enabled)
            saveBtn.clicked()

            verify(fakeNavidrome.lastSaved !== null)
            compare(fakeNavidrome.lastSaved.id, "s1")
            compare(fakeNavidrome.lastSaved.upload.mode, "ssh")
            compare(fakeNavidrome.lastSaved.upload.host, "main-vps")
            compare(fakeNavidrome.lastSaved.upload.remote_path, "/data/music")
        }

        function test_syncLocalDialogAndBanner() {
            fakeNavidrome.servers = [{
                id: "s1", name: "VPS", base_url: "https://8.138.213.8:9554", username: "alice", active: true,
                upload: {mode: "ssh", host: "main-vps", remote_path: "/data/music", configured: true}
            }]
            fakeNavidrome.activeServerId = "s1"

            const page = createTemporaryObject(navPageComp, scene)
            verify(page !== null)

            const syncBtn = findByObjectName(page, "navidromeSyncLocalButton")
            verify(syncBtn && syncBtn.visible)
            syncBtn.clicked()

            const popup = findByObjectName(page, "navidromeSyncLocalPopup")
            verify(popup !== null)
            tryVerify(() => popup.visible)

            const incSwitch = findByObjectName(popup, "navidromeSyncIncrementalSwitch")
            verify(incSwitch !== null)
            verify(incSwitch.checked)

            const syncAllBtn = findByObjectName(popup, "navidromeSyncAllSongsButton")
            verify(syncAllBtn && syncAllBtn.enabled)
            syncAllBtn.clicked()
            verify(fakeNavidrome.lastSyncCall !== null)
            compare(fakeNavidrome.lastSyncCall.kind, "all_songs")
            compare(fakeNavidrome.lastSyncCall.incremental, true)

            syncBtn.clicked()
            tryVerify(() => popup.visible)
            incSwitch.checked = false
            syncAllBtn.clicked()
            compare(fakeNavidrome.lastSyncCall.incremental, false)

            fakeNavidrome.syncStatus = {
                task: "t1", state: "running", phase: "uploading", completed: 1, total: 3, current_item: "Sunset"
            }
            const banner = findByObjectName(page, "navidromePageSyncBanner")
            verify(banner && banner.visible)
            const cancelBtn = findByObjectName(banner, "navidromeSyncCancelButton")
            verify(cancelBtn && cancelBtn.visible)
            cancelBtn.clicked()
            compare(fakeNavidrome.syncCancelCalls, 1)

            fakeNavidrome.syncStatus = {
                task: "t1", state: "finished", uploaded: 2, matched: 1, playlists_synced: 1, skipped: 0, scan_count: 10
            }
            const dismissBtn = findByObjectName(banner, "navidromeSyncDismissButton")
            verify(dismissBtn && dismissBtn.visible)
            dismissBtn.clicked()
            verify(!banner.visible)
        }
    }
}
