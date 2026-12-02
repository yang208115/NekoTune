pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import NekoTune 1.0
import "../components"

Item {
    id: layout
    required property var shell
    signal editRequested(var song)
    signal newTagRequested()
    signal editTagRequested(var tag)
    objectName: "builtinShell"
    readonly property var queueDrawer: queuePanel
    readonly property bool immersedLyrics: layout.shell.nowPlayingOpen || layout.shell.viewMode === "lyrics"
    function focusGlobalSearch() { toolbar.focusSearch() }
    function loaderForId(id) {
        return pageRepeater.itemAt(layout.shell.pages.findIndex(page => page.id === id))
    }

    // Full-window backdrop + dynamic cover blur behind rail, pages and floating dock.
    Rectangle {
        anchors.fill: parent
        color: Theme.windowBackdrop
    }
    ThemeBackground {
        anchors.fill: parent
        controllers: layout.shell.app
        translator: layout.shell.translator
        hostWindow: layout.shell
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        Item {
            id: workspace
            Layout.fillWidth: true
            Layout.fillHeight: true

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: layout.immersedLyrics ? 0 : 14
                anchors.rightMargin: layout.immersedLyrics ? 0 : 14
                anchors.topMargin: layout.immersedLyrics ? 0 : 14
                anchors.bottomMargin: layout.immersedLyrics ? 0 : 8
                spacing: layout.immersedLyrics ? 0 : 14

                Sidebar {
                    shell: layout.shell
                    controllers: layout.shell.app
                    transport: layout.shell.transport
                    translator: layout.shell.translator
                    pages: layout.shell.pages.filter(page => page.id !== "music_sources" || layout.shell.hasBrowserSources)
                    currentPlaylist: layout.shell.currentPlaylist
                    visible: !layout.immersedLyrics
                    onPlaylistRequested: id => layout.shell.navigateTo("queue", id)
                    onNewPlaylistRequested: if (layout.shell.queuePage()) layout.shell.queuePage().newPlaylist()
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    spacing: 8

                    ApplicationToolbar {
                        id: toolbar
                        Layout.fillWidth: true
                        shell: layout.shell
                        visible: !layout.immersedLyrics
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        visible: !layout.immersedLyrics && toolbarRepeater.count > 0
                        Repeater {
                            id: toolbarRepeater
                            model: layout.shell.extensions ? layout.shell.extensions.toolbars : []
                            delegate: ExtensionView {
                                required property var modelData
                                Layout.fillWidth: true; Layout.preferredHeight: modelData.height || 48
                                descriptor: modelData; controllers: layout.shell.app; translator: layout.shell.translator; hostWindow: layout.shell
                            }
                        }
                    }

                    GlassCard {
                        Layout.fillWidth: true
                        Layout.preferredHeight: errorLabel.implicitHeight + 20
                        visible: Boolean(layout.shell.transport.error)
                        color: Theme.statusErrorBg
                        radius: Theme.glassRadiusSm
                        Label {
                            id: errorLabel
                            anchors.fill: parent; anchors.margins: 10
                            text: layout.shell.translator.text(layout.shell.transport.error, layout.shell.translator.language)
                            textFormat: Text.PlainText
                            color: Theme.statusError; wrapMode: Text.WordWrap; font.pixelSize: Theme.fontCaption
                        }
                    }

                    Item {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Repeater {
                            id: pageRepeater
                            model: layout.shell.pages
                            delegate: PageHost {
                                id: pageLoader
                                anchors.fill: parent
                                active: !modelData.debug || layout.shell.debugEnabled
                                visible: modelData.id === "lyrics" ? layout.immersedLyrics
                                         : !layout.shell.nowPlayingOpen && layout.shell.viewMode === modelData.id
                                objectName: modelData.id === "lyrics_debug" ? "lyricsDebugPageLoader" : modelData.id + "PageLoader"
                                shell: layout.shell; controllers: layout.shell.app; transport: layout.shell.transport; translator: layout.shell.translator
                                Connections {
                                    target: pageLoader.item
                                    ignoreUnknownSignals: true
                                    function onImportRequested(id) { layout.shell.openImport(id ? "playlist" : pageLoader.modelData.id === "queue" ? "queue" : "library", id) }
                                    function onEditRequested(song) { layout.editRequested(song) }
                                    function onNewTagRequested() { layout.newTagRequested() }
                                    function onEditTagRequested(tag) { layout.editTagRequested(tag) }
                                }
                            }
                        }
                    }
                }
            }

            MouseArea {
                anchors.fill: parent
                visible: layout.shell.queueOpen
                z: 9
                onClicked: layout.shell.queueOpen = false
                onWheel: wheel => wheel.accepted = true
            }

            Rectangle {
                id: drawer
                objectName: "queueDrawer"
                anchors.top: parent.top; anchors.bottom: parent.bottom; anchors.right: parent.right
                anchors.topMargin: 14
                anchors.bottomMargin: 8
                anchors.rightMargin: layout.shell.queueOpen ? 0 : -8
                width: layout.shell.width < 1200 ? 360 : 400
                visible: layout.shell.queueOpen || opacity > 0
                enabled: layout.shell.queueOpen
                opacity: layout.shell.queueOpen ? 1 : 0
                color: Theme.glassIsland
                radius: Theme.glassRadiusLg
                border.color: Theme.glassBorder
                border.width: 1
                z: 10
                Behavior on opacity {
                    NumberAnimation { duration: Theme.reducedMotion ? 0 : Theme.durationDrawer; easing.type: Easing.OutCubic }
                }
                Behavior on anchors.rightMargin {
                    NumberAnimation { duration: Theme.reducedMotion ? 0 : Theme.durationDrawer; easing.type: Easing.OutCubic }
                }
                MouseArea {
                    anchors.fill: parent
                    acceptedButtons: Qt.AllButtons
                    onWheel: wheel => wheel.accepted = true
                }
                QueuePanel {
                    id: queuePanel
                    objectName: "queueDrawerPanel"
                    anchors.fill: parent; anchors.margins: Theme.spaceLg
                    compact: true
                    connected: layout.shell.transport.connected
                    queueController: layout.shell.app.queue
                    playbackController: layout.shell.app.playback
                    appControllers: layout.shell.app
                    hostWindow: layout.shell
                    playbackMode: layout.shell.app.playback.playbackMode
                    playlistController: layout.shell.app.playlists
                    queue: layout.shell.queue
                    queueModel: layout.shell.app.queue.model
                    playlists: layout.shell.app.playlists.model.items
                    duration: layout.shell.duration
                    currentSong: layout.shell.song; playbackState: layout.shell.playbackState
                    onAddRequested: layout.shell.openImport("queue", 0)
                    onClearRequested: layout.shell.app.queue.clearQueue()
                    onPlayRequested: id => layout.shell.app.queue.playQueueItem(id)
                    onTogglePlayPauseRequested: layout.shell.app.playback.togglePlayPause()
                    onRemoveRequested: id => layout.shell.app.queue.removeQueueItem(id)
                    onMoveRequested: (id, position) => layout.shell.app.queue.moveQueueItem(id, position)
                    onEditRequested: song => layout.editRequested(song)
                    onPlaylistRequested: (action, params) => layout.shell.app.playlists.managePlaylist(action, params)
                    onLibraryRequested: layout.shell.navigate("library")
                    onCloseRequested: layout.shell.queueOpen = false
                }
            }
        }

        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: Theme.bottomBarHeight + 8
            visible: !layout.immersedLyrics
            BottomPlayer {
                anchors.fill: parent
                visible: !customPlayer.ready
                shell: layout.shell
                controller: layout.shell.app.playback
                translator: layout.shell.translator
                onEditRequested: song => layout.editRequested(song)
            }
            ThemeSlot {
                id: customPlayer; objectName: "bottomPlayerThemeSlot"; anchors.fill: parent
                themeDescriptor: layout.shell.themeController ? layout.shell.themeController.uiSlots.bottomPlayer || ({}) : ({})
                fallbackDescriptor: layout.shell.extensions ? layout.shell.extensions.activeSlots.bottomPlayer || ({}) : ({})
                controllers: layout.shell.app; translator: layout.shell.translator; hostWindow: layout.shell
            }
        }
    }
}
