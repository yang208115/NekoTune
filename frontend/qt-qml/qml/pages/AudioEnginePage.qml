pragma ComponentBehavior: Bound
import QtQuick
import "../components"

Item {
    id: page
    required property var shell
    required property var controllers
    required property var translator
    required property var transport
    signal importRequested(int playlistId)
    signal editRequested(var song)

    AudioEngineSettings {
        id: engineSettings
        anchors.fill: parent
        anchors.margins: 6
        anchors.bottomMargin: 4
        controller: page.controllers.playback || null
        audioOutput: page.controllers.audioOutput || null
        translator: page.translator
        connected: page.transport.connected
        Component.onCompleted: {
            if (page.shell && page.shell.audioEngineModule)
                activeModule = page.shell.audioEngineModule
        }
    }

    Connections {
        target: page.shell
        ignoreUnknownSignals: true
        function onAudioEngineModuleChanged() {
            if (page.shell && page.shell.audioEngineModule)
                engineSettings.activeModule = page.shell.audioEngineModule
        }
    }
}
