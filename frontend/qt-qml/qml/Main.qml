pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import NekoTune 1.0
import "components"
import "dialogs"
import "shell"
import "shell/PageRegistry.js" as PageRegistry

// The shell coordinates navigation and persistent application controllers.
// Browsing, now-playing and the queue drawer have separate state.
// Opening playback detail must not erase the previously browsed collection.
// Pages are registered in PageRegistry and remain controller consumers.
// Dialogs emit feature actions rather than touching storage or playback.
// Import destination is chosen before the file picker opens.
// Keyboard shortcuts follow active text editing and popup ownership.
ApplicationWindow {
    id: root
    width: 1360
    height: 860
    minimumWidth: 1000
    minimumHeight: 640
    visible: false
    property bool appearanceStartupPending: true
    Component.onCompleted: {
        const hotReloading = root.hotReloader && root.hotReloader.reloading
        if (hotReloading)
            return
        if (root.themeController)
            root.themeController.presentWindow(root)
        else {
            appearanceStartupPending = false
            visible = true
        }
    }
    title: "NekoTune"
    color: Theme.transparentWindow ? "transparent" : Theme.bgCanvas
    font.family: Theme.fontFamily
    font.pixelSize: Theme.fontBody
    palette.window: Theme.bgRaised
    palette.windowText: Theme.textPrimary
    palette.base: Theme.bgSurface
    palette.text: Theme.textPrimary
    palette.button: Theme.bgSurface
    palette.buttonText: Theme.textPrimary
    palette.highlight: Theme.accentPrimary
    palette.highlightedText: Theme.textOnAccent
    palette.toolTipBase: Theme.bgRaised
    palette.toolTipText: Theme.textPrimary
    property var desktop: typeof desktopIntegration !== "undefined" ? desktopIntegration : null
    property var windowModes: typeof playbackWindows !== "undefined" ? playbackWindows : null
    property var wallpaper: typeof wallpaperManager !== "undefined" ? wallpaperManager : null
    readonly property var hotReloader: typeof qmlHotReloader !== "undefined" ? qmlHotReloader : null
    Connections {
        target: root.windowModes
        function onErrorOccurred(key) {
            playbackWindowError.text = root.translator.text(key, root.translator.language)
            playbackWindowError.open()
        }
    }
    MessageDialog { id: playbackWindowError; title: "NekoTune"; buttons: MessageDialog.Ok }
    readonly property AppShell builtinLayout: nativeShell.item as AppShell
    property var app: controllers
    property var transport: ipcClient
    property var translator: i18n
    property bool debugEnabled: Boolean(lyricsDebugEnabled)
    property string viewMode: "home"
    property string settingsSection: ""
    property string audioEngineModule: ""
    property bool nowPlayingOpen: false
    property bool queueOpen: false
    property int currentPlaylist: 0
    property var extensions: root.app.extensions || null
    readonly property var themeController: root.app.theme || null
    readonly property bool hasBrowserSources: extensions !== null && extensions.browserSources.length > 0
    property var pages: PageRegistry.pages.concat(extensions ? extensions.pages : [])
    readonly property var theme: Theme
    readonly property var song: app.playback.song
    readonly property var queue: app.queue.model.items
    readonly property var lyrics: app.lyrics.current
    readonly property var selectedTagIds: app.library.selectedTagIds
    readonly property real position: app.playback.position
    readonly property real duration: app.playback.duration
    readonly property real volume: app.playback.volume
    readonly property string playbackState: app.playback.state
    readonly property string databasePath: app.databasePath
    readonly property bool isPlaying: playbackState === "playing"
    readonly property bool hasSong: Boolean(song.song_id)
    readonly property int currentIndex: queue.findIndex(item => item.state === "current")

    // The same chooser serves three explicit collection destinations.
    // Library import only registers songs; playlist import also adds membership.
    // Queue import appends occurrences without automatically switching tracks.
    // Freeze the target/playlist before opening rather than reading whichever
    // page happens to be visible when an asynchronous selection is accepted.
    FileDialog {
        id: files
        property int playlistId: 0
        property string targetCollection: "library"
        title: root.translator.text("open_music", root.translator.language)
        fileMode: FileDialog.OpenFiles
        nameFilters: [root.translator.text("audio_files", root.translator.language) + " (*.mp3 *.m4a *.aac *.wav *.flac *.ogg)", root.translator.text("all_files", root.translator.language) + " (*)"]
        onAccepted: {
            for (let index = 0; index < selectedFiles.length; ++index) {
                const path = String(selectedFiles[index])
                if (targetCollection === "playlist") root.app.playlists.managePlaylist("add", {id: playlistId, path: path})
                else if (targetCollection === "queue") root.app.queue.addPath(path)
                else root.app.library.importLibraryPath(path)
            }
        }
    }
    MetadataEditor { id: metadataEditor; shell: root; controller: root.app.library; ai: root.app.ai; translator: root.translator }
    TagEditor { id: tagEditor; shell: root; controller: root.app.tags; translator: root.translator }
    function pageStatus(id) {
        const loader = root.builtinLayout ? root.builtinLayout.loaderForId(id) : null
        return loader ? loader.status : -1
    }
    function pageItem(id) {
        const loader = root.builtinLayout ? root.builtinLayout.loaderForId(id) : null
        return loader ? loader.item : null
    }
    function queuePage() {
        const host = root.builtinLayout ? root.builtinLayout.loaderForId("queue") : null
        // Home and sidebar actions can open the playlist editor before visiting its page.
        if (host) host.activate()
        return host ? host.item : null
    }
    // Navigation closes temporary playback surfaces before changing browse state.
    // The queue page also represents saved playlists, keyed by currentPlaylist.
    // Playlist identity is set before selecting that page so bindings agree.
    // No navigation action itself starts or replaces playback.
    // Use a QMetaMethod (not a QJSValue var property) so separate extension QQmlEngines can call it on Qt 6.12+.
    function navigate(id) {
        root.navigateTo(id, 0)
    }
    function openAudioModule(moduleId) {
        audioEngineModule = moduleId || "dsp_rack"
        navigate("audio_engine")
    }
    function openSettingsCategory(categoryId) {
        navigate("settings")
        Qt.callLater(() => {
            const page = pageItem("settings")
            if (page && typeof page.choose === "function")
                page.choose(categoryId || "general")
        })
    }
    function openNavidromeSearch(query) {
        navigate("navidrome")
        Qt.callLater(() => {
            const page = pageItem("navidrome")
            if (page && typeof page.openSearch === "function")
                page.openSearch(query || "")
        })
    }
    function navigateTo(id, playlistId) {
        nowPlayingOpen = false
        queueOpen = false
        if (id === "music_sources" && !hasBrowserSources) id = "home"
        if (id === "appearance" || root.extensions && root.extensions.settingsPages.some(page => page.id === id)) {
            settingsSection = id
            viewMode = "settings"
            return
        }
        if (id === "settings") settingsSection = ""
        if (id === "queue") {
            let targetPlaylist = Number(playlistId || 0)
            if (targetPlaylist <= 0 && app.playlists && app.playlists.model && app.playlists.model.items.length > 0)
                targetPlaylist = Number(app.playlists.model.items[0].id || 0)
            currentPlaylist = targetPlaylist
        }
        viewMode = id
    }
    function openNowPlaying() {
        if (hasSong) {
            if (activeFocusItem) activeFocusItem.focus = false
            nowPlayingOpen = true
            queueOpen = false
        }
    }
    function closeNowPlaying() {
        nowPlayingOpen = false
        queueOpen = false
        if (viewMode === "lyrics") viewMode = "library"
    }
    function openImport(target, playlistId) { files.targetCollection = target; files.playlistId = Number(playlistId || 0); files.open() }
    function currentPage() { return pageItem(viewMode) }
    function focusGlobalSearch() { if (root.builtinLayout) root.builtinLayout.focusGlobalSearch() }
    // Walk focus ancestors because a composite editor may own the focused item.
    // Transport shortcuts must not consume a Space typed into those editors.
    // Popup backgrounds opt into shortcut blocking by a shared object name.
    // This includes menus whose overlay parents are outside the page tree.
    readonly property bool editingText: {
        let item = root.activeFocusItem
        while (item) {
            if (item instanceof TextInput || item instanceof TextEdit) return true
            item = item.parent
        }
        return false
    }
    readonly property bool popupActive: Boolean(Overlay.overlay && Overlay.overlay.children.some(item => item.visible && item.background && item.background.objectName === "shortcutBlocker"))
    Shortcut { sequence: "Space"; enabled: root.transport.connected && (root.hasSong || root.queue.length > 0) && !root.editingText && !root.popupActive; onActivated: root.app.playback.togglePlayPause() }
    Shortcut {
        sequence: "Ctrl+F"
        enabled: !root.nowPlayingOpen && !root.popupActive
        onActivated: {
            if (fullShell.invokeAction("focusSearch")) return
            const page = root.queueOpen ? (root.builtinLayout ? root.builtinLayout.queueDrawer : null) : root.currentPage()
            if (page && typeof page.focusSearch === "function") page.focusSearch()
        }
    }
    Shortcut {
        sequence: "Ctrl+O"
        enabled: root.transport.connected && !root.popupActive
        onActivated: root.openImport(root.queueOpen ? "queue" : root.viewMode === "queue" && root.currentPlaylist ? "playlist" : "library", root.currentPlaylist)
    }
    Shortcut { sequence: "Escape"; enabled: !root.popupActive; onActivated: { if (root.queueOpen) root.queueOpen = false; else root.closeNowPlaying() } }
    Connections {
        target: root.app.playlists
        function onPlaylistCreated(id) { root.navigateTo("queue", id) }
    }
    onViewModeChanged: queueOpen = false
    Connections {
        target: root.extensions
        function onChanged() {
            Qt.callLater(() => {
                if (!root.pages.some(page => page.id === root.viewMode)
                    || root.viewMode === "music_sources" && !root.hasBrowserSources)
                    root.navigate("home")
            })
        }
    }
    onCurrentPlaylistChanged: if (!currentPlaylist && viewMode === "queue") viewMode = "library"
    Shortcut { sequence: "Ctrl+Shift+E"; onActivated: if (root.extensions) root.extensions.openManager() }
    Shortcut {
        sequence: "Ctrl+Shift+R"
        enabled: root.hotReloader !== null && root.hotReloader.enabled
        onActivated: root.hotReloader.reloadNow()
    }
    Repeater {
        model: root.extensions ? root.extensions.commands : []
        delegate: Item {
            id: commandItem
            required property var modelData
            Shortcut { sequence: commandItem.modelData.shortcut || ""; enabled: sequence !== "" && !root.editingText && !root.popupActive; onActivated: root.extensions.execute(commandItem.modelData.id) }
        }
    }
    ThemeSlot {
        id: fullShell; z: 1; objectName: "shellExtension"; anchors.fill: parent
        themeDescriptor: root.themeController ? root.themeController.uiSlots.shell || ({}) : ({})
        fallbackDescriptor: root.extensions ? root.extensions.activeSlots.shell || ({}) : ({})
        controllers: root.app; translator: root.translator; hostWindow: root
    }
    Loader {
        id: nativeShell
        objectName: "builtinShellLoader"
        anchors.fill: parent
        // A full theme shell replaces this tree; do not construct every built-in
        // page first just to hide it when the selected theme finishes loading.
        readonly property bool wanted: (!root.appearanceStartupPending || !root.extensions || root.extensions.appearanceReady
                 || root.themeController && root.themeController.safeMode)
            && !fullShell.ready
            && ((!root.themeController || !root.themeController.uiSlots.shell)
                && (!root.extensions || !root.extensions.activeSlots.shell)
                || fullShell.resolved && fullShell.error !== "")
        property bool reconcilePending: true
        readonly property bool loading: reconcilePending || status === Loader.Loading
        active: false
        function reconcile() {
            active = wanted
            reconcilePending = false
        }
        function schedule() {
            reconcilePending = true
            Qt.callLater(reconcile)
        }
        Component.onCompleted: schedule()
        onWantedChanged: schedule()
        sourceComponent: AppShell {
            shell: root
            onEditRequested: song => metadataEditor.openForSong(song)
            onNewTagRequested: tagEditor.openNew()
            onEditTagRequested: tag => tagEditor.openForTag(tag)
        }
    }
    Rectangle {
        id: devErrorBanner
        z: 1000
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.margins: Theme.spaceLg
        visible: root.hotReloader !== null && root.hotReloader.enabled && root.hotReloader.lastError !== ""
        height: visible ? Math.min(220, devErrorContent.implicitHeight + Theme.spaceLg * 2) : 0
        radius: Theme.radiusMd
        color: Theme.statusErrorBg
        border.width: 1
        border.color: Theme.statusError
        Column {
            id: devErrorContent
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: Theme.spaceLg
            spacing: Theme.spaceSm
            Item {
                width: parent.width
                height: Math.max(devErrorTitle.implicitHeight, devErrorButtons.implicitHeight)
                Text {
                    id: devErrorTitle
                    anchors.left: parent.left
                    anchors.right: devErrorButtons.left
                    anchors.rightMargin: Theme.spaceMd
                    anchors.verticalCenter: parent.verticalCenter
                    text: root.translator.text("qml_hot_reload_failed", root.translator.language)
                    color: Theme.statusError
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontBody
                    font.weight: Font.DemiBold
                    elide: Text.ElideRight
                }
                Row {
                    id: devErrorButtons
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: Theme.spaceSm
                    TextButton {
                        text: root.translator.text("qml_hot_reload_retry", root.translator.language)
                        onClicked: if (root.hotReloader) root.hotReloader.reloadNow()
                    }
                    TextButton {
                        text: root.translator.text("qml_hot_reload_dismiss", root.translator.language)
                        subtle: true
                        onClicked: if (root.hotReloader) root.hotReloader.clearError()
                    }
                }
            }
            Text {
                width: parent.width
                text: root.hotReloader ? root.hotReloader.lastError : ""
                color: Theme.textPrimary
                font.family: Theme.fontFamilyMonospace
                font.pixelSize: Theme.fontBodySecondary
                wrapMode: Text.WrapAnywhere
                maximumLineCount: 6
                elide: Text.ElideRight
            }
        }
    }
}
