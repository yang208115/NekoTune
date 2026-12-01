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
    property var tracks: []
    property string sourceId: ""
    property string cursor: ""
    property string message: ""
    property bool loading: false
    property int searchRequest: -1
    property bool appendResults: false
    property var playlistTrack: ({})
    property string playlistSource: ""
    property int playlistRequest: -1
    property string playlistError: ""
    property var actionRequests: ({})
    property int selectedIndex: -1
    function t(key) { return translator.text(key, translator.language) }
    function search(more) {
        if (!transport.connected || !source.currentValue || loading) return
        loading = true; message = ""; appendResults = more
        sourceId = source.currentValue
        searchRequest = controllers.extensions.request("music.search", {source: sourceId, query: query.text, cursor: more ? cursor : ""})
    }
    function act(method, track, extra) {
        if (!transport.connected) return
        const id = controllers.extensions.request("music." + method, Object.assign({source: sourceId, track: track}, extra || {}))
        actionRequests[id] = true
    }
    function addToPlaylist() {
        if (!transport.connected || playlistRequest >= 0 || !playlistPicker.currentValue) return
        playlistError = ""
        playlistRequest = controllers.extensions.request("music.add_to_playlist", {
            source: playlistSource, track: playlistTrack, playlist_id: playlistPicker.currentValue
        })
    }
    function focusSearch() { query.forceActiveFocus(); query.selectAll() }
    Connections {
        target: page.controllers.extensions
        function onCompleted(id, data, error) {
            if (id === page.playlistRequest) {
                page.playlistRequest = -1
                if (error) page.playlistError = error
                else playlistDialog.close()
                return
            }
            if (page.actionRequests[id]) {
                delete page.actionRequests[id]
                if (error) page.message = error
                return
            }
            if (id !== page.searchRequest) return
            page.loading = false
            page.searchRequest = -1
            if (error) { page.message = error; return }
            page.tracks = page.appendResults ? page.tracks.concat(data.tracks || []) : data.tracks || []
            page.cursor = data.cursor || ""
            page.selectedIndex = -1
        }
        function onEventReceived(event) {
            if (event.event === "music.download") page.message = page.t("extension_download_" + event.state) + (event.message ? ": " + event.message : "")
        }
    }
    ColumnLayout {
        anchors.fill: parent; anchors.margins: 6; anchors.bottomMargin: 4; spacing: 14
        PageHeading { Layout.fillWidth: true; title: page.t("music_sources"); subtitle: page.t("desktop_sources_hint") }
        GlassCard {
            Layout.fillWidth: true
            implicitHeight: sourceSearchRow.implicitHeight + 24
            RowLayout {
                id: sourceSearchRow
                anchors.fill: parent; anchors.margins: 12; spacing: 12
                ChoiceField {
                    id: source; objectName: "musicSourcePicker"
                    Layout.preferredWidth: 180
                    model: page.controllers.extensions.browserSources; textRole: "name"; valueRole: "id"
                    Accessible.name: page.t("music_sources")
                    onCurrentValueChanged: {
                        page.tracks = []; page.cursor = ""; page.message = ""
                        page.searchRequest = -1; page.loading = false; page.sourceId = currentValue || ""
                    }
                }
                InputField {
                    id: query; objectName: "musicSourceSearch"
                    Layout.fillWidth: true; placeholderText: page.t("search")
                    cornerRadius: Theme.radiusFull
                    Accessible.name: placeholderText
                    onAccepted: page.search(false)
                }
                TextButton { text: page.t("search"); enabled: page.transport.connected && !page.loading && source.count > 0; onClicked: page.search(false) }
            }
        }
        Label {
            Layout.fillWidth: true
            visible: text.length > 0
            text: !page.transport.connected ? page.t("desktop_disconnected") : page.message
            color: Theme.statusWarning; textFormat: Text.PlainText; wrapMode: Text.WordWrap
        }
        Label { visible: source.count === 0; text: page.t("music_sources_empty"); color: Theme.textMuted; wrapMode: Text.WordWrap; Layout.fillWidth: true }
        GlassCard {
            Layout.fillWidth: true; Layout.fillHeight: true
            ListView {
                anchors.fill: parent; anchors.margins: 10
                clip: true; spacing: 2; model: page.tracks
                ScrollBar.vertical: ScrollBar {}
                delegate: TrackRow {
                    id: row
                    required property var modelData
                    required property int index
                    width: ListView.view.width
                    song: modelData; rowIndex: index
                    selected: page.selectedIndex === index
                    connected: page.transport.connected
                    showAlbum: width >= 900
                    menuActions: [
                        {key: "play", label: page.t("extension_play"), enabled: page.transport.connected},
                        {key: "queue", label: page.t("extension_enqueue"), enabled: page.transport.connected},
                        {key: "playlist", label: page.t("extension_playlist"), enabled: page.transport.connected && page.controllers.playlists.model.items.length > 0},
                        {key: "download", label: page.t("extension_download"), enabled: page.transport.connected}
                    ]
                    onSelectedRequested: page.selectedIndex = index
                    onActivated: page.act("enqueue", modelData, {play: true})
                    onPlayClicked: page.act("enqueue", modelData, {play: true})
                    onActionRequested: action => {
                        if (action === "play") page.act("enqueue", modelData, {play: true})
                        else if (action === "queue") page.act("enqueue", modelData)
                        else if (action === "download") page.act("download", modelData)
                        else {
                            page.playlistTrack = modelData; page.playlistSource = page.sourceId
                            page.playlistError = ""; playlistDialog.open()
                        }
                    }
                }
                BusyIndicator { anchors.centerIn: parent; running: page.loading; visible: running }
            }
        }
        TextButton {
            Layout.alignment: Qt.AlignHCenter
            visible: page.cursor !== ""; enabled: page.transport.connected && !page.loading
            text: page.t("extension_more"); onClicked: page.search(true)
        }
    }
    Popup {
        id: playlistDialog
        objectName: "musicSourcePlaylistPopup"
        parent: Overlay.overlay; anchors.centerIn: parent
        width: Math.min(420, parent.width - 48)
        padding: 24; modal: true; focus: true
        closePolicy: page.playlistRequest >= 0 ? Popup.NoAutoClose : Popup.CloseOnEscape | Popup.CloseOnPressOutside
        onClosed: query.forceActiveFocus()
        background: Rectangle { objectName: "shortcutBlocker"; color: Theme.glassIsland; radius: Theme.glassRadiusLg; border.color: Theme.glassBorder }
        contentItem: ColumnLayout {
            spacing: 16
            Label { text: page.t("extension_playlist"); color: Theme.textPrimary; font.pixelSize: Theme.fontDialogTitle }
            ChoiceField {
                id: playlistPicker
                objectName: "musicSourcePlaylistPicker"
                Layout.fillWidth: true
                model: page.controllers.playlists.model.items; textRole: "name"; valueRole: "id"
                Accessible.name: page.t("playlists")
            }
            Label { Layout.fillWidth: true; visible: text.length > 0; text: page.playlistError; textFormat: Text.PlainText; color: Theme.statusError; wrapMode: Text.WordWrap }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                TextButton { text: page.t("cancel"); subtle: true; enabled: page.playlistRequest < 0; onClicked: playlistDialog.close() }
                TextButton { text: page.t("add_to_playlist"); enabled: page.transport.connected && page.playlistRequest < 0 && Boolean(playlistPicker.currentValue); onClicked: page.addToPlaylist() }
            }
        }
    }
}
