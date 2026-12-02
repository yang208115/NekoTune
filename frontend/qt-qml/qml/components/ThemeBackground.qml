pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Effects

Item {
    id: root
    objectName: "themeBackground"
    readonly property bool loading: backdrop.status === Image.Loading
    required property var controllers
    required property var translator
    required property var hostWindow
    readonly property var themeController: controllers.theme || null
    readonly property var config: themeController ? themeController.background : ({})
    readonly property string dynamicCoverUrl: root.hostWindow && root.hostWindow.song && root.hostWindow.song.cover_url
        ? String(root.hostWindow.song.cover_url) : ""
    readonly property bool hasStaticBackdrop: Boolean(root.config && root.config.source)
    clip: true

    // Dynamic ambient glow layer when no custom slot or static image backdrop overrides it.
    Item {
        id: ambientLayer
        anchors.fill: parent
        visible: !custom.ready && (!root.hasStaticBackdrop || backdrop.status === Image.Error) && Theme.ambientGlow
        opacity: visible ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: Theme.reducedMotion ? 0 : Theme.durationSmooth } }

        // True radial gradients via Canvas (only shown when cover blur is inactive).
        Canvas {
            id: fallbackGlow
            anchors.fill: parent
            visible: !dynamicBlur.active
            readonly property color glowA: Theme.accentGlow
            readonly property color glowB: Theme.roseGlow
            readonly property bool dark: Theme.isDark
            onWidthChanged: requestPaint()
            onHeightChanged: requestPaint()
            onGlowAChanged: requestPaint()
            onGlowBChanged: requestPaint()
            onDarkChanged: requestPaint()
            onPaint: {
                const ctx = getContext("2d")
                ctx.reset()
                if (width <= 0 || height <= 0) return

                const r1 = Math.max(width, height) * 0.65
                const g1 = ctx.createRadialGradient(width * 0.18, height * 0.15, 0, width * 0.18, height * 0.15, r1)
                g1.addColorStop(0, Qt.rgba(glowA.r, glowA.g, glowA.b, dark ? 0.24 : 0.18).toString())
                g1.addColorStop(1, "rgba(0,0,0,0)")
                ctx.fillStyle = g1
                ctx.fillRect(0, 0, width, height)

                const r2 = Math.max(width, height) * 0.60
                const g2 = ctx.createRadialGradient(width * 0.84, height * 0.85, 0, width * 0.84, height * 0.85, r2)
                g2.addColorStop(0, Qt.rgba(glowB.r, glowB.g, glowB.b, dark ? 0.20 : 0.14).toString())
                g2.addColorStop(1, "rgba(0,0,0,0)")
                ctx.fillStyle = g2
                ctx.fillRect(0, 0, width, height)
            }
        }

        // Single-pass small-decode cover blur scaled slightly so text/details dissolve into smooth color clouds.
        Image {
            id: dynamicCover
            anchors.fill: parent
            source: ambientLayer.visible ? root.dynamicCoverUrl : ""
            sourceSize: Qt.size(160, 160)
            asynchronous: true
            cache: true
            fillMode: Image.PreserveAspectCrop
            visible: false
        }
        Loader {
            id: dynamicBlur
            anchors.fill: parent
            active: ambientLayer.visible && GraphicsInfo.api !== GraphicsInfo.Software && dynamicCover.status === Image.Ready
            opacity: active ? (Theme.transparentWindow ? 0.50 : 0.68) : 0
            Behavior on opacity { NumberAnimation { duration: Theme.reducedMotion ? 0 : Theme.durationSmooth } }
            sourceComponent: MultiEffect {
                source: dynamicCover
                scale: 1.38
                blurEnabled: true
                blur: 1.0
                blurMax: 64
                saturation: 0.45
                brightness: Theme.isDark ? -0.14 : 0.10
                autoPaddingEnabled: false
            }
        }
        Rectangle {
            anchors.fill: parent
            visible: dynamicBlur.active
            color: Theme.bgCanvas
            opacity: Theme.transparentWindow ? (Theme.isDark ? 0.42 : 0.55) : (Theme.isDark ? 0.48 : 0.66)
        }
    }

    Item {
        anchors.fill: parent
        visible: !custom.ready
        opacity: root.config.opacity === undefined ? 1 : root.config.opacity
        SizedImage {
            id: backdrop; anchors.fill: parent
            objectName: "themeStaticBackgroundImage"
            source: root.visible && !custom.ready && root.width > 0 && root.height > 0 ? root.config.source || "" : ""
            asynchronous: true
            cache: false
            fillMode: Image.PreserveAspectCrop
            visible: !effect.active
        }
        Loader {
            id: effect; anchors.fill: parent
            objectName: "themeStaticBackgroundEffect"
            active: GraphicsInfo.api !== GraphicsInfo.Software && backdrop.status === Image.Ready && (root.config.blur || 0) > 0
            sourceComponent: MultiEffect { source: backdrop; blurEnabled: true; blur: root.config.blur || 0; blurMax: 32; autoPaddingEnabled: false }
        }
        Rectangle {
            objectName: "themeStaticBackgroundOverlay"
            anchors.fill: parent
            visible: backdrop.status === Image.Ready
            color: root.config.overlayColor || Theme.bgCanvas
            opacity: root.config.overlayOpacity === undefined ? 0.65 : root.config.overlayOpacity
        }
    }
    ThemeSlot {
        id: custom; anchors.fill: parent
        active: root.visible
        themeDescriptor: root.themeController ? root.themeController.uiSlots.background || ({}) : ({})
        controllers: root.controllers; translator: root.translator; hostWindow: root.hostWindow
    }
}
