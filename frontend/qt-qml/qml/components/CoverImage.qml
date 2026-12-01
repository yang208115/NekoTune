import QtQuick
import QtQuick.Window

// Keep artwork geometry stable while a new canonical cover loads.
// An empty source immediately reveals the local fallback, never the previous song.
Rectangle {
    id: cover
    property url source: ""
    property bool hasSong: true
    property real decodeScale: Screen.devicePixelRatio
    property string imageObjectName: ""
    color: Theme.bgSurface
    radius: Theme.radiusSm
    clip: true
    SizedImage {
        anchors.fill: parent
        source: "qrc:/artwork/default-cover.png"
        decodeScale: cover.decodeScale
        fillMode: Image.PreserveAspectCrop
        mipmap: true
        visible: cover.hasSong
    }
    SizedImage {
        objectName: cover.imageObjectName
        anchors.fill: parent
        source: cover.hasSong ? cover.source : ""
        decodeScale: cover.decodeScale
        fillMode: Image.PreserveAspectCrop
        asynchronous: true
        mipmap: true
        visible: cover.hasSong && status === Image.Ready
    }
    Glyph {
        anchors.centerIn: parent
        width: Math.min(48, parent.width * 0.4)
        height: width
        size: width
        kind: "music"
        color: Theme.textMuted
        visible: !cover.hasSong
    }
    Rectangle {
        anchors.fill: parent
        radius: cover.radius
        color: "transparent"
        border.color: Theme.borderSubtle
    }
}
