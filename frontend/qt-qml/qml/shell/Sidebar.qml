pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../components"

Rectangle {
    id: sidebar
    required property var shell
    required property var controllers
    required property var transport
    required property var translator
    required property var pages
    property int currentPlaylist: 0
    signal playlistRequested(int id)
    signal newPlaylistRequested()
    Layout.preferredWidth: shell.width < 1200 ? Theme.sidebarWidthCompact : Theme.sidebarWidthWide
    Layout.fillHeight: true
    color: Theme.bgSidebar
    function t(key) { return translator.text(key, translator.language) }
    function pageLabel(page) {
        return page.extensionId && controllers.extensions ? controllers.extensions.label(page.title || page.id, translator.language) : t(page.title)
    }
    function pageIcon(page) {
        const icons = {home: "home", history: "history", library: "music", music_sources: "cloud", extensions: "extension", settings: "settings"}
        return icons[page.id] || (page.extensionId ? "cloud" : "music")
    }
    Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: Theme.borderSubtle }
    ColumnLayout {
        anchors.fill: parent; anchors.margins: 12
        spacing: 8
        Label {
            Layout.leftMargin: 12; Layout.topMargin: 12; Layout.bottomMargin: 8
            text: sidebar.t("desktop_your_music")
            color: Theme.textMuted; font.pixelSize: Theme.fontCaption
        }
        ColumnLayout {
            Layout.fillWidth: true; spacing: 2
            Repeater {
                model: sidebar.pages.filter(page => page.group === "primary")
                delegate: NavItem {
                    required property var modelData
                    Layout.fillWidth: true
                    objectName: "nav_" + modelData.id
                    text: sidebar.pageLabel(modelData); iconKind: sidebar.pageIcon(modelData)
                    current: sidebar.shell.viewMode === modelData.id
                    onClicked: sidebar.shell.navigate(modelData.id)
                }
            }
        }
        Rectangle { Layout.fillWidth: true; Layout.margins: 8; implicitHeight: 1; color: Theme.borderSubtle }
        RowLayout {
            Layout.fillWidth: true; Layout.leftMargin: 12
            Label { Layout.fillWidth: true; text: sidebar.t("playlists"); color: Theme.textMuted; font.pixelSize: Theme.fontCaption }
            IconButton {
                kind: "plus"; implicitWidth: 28; implicitHeight: 28
                tooltipText: sidebar.t("new_playlist"); enabled: sidebar.transport.connected
                onClicked: sidebar.newPlaylistRequested()
            }
        }
        ListView {
            id: playlists
            Layout.fillWidth: true; Layout.fillHeight: true
            clip: true; spacing: 2
            model: sidebar.controllers.playlists.model
            ScrollBar.vertical: ScrollBar {}
            onCountChanged: Qt.callLater(() => {
                const index = sidebar.controllers.playlists.model.items.findIndex(list => Number(list.id) === sidebar.currentPlaylist)
                if (index >= 0) playlists.positionViewAtIndex(index, ListView.Contain)
            })
            delegate: NavItem {
                required property var modelData
                width: playlists.width
                objectName: "nav_playlist_" + modelData.id
                text: modelData.name; iconKind: "playlist"
                current: sidebar.shell.viewMode === "queue" && sidebar.currentPlaylist === Number(modelData.id)
                onClicked: sidebar.playlistRequested(Number(modelData.id))
                ToolTip.visible: hovered || activeFocus
                ToolTip.text: modelData.name
            }
            Label {
                anchors.left: parent.left; anchors.leftMargin: 12; anchors.top: parent.top; anchors.topMargin: 8
                width: parent.width - 24; wrapMode: Text.WordWrap
                visible: playlists.count === 0
                text: sidebar.t("no_playlist_short"); color: Theme.textMuted; font.pixelSize: Theme.fontCaption
            }
        }
        ColumnLayout {
            Layout.fillWidth: true; spacing: 2
            Repeater {
                model: sidebar.pages.filter(page => page.group === "utility" || page.debug && sidebar.shell.debugEnabled)
                delegate: NavItem {
                    required property var modelData
                    Layout.fillWidth: true
                    objectName: modelData.debug ? "lyricsDebugNavigation" : "nav_" + modelData.id
                    text: sidebar.pageLabel(modelData); iconKind: sidebar.pageIcon(modelData)
                    current: sidebar.shell.viewMode === modelData.id
                    onClicked: sidebar.shell.navigate(modelData.id)
                }
            }
        }
        RowLayout {
            Layout.fillWidth: true; Layout.topMargin: 8; Layout.margins: 12
            spacing: 8
            Rectangle { Layout.preferredWidth: 6; Layout.preferredHeight: 6; radius: 3; color: sidebar.transport.connected ? Theme.statusSuccess : Theme.statusError }
            Label {
                Layout.fillWidth: true
                text: sidebar.t(sidebar.transport.connected ? "connected" : "desktop_disconnected")
                color: Theme.textMuted; font.pixelSize: Theme.fontCaption; elide: Text.ElideRight
            }
        }
    }
}
