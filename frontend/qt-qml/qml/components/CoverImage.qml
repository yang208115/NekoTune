import QtQuick
import QtQuick.Effects
import QtQuick.Window

// Keep artwork geometry stable while a new canonical cover loads.
// An empty source immediately reveals the local fallback, never the previous song.
// Applies a smooth MultiEffect rounded-corner mask when hardware rendering is active.
Rectangle {
    id: cover
    property url source: ""
    property bool hasSong: true
    property real decodeScale: Screen.devicePixelRatio
    property string imageObjectName: ""
    color: Theme.glassSurface
    radius: Theme.glassRadiusSm
    clip: true

    layer.enabled: cover.radius > 0 && cover.width > 0 && cover.height > 0 && GraphicsInfo.api !== GraphicsInfo.Software
    layer.smooth: true
    layer.effect: MultiEffect {
        maskEnabled: true
        maskSource: coverMask
        maskThresholdMin: 0.5
        maskSpreadAtMin: 1.0
    }

    Rectangle {
        id: coverMask
        width: cover.width
        height: cover.height
        radius: cover.radius
        color: "white"
        visible: false
        layer.enabled: true
        layer.smooth: true
    }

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
        border.color: Theme.glassBorder
    }
}
