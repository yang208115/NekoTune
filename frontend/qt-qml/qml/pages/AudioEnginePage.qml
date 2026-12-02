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
        anchors.fill: parent
        anchors.margins: 6
        anchors.bottomMargin: 4
        controller: page.controllers.playback || null
        audioOutput: page.controllers.audioOutput || null
        translator: page.translator
        connected: page.transport.connected
    }
}
