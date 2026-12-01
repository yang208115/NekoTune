pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../components"

Rectangle {
    id: toolbar
    required property var shell
    implicitHeight: 56
    color: Theme.bgSurface
    function focusSearch() { search.forceActiveFocus(); search.selectAll() }
    function t(key) { return shell.translator.text(key, shell.translator.language) }
    Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.borderSubtle }
    RowLayout {
        anchors.fill: parent; anchors.leftMargin: 20; anchors.rightMargin: 20
        spacing: 16
        RowLayout {
            Layout.fillWidth: false
            Layout.preferredWidth: (toolbar.shell.width < 1200 ? Theme.sidebarWidthCompact : Theme.sidebarWidthWide) - 20
            Layout.maximumWidth: Layout.preferredWidth
            spacing: 10
            Glyph { Layout.preferredWidth: 24; Layout.preferredHeight: 24; size: 24; kind: "music"; color: Theme.accentPrimary }
            Label { text: "NekoTune"; color: Theme.textPrimary; font.pixelSize: 17; font.weight: Font.DemiBold }
            Item { Layout.fillWidth: true }
        }
        InputField {
            id: search
            objectName: "globalLibrarySearch"
            Layout.fillWidth: true; Layout.maximumWidth: 440
            placeholderText: toolbar.t("desktop_search_library")
            Accessible.name: placeholderText
            text: toolbar.shell.app.library.searchText
            enabled: toolbar.shell.transport.connected
            onTextEdited: {
                toolbar.shell.app.library.searchText = text
                if (toolbar.shell.viewMode !== "library" || toolbar.shell.nowPlayingOpen) toolbar.shell.navigate("library")
            }
            onAccepted: {
                toolbar.shell.navigate("library")
                Qt.callLater(() => { const page = toolbar.shell.currentPage(); if (page) page.focusSearch() })
            }
        }
        Label { text: "Ctrl+K"; color: Theme.textMuted; font.pixelSize: Theme.fontCaption }
        Item { Layout.fillWidth: true }
        IconButton {
            kind: "plus"; tooltipText: toolbar.t("import_music") + " · Ctrl+O"
            enabled: toolbar.shell.transport.connected
            onClicked: toolbar.shell.openImport("library", 0)
        }
    }
    Shortcut { sequence: "Ctrl+K"; enabled: !toolbar.shell.popupActive; onActivated: { search.forceActiveFocus(); search.selectAll() } }
}
