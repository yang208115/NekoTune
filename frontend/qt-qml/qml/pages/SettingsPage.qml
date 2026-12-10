pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import NekoTune 1.0
import "../components"

Item {
    id: page
    required property var shell
    required property var controllers
    required property var translator
    required property var transport
    property string category: "general"
    readonly property var extensions: controllers.extensions || null
    readonly property var settingsPages: extensions ? extensions.settingsPages : []
    readonly property bool appearance: shell.settingsSection === "appearance"
    readonly property var selected: settingsPages.find(item => item.id === shell.settingsSection) || ({})
    readonly property var categories: [
        {id: "general", title: "general_settings", icon: "settings"},
        {id: "library", title: "storage_title", icon: "music"},
        {id: "desktop", title: "window_modes", icon: "mini"},
        {id: "appearance", title: "appearance", icon: "extension"},
        {id: "ai", title: "ai_settings", icon: "edit"},
        {id: "navidrome", title: "navidrome", icon: "navidrome"}
    ]
    onSettingsPagesChanged: {
        if (shell && shell.settingsSection && shell.settingsSection !== "appearance" && !settingsPages.some(item => item.id === shell.settingsSection)) shell.settingsSection = ""
    }
    signal importRequested(int playlistId)
    signal editRequested(var song)
    function t(key) { return translator.text(key, translator.language) }
    function choose(id) {
        if (id === "appearance") shell.navigate("appearance")
        else {
            category = id
            shell.settingsSection = ""
        }
    }
    ColumnLayout {
        anchors.fill: parent; anchors.margins: 6; anchors.bottomMargin: 4
        spacing: 14
        PageHeading { Layout.fillWidth: true; title: page.t("settings"); subtitle: page.t("desktop_settings_hint") }
        RowLayout {
            Layout.fillWidth: true; Layout.fillHeight: true
            spacing: 14
            GlassCard {
                Layout.preferredWidth: 160; Layout.maximumWidth: 160; Layout.minimumWidth: 0
                Layout.fillWidth: false; Layout.fillHeight: true
                radius: Theme.glassRadiusMd
                ColumnLayout {
                    anchors.fill: parent; anchors.margins: 8
                    spacing: 4
                    Repeater {
                        model: page.categories
                        delegate: NavItem {
                            required property var modelData
                            Layout.fillWidth: true
                            objectName: "settingsCategory_" + modelData.id
                            text: page.t(modelData.title); iconKind: modelData.icon
                            current: page.appearance ? modelData.id === "appearance" : !page.selected.id && page.category === modelData.id
                            onClicked: page.choose(modelData.id)
                        }
                    }
                    Item { Layout.fillHeight: true }
                }
            }
            GlassCard {
                Layout.fillWidth: true; Layout.fillHeight: true; Layout.minimumWidth: 0
                radius: Theme.glassRadiusLg
                Item {
                    anchors.fill: parent; anchors.margins: 16
                    SettingsPanel {
                        anchors.fill: parent
                        visible: !page.selected.id && !page.appearance
                        section: page.category; showHeading: false
                        appearanceAvailable: Boolean(page.controllers.theme)
                        onAppearanceRequested: page.shell.navigate("appearance")
                        databasePath: page.shell.databasePath
                        client: page.controllers.settings; ai: page.controllers.ai
                        navidrome: page.controllers.navidrome || null
                        audioOutput: page.controllers.audioOutput || null
                        playback: page.controllers.playback || null
                        storage: page.controllers.storage || null
                        desktop: page.shell.desktop || null
                        windowModes: page.shell.windowModes || null
                        wallpaper: page.shell.wallpaper || null
                        themeController: page.controllers.theme || null
                        connected: page.transport.connected; translator: page.translator
                        extensionSettings: page.settingsPages.map(item => ({id: item.id, title: page.extensions.label(item.title, page.translator.language)}))
                        onExtensionSettingsRequested: id => page.shell.navigate(id)
                    }
                    Loader {
                        anchors.fill: parent
                        active: page.appearance && Boolean(page.controllers.theme)
                        sourceComponent: AppearancePanel {
                            controller: page.controllers.theme; translator: page.translator
                            wallpaper: page.shell.wallpaper || null
                        }
                    }
                    ColumnLayout {
                        anchors.fill: parent
                        visible: Boolean(page.selected.id)
                        spacing: 12
                        RowLayout {
                            Layout.fillWidth: true
                            IconButton {
                                objectName: "settingsBackButton"
                                kind: "return"; tooltipText: page.t("settings")
                                onClicked: page.shell.navigate("settings")
                            }
                            Label {
                                objectName: "settingsSubpageTitle"
                                Layout.fillWidth: true
                                text: page.extensions ? page.extensions.label(page.selected.title || "", page.translator.language) : ""
                                color: Theme.textPrimary; font.pixelSize: Theme.fontDialogTitle
                                textFormat: Text.PlainText; elide: Text.ElideRight
                            }
                        }
                        ExtensionView {
                            id: extension
                            Layout.fillWidth: true; Layout.fillHeight: true
                            descriptor: page.selected
                            controllers: page.controllers; translator: page.translator; hostWindow: page.shell
                        }
                        Label { Layout.fillWidth: true; visible: extension.error !== ""; text: extension.error; color: Theme.statusError; wrapMode: Text.Wrap; textFormat: Text.PlainText }
                    }
                }
            }
        }
    }
}
