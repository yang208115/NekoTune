pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../components"

// Layout 3: Fixed 64px frosted-glass icon rail.
// History is intentionally omitted from the rail and entered from Home's footprint card.
GlassCard {
    id: sidebar
    required property var shell
    required property var controllers
    required property var transport
    required property var translator
    required property var pages
    property int currentPlaylist: 0
    signal playlistRequested(int id)
    signal newPlaylistRequested()

    Layout.preferredWidth: Theme.railWidth
    Layout.minimumWidth: Theme.railWidth
    Layout.maximumWidth: Theme.railWidth
    Layout.fillHeight: true
    radius: Theme.glassRadiusLg

    readonly property var playlistsModel: controllers && controllers.playlists ? controllers.playlists.model : null
    readonly property var playlistItems: playlistsModel ? playlistsModel.items : []
    readonly property var primaryPages: pages.filter(page => page.group === "primary" && !page.extensionId)
    readonly property var extensionPages: pages.filter(page => Boolean(page.extensionId))
    readonly property var utilityPages: pages.filter(page => page.group === "utility" || (page.debug && shell.debugEnabled))

    function t(key) { return translator.text(key, translator.language) }
    function pageLabel(page) {
        return page.extensionId && controllers.extensions
            ? controllers.extensions.label(page.title || page.id, translator.language)
            : t(page.title)
    }
    function pageIcon(page) {
        const icons = {
            home: "home",
            library: "music",
            navidrome: "navidrome",
            music_sources: "cloud",
            queue: "playlist",
            lyrics: "lyrics",
            audio_engine: "audio_engine",
            extensions: "extension",
            settings: "settings"
        }
        return icons[page.id] || (page.extensionId ? "cloud" : "music")
    }
    function openDefaultPlaylist() {
        if (currentPlaylist > 0) playlistRequested(currentPlaylist)
        else if (playlistItems.length > 0) playlistRequested(Number(playlistItems[0].id))
        else shell.navigateTo("queue", 0)
    }

    component RailButton: Button {
        id: btn
        property string iconKind: "dot"
        property string tooltipText: ""
        property bool current: false
        property color activeColor: Theme.accentPrimary
        hoverEnabled: true
        Layout.alignment: Qt.AlignHCenter
        implicitWidth: 44
        implicitHeight: 44
        Accessible.role: Accessible.Button
        Accessible.name: tooltipText
        Accessible.selected: current
        ToolTip.visible: visible && (hovered || activeFocus) && tooltipText.length > 0
        ToolTip.text: tooltipText
        ToolTip.delay: 250

        contentItem: Glyph {
            anchors.centerIn: parent
            width: 20
            height: 20
            size: 20
            kind: btn.iconKind
            color: !btn.enabled ? Theme.textDisabled
                 : btn.current ? Theme.textPrimary
                 : btn.hovered ? Theme.textPrimary
                 : Theme.textMuted
        }

        background: Rectangle {
            radius: Theme.glassRadiusSm + 2
            color: btn.current ? Theme.glassSurfaceActive
                 : btn.down ? Theme.glassSurfaceActive
                 : btn.hovered ? Theme.glassSurfaceHover
                 : "transparent"
            border.width: btn.activeFocus ? 2 : btn.current ? 1 : 0
            border.color: btn.activeFocus ? Theme.accentPrimary : Theme.glassBorder
            Behavior on color { ColorAnimation { duration: Theme.reducedMotion ? 0 : Theme.durationFast } }

            Rectangle {
                anchors.left: parent.left
                anchors.leftMargin: 2
                anchors.verticalCenter: parent.verticalCenter
                width: 3
                height: 18
                radius: 1.5
                color: btn.activeColor
                visible: btn.current
            }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.topMargin: 12
        anchors.bottomMargin: 12
        anchors.leftMargin: 6
        anchors.rightMargin: 6
        spacing: 10

        // Brand emblem -> Home
        Button {
            id: brandBtn
            objectName: "railBrandButton"
            Layout.alignment: Qt.AlignHCenter
            implicitWidth: 42
            implicitHeight: 42
            hoverEnabled: true
            ToolTip.visible: visible && (hovered || activeFocus)
            ToolTip.text: "NekoTune"
            ToolTip.delay: 250
            Accessible.role: Accessible.Button
            Accessible.name: "NekoTune"
            onClicked: sidebar.shell.navigate("home")
            background: Rectangle {
                radius: Theme.glassRadiusSm + 2
                color: brandBtn.hovered ? Theme.accentHover : Theme.accentPrimary
                Behavior on color { ColorAnimation { duration: Theme.reducedMotion ? 0 : Theme.durationFast } }
            }
            contentItem: Glyph {
                anchors.centerIn: parent
                width: 20; height: 20; size: 20
                kind: "music"
                color: Theme.textOnAccent
            }
        }

        Rectangle { Layout.alignment: Qt.AlignHCenter; width: 24; height: 1; color: Theme.glassBorder }

        // Primary core navigation (excluding history)
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 6

            Repeater {
                model: sidebar.primaryPages
                delegate: RailButton {
                    required property var modelData
                    objectName: "nav_" + modelData.id
                    iconKind: sidebar.pageIcon(modelData)
                    tooltipText: sidebar.pageLabel(modelData)
                    current: !sidebar.shell.nowPlayingOpen && sidebar.shell.viewMode === modelData.id
                    onClicked: sidebar.shell.navigate(modelData.id)
                }
            }

            RailButton {
                objectName: "nav_queue"
                iconKind: "playlist"
                tooltipText: sidebar.t("playlists")
                current: !sidebar.shell.nowPlayingOpen && sidebar.shell.viewMode === "queue"
                onClicked: sidebar.openDefaultPlaylist()
            }

            RailButton {
                objectName: "nav_lyrics"
                iconKind: "lyrics"
                tooltipText: sidebar.t("now_playing")
                enabled: sidebar.shell.hasSong
                current: sidebar.shell.nowPlayingOpen || sidebar.shell.viewMode === "lyrics"
                onClicked: sidebar.shell.openNowPlaying()
            }
        }

        Rectangle {
            Layout.alignment: Qt.AlignHCenter
            width: 24; height: 1
            color: Theme.glassBorder
            visible: sidebar.extensionPages.length > 0
        }

        // Extension-contributed pages with tooltips
        Flickable {
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentWidth: width
            contentHeight: extColumn.implicitHeight
            boundsBehavior: Flickable.StopAtBounds

            ColumnLayout {
                id: extColumn
                width: parent.width
                spacing: 6
                Repeater {
                    model: sidebar.extensionPages
                    delegate: RailButton {
                        required property var modelData
                        objectName: "nav_" + modelData.id
                        iconKind: sidebar.pageIcon(modelData)
                        tooltipText: sidebar.pageLabel(modelData)
                        current: !sidebar.shell.nowPlayingOpen && sidebar.shell.viewMode === modelData.id
                        onClicked: sidebar.shell.navigate(modelData.id)
                    }
                }
            }
        }

        Rectangle { Layout.alignment: Qt.AlignHCenter; width: 24; height: 1; color: Theme.glassBorder }

        // Bottom utilities & connection status indicator
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 6
            Repeater {
                model: sidebar.utilityPages
                delegate: RailButton {
                    required property var modelData
                    objectName: modelData.debug ? "lyricsDebugNavigation" : "nav_" + modelData.id
                    iconKind: sidebar.pageIcon(modelData)
                    tooltipText: sidebar.pageLabel(modelData)
                    current: !sidebar.shell.nowPlayingOpen && sidebar.shell.viewMode === modelData.id
                    onClicked: sidebar.shell.navigate(modelData.id)
                }
            }

            Item {
                Layout.alignment: Qt.AlignHCenter
                implicitWidth: 28
                implicitHeight: 18
                HoverHandler { id: statusHover }
                ToolTip.visible: statusHover.hovered
                ToolTip.text: sidebar.t(sidebar.transport.connected ? "connected" : "desktop_disconnected")
                ToolTip.delay: 200
                Rectangle {
                    anchors.centerIn: parent
                    width: 8; height: 8; radius: 4
                    color: sidebar.transport.connected ? Theme.statusSuccess : Theme.statusError
                }
            }
        }
    }
}
