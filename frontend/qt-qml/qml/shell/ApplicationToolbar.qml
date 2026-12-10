pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../components"

Item {
    id: toolbar
    required property var shell
    readonly property var navidrome: shell && shell.app && shell.app.navidrome ? shell.app.navidrome : null
    readonly property bool onNavidrome: Boolean(shell && shell.viewMode === "navidrome" && !shell.nowPlayingOpen && navidrome && navidrome.configured)
    implicitHeight: 52
    function focusSearch() { search.forceActiveFocus(); search.selectAll() }
    function t(key) { return shell.translator.text(key, shell.translator.language) }
    function currentPageTitle() {
        const mode = shell && shell.viewMode ? shell.viewMode : "home"
        if (shell && shell.pages) {
            const page = shell.pages.find(item => item.id === mode)
            if (page) {
                return page.extensionId && shell.app && shell.app.extensions
                    ? shell.app.extensions.label(page.title || page.id, shell.translator.language)
                    : t(page.title)
            }
        }
        return t(mode)
    }

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 6
        anchors.rightMargin: 6
        spacing: 12

        Label {
            Layout.fillWidth: true
            text: toolbar.currentPageTitle()
            color: Theme.textPrimary
            font.pixelSize: Theme.fontSongTitle
            font.weight: Font.DemiBold
            elide: Text.ElideRight
            textFormat: Text.PlainText
        }

        // Pill frosted-glass search field with inline Ctrl+K badge
        Item {
            Layout.fillWidth: true
            Layout.maximumWidth: 340
            Layout.minimumWidth: 200
            implicitHeight: Math.max(36, Theme.controlMinHeight)

            InputField {
                id: search
                objectName: "globalLibrarySearch"
                anchors.fill: parent
                leftPadding: 34
                rightPadding: 64
                cornerRadius: Theme.radiusFull
                placeholderText: toolbar.t(toolbar.onNavidrome ? "navidrome_search_placeholder" : "desktop_search_library")
                Accessible.name: placeholderText
                text: toolbar.onNavidrome ? toolbar.navidrome.searchText : toolbar.shell.app.library.searchText
                enabled: toolbar.shell.transport.connected
                onTextEdited: {
                    if (toolbar.onNavidrome) {
                        toolbar.navidrome.closeDetail()
                        toolbar.navidrome.setActiveTab("search")
                        toolbar.navidrome.setSearchText(text)
                        toolbar.navidrome.search(text)
                    } else {
                        toolbar.shell.app.library.searchText = text
                        if (toolbar.shell.viewMode !== "library" || toolbar.shell.nowPlayingOpen) toolbar.shell.navigate("library")
                    }
                }
                onAccepted: {
                    if (toolbar.onNavidrome) {
                        toolbar.navidrome.closeDetail()
                        toolbar.navidrome.setActiveTab("search")
                        toolbar.navidrome.search(text)
                    } else {
                        toolbar.shell.navigate("library")
                        Qt.callLater(() => { const page = toolbar.shell.currentPage(); if (page) page.focusSearch() })
                    }
                }
            }
            Glyph {
                anchors.left: parent.left
                anchors.leftMargin: 12
                anchors.verticalCenter: parent.verticalCenter
                width: 15; height: 15; size: 15
                kind: "search"
                color: Theme.textMuted
            }
            Rectangle {
                anchors.right: parent.right
                anchors.rightMargin: 10
                anchors.verticalCenter: parent.verticalCenter
                width: kbdLabel.implicitWidth + 12
                height: 20
                radius: 6
                color: Theme.glassSurfaceHover
                border.color: Theme.glassBorder
                Label {
                    id: kbdLabel
                    anchors.centerIn: parent
                    text: "Ctrl+K"
                    color: Theme.textMuted
                    font.pixelSize: 10
                    font.family: Theme.fontFamilyMonospace
                }
            }
        }

        IconButton {
            kind: "plus"
            cornerRadius: Theme.radiusFull
            fillColor: Theme.glassSurface
            borderColor: Theme.glassBorder
            tooltipText: toolbar.t("import_music") + " · Ctrl+O"
            enabled: toolbar.shell.transport.connected
            onClicked: toolbar.shell.openImport("library", 0)
        }
    }
    Shortcut { sequence: "Ctrl+K"; enabled: !toolbar.shell.popupActive; onActivated: { search.forceActiveFocus(); search.selectAll() } }
}
