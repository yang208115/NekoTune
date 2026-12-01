import QtQuick
import QtTest
import "../../frontend/qt-qml/qml/pages" as Pages

Item {
    id: scene
    width: 900; height: 640
    QtObject { id: fakeTransport; property bool connected: true }
    QtObject {
        id: extensions
        property var browserSources: [{id: "first", name: "First"}, {id: "second", name: "Second"}]
        property var menus: []
        property int nextId: 1
        property var calls: []
        signal completed(int id, var data, string error)
        signal eventReceived(var event)
        function request(method, params) {
            const id = nextId++
            calls = calls.concat([{id: id, method: method, params: params}])
            return id
        }
    }
    QtObject { id: playlists; property var model: ({items: [{id: 7, name: "Saved"}]}) }
    QtObject { id: app; property var extensions: extensions; property var playlists: playlists }
    Component {
        id: factory
        Pages.MusicSourcesPage {
            width: scene.width; height: scene.height
            shell: null; controllers: app; transport: fakeTransport; translator: testTranslator
        }
    }
    TestCase {
        id: tests
        name: "MusicSources"
        when: windowShown
        property var page: null
        function init() {
            fakeTransport.connected = true; extensions.calls = []; extensions.nextId = 1
            page = createTemporaryObject(factory, scene)
            verify(page)
            tryCompare(page, "sourceId", "first")
        }
        function cleanup() { page = null }
        function test_lateSourceResultsAndErrorsAreIgnored() {
            page.search(false)
            const first = extensions.calls[0].id
            findChild(page, "musicSourcePicker").currentIndex = 1
            compare(page.sourceId, "second")
            extensions.completed(first, {tracks: [{title: "Stale"}]}, "")
            compare(page.tracks.length, 0)
            extensions.completed(first, {}, "Stale error")
            compare(page.message, "")
            page.search(false)
            const second = extensions.calls[1].id
            extensions.completed(second, {tracks: [{title: "Current"}]}, "")
            compare(page.tracks[0].title, "Current")
        }
        function test_onlyOwnedActionFailuresAreShown() {
            extensions.completed(99, {}, "Unrelated")
            compare(page.message, "")
            page.act("download", {title: "Track"})
            extensions.completed(extensions.calls[0].id, {}, "Download failed")
            compare(page.message, "Download failed")
        }
        function test_playlistFailureKeepsDraftAndSourceForRetry() {
            const popup = findChild(page, "musicSourcePlaylistPopup")
            page.playlistTrack = {title: "Track"}; page.playlistSource = "first"
            popup.open()
            tryCompare(popup, "opened", true)
            findChild(page, "musicSourcePicker").currentIndex = 1
            page.addToPlaylist()
            compare(extensions.calls[0].params.source, "first")
            compare(extensions.calls[0].params.playlist_id, 7)
            extensions.completed(extensions.calls[0].id, {}, "Save failed")
            verify(popup.visible)
            compare(page.playlistError, "Save failed")
            compare(page.playlistTrack.title, "Track")
            page.addToPlaylist()
            extensions.completed(extensions.calls[1].id, {}, "")
            tryCompare(popup, "visible", false)
        }
        function test_disconnectedDoesNotSubmit() {
            fakeTransport.connected = false
            page.search(false)
            page.act("enqueue", {title: "Track"})
            page.addToPlaylist()
            compare(extensions.calls.length, 0)
        }
    }
}
