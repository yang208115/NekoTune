import QtQuick
import QtTest
import "../../frontend/qt-qml/qml/shell" as Shell
import "../../frontend/qt-qml/qml/pages" as Pages
import "../../frontend/qt-qml/qml/shell/PageRegistry.js" as PageRegistry

Rectangle {
    id: scene
    width: 1000; height: 700
    QtObject { id: transport; property bool connected: true }
    QtObject { id: library; property string searchText: "" }
    QtObject {
        id: playlistsModel
        property var items: []
    }
    QtObject {
        id: playlists
        property var model: playlistsModel
    }
    QtObject {
        id: storage
        property var status: ({})
        property bool busy: false
        property string error: ""
    }
    QtObject {
        id: playback
        property real playbackRate: 1.0
        property bool playbackRateSupported: true
        property var audioSettings: ({})
        function setPlaybackRate(rate) { playbackRate = rate }
    }
    QtObject {
        id: app
        property var library: library
        property var playback: playback
        property var playlists: playlists
        property var settings: null
        property var ai: null
        property var storage: storage
        property var audioOutput: null
        property var theme: null
        property var extensions: null
    }
    QtObject {
        id: shell
        property int width: scene.width
        property var app: app
        property var transport: transport
        property var translator: testTranslator
        property string viewMode: "home"
        property bool nowPlayingOpen: false
        property bool hasSong: false
        property bool debugEnabled: false
        property bool popupActive: false
        property string settingsSection: ""
        property string databasePath: ""
        property var desktop: null
        property var windowModes: null
        property string importedTo: ""
        property int focused: 0
        function navigate(id) { viewMode = id; nowPlayingOpen = false; settingsSection = id === "appearance" ? id : "" }
        function openNowPlaying() { if (hasSong) nowPlayingOpen = true }
        function openImport(target, playlist) { importedTo = target }
        function currentPage() { return shell }
        function focusSearch() { focused++ }
    }
    Shell.Sidebar {
        id: sidebar
        y: 60; height: 620
        shell: shell; controllers: app; transport: transport; translator: testTranslator
        pages: PageRegistry.pages
    }
    Shell.ApplicationToolbar { id: toolbar; width: scene.width; shell: shell }
    Pages.SettingsPage {
        id: settings
        x: 80; y: 60; width: scene.width - 184; height: 620
        shell: shell; controllers: app; transport: transport; translator: testTranslator
    }
    TestCase {
        name: "DesktopShell"
        when: windowShown
        function init() {
            scene.width = 1000; transport.connected = true
            library.searchText = ""; shell.viewMode = "home"; shell.settingsSection = ""
            shell.importedTo = ""; shell.focused = 0; settings.category = "general"
        }
        function test_globalSearchRoutesToLibrary() {
            const search = findChild(toolbar, "globalLibrarySearch")
            search.text = "Moon"
            search.textEdited()
            compare(library.searchText, "Moon")
            compare(shell.viewMode, "library")
            search.accepted()
            tryCompare(shell, "focused", 1)
        }
        function test_searchShortcutAndOffline() {
            keyClick(Qt.Key_K, Qt.ControlModifier)
            const search = findChild(toolbar, "globalLibrarySearch")
            tryCompare(search, "activeFocus", true)
            transport.connected = false
            verify(!search.enabled)
            compare(shell.importedTo, "")
        }
        function test_settingsCategoriesKeepUsableContentWidth() {
            for (const width of [1000, 1360]) {
                scene.width = width
                waitForRendering(settings)
                const general = findChild(settings, "settingsCategory_general")
                const section = findChild(settings, "generalSettingsSection")
                verify(general.width <= 160)
                verify(section.width >= 400)
                verify(section.mapToItem(settings, 0, 0).x > general.mapToItem(settings, 0, 0).x + general.width)
                verify(section.mapToItem(settings, section.width, 0).x <= settings.width)
            }
        }
        function test_settingsCategorySwitchAndSidebarAudioEngineNav() {
            verify(!findChild(settings, "settingsCategory_playback"))
            playback.playbackRate = 1.5
            mouseClick(findChild(settings, "settingsCategory_library"))
            compare(settings.category, "library")
            verify(!findChild(settings, "generalSettingsSection").visible)
            mouseClick(findChild(settings, "settingsCategory_general"))
            compare(playback.playbackRate, 1.5)
            verify(findChild(settings, "generalSettingsSection").visible)

            const audioNav = findChild(sidebar, "nav_audio_engine")
            verify(audioNav && audioNav.visible)
            mouseClick(audioNav)
            compare(shell.viewMode, "audio_engine")
            verify(audioNav.current)
        }
    }
}
