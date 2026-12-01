import QtQuick
import QtQuick.Controls
import QtQuick.Window

// The backend supplies one canonical artwork URL for this song.
// Render the local placeholder underneath the asynchronous image.
// Show the replacement only after Image.Ready to avoid empty/error frames.
// No-song state has its own artwork rather than reusing a stale URL.
// Component sizing follows its container without changing cover precedence.
Item {
    id: root

    property bool hasSong: false
    property string coverUrl: ""
    property string playbackState: "stopped"
    property real minimumDimension: 140
    property real maxDimension: 280
    property real decodeScale: Screen.devicePixelRatio
    property color lavenderColor: Theme.accentPrimary
    property color roseColor: Theme.accentSecondary

    readonly property bool isPlaying: playbackState === "playing"
    readonly property real artSize: Math.min(Math.min(parent.width, parent.height), root.maxDimension)

    CoverImage {
        anchors.centerIn: parent
        width: Math.max(root.minimumDimension, root.artSize)
        height: width
        radius: Theme.glassRadiusLg
        source: root.coverUrl
        hasSong: root.hasSong
        decodeScale: root.decodeScale
    }
}
