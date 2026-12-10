pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import "../components"
import "../components/LyricTiming.js" as Timing

Item {
    id: root
    objectName: "flyingLyricsWallpaper"
    required property var wallpaper
    readonly property var controller: wallpaper && wallpaper.wallpaperData ? wallpaper.wallpaperData.flyingLyrics : null
    readonly property bool compact: width < 920 || height < 640
    // The wallpaper covers the full screen, including space reserved by desktop panels.
    readonly property real desktopPanelHeight: wallpaper && wallpaper.screen
        ? Math.max(0, wallpaper.screen.height - wallpaper.screen.desktopAvailableHeight) : 0
    readonly property color accentTint: {
        const dominant = wallpaper && wallpaper.wallpaperData ? wallpaper.wallpaperData.dominantColor : undefined
        return dominant && dominant.a > 0 ? dominant : Theme.accentPrimary
    }
    readonly property color highlightColor: Theme.accentPrimary
    readonly property color currentWordColor: Qt.lighter(Theme.accentPrimary, 1.32)
    readonly property color activeGlowColor: Qt.rgba(Theme.accentPrimary.r, Theme.accentPrimary.g, Theme.accentPrimary.b, 0.72)
    readonly property color activeOutlineColor: "#e6120d1c"
    readonly property color driftingColor: "#f0ecf8"
    readonly property color driftingOutlineColor: "#99120d1c"
    readonly property bool wordAnimAllowed: !Theme.reducedMotion && root.wallpaper.preferences.intensity > 0
    readonly property string primaryParticleHex: colorToHex(accentTint)
    readonly property string secondaryParticleHex: colorToHex(Theme.accentSecondary)
    readonly property string placeholderText: !wallpaper.connected ? wallpaper.t("tray_disconnected")
        : !wallpaper.hasSong ? wallpaper.t("no_track_selected")
        : controller && controller.hasSyncedLyrics ? wallpaper.t("lyrics_waiting_line")
        : controller && controller.unsyncedPreview ? controller.unsyncedPreview + " · " + wallpaper.t("lyrics_unsynced")
        : controller && controller.lyricsState === "error" ? wallpaper.t("compact_lyrics_error")
        : controller && ["loading", "searching", "waiting_metadata"].indexOf(controller.lyricsState) >= 0 ? wallpaper.t("lyrics_loading")
        : wallpaper.t("lyrics_not_found")

    function colorToHex(c) {
        const r = Math.max(0, Math.min(255, Math.round((c ? c.r : 1) * 255)))
        const g = Math.max(0, Math.min(255, Math.round((c ? c.g : 1) * 255)))
        const b = Math.max(0, Math.min(255, Math.round((c ? c.b : 1) * 255)))
        return r.toString(16).padStart(2, "0") + g.toString(16).padStart(2, "0") + b.toString(16).padStart(2, "0")
    }

    function syncController() {
        if (!controller)
            return
        controller.viewportWidth = Math.max(1, lyricStage.width)
        controller.viewportHeight = Math.max(1, lyricStage.height)
        controller.reducedMotion = Theme.reducedMotion
        controller.active = root.visible
    }

    onVisibleChanged: syncController()
    Component.onCompleted: syncController()
    Component.onDestruction: {
        if (controller)
            controller.active = false
    }

    Connections {
        target: Theme
        function onReducedMotionChanged() {
            if (root.controller)
                root.controller.reducedMotion = Theme.reducedMotion
        }
    }

    // Subtle atmospheric color wash (pure software-compatible gradient, zero shaders).
    Rectangle {
        anchors.fill: parent
        visible: !root.wallpaper.transparentOverlay || root.wallpaper.preferences.coverBackground
        opacity: root.wallpaper.preferences.coverBackground ? 0.22 : 0.34
        gradient: Gradient {
            GradientStop { position: 0.0; color: Qt.rgba(root.accentTint.r, root.accentTint.g, root.accentTint.b, 0.36) }
            GradientStop { position: 0.65; color: Qt.rgba(root.accentTint.r, root.accentTint.g, root.accentTint.b, 0.08) }
            GradientStop { position: 1.0; color: "transparent" }
        }
    }

    // Ambient floating bokeh particles driven by pre-generated radial gradient textures.
    Item {
        id: particleLayer
        objectName: "flyingAmbientParticles"
        anchors.fill: parent
        clip: true
        Repeater {
            model: root.controller ? root.controller.particlesModel : null
            delegate: Image {
                required property real posX
                required property real posY
                required property real particleSize
                required property real particleOpacity
                required property real tintMix
                x: posX - width * 0.5
                y: posY - height * 0.5
                width: Math.max(8, particleSize)
                height: width
                opacity: particleOpacity
                source: "image://wallpaper-blur/particle/" + (tintMix < 0.5 ? root.primaryParticleHex : root.secondaryParticleHex)
                asynchronous: false
                cache: true
                smooth: true
            }
        }
    }

    // Main flying lyrics stage occupying the upper/center canvas above the track card.
    Item {
        id: lyricStage
        objectName: "wallpaperLyrics"
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.bottom: trackCard.top
        anchors.leftMargin: root.compact ? 24 : 48
        anchors.rightMargin: root.compact ? 24 : 48
        anchors.topMargin: root.compact ? 20 : 36
        anchors.bottomMargin: root.compact ? 16 : 24
        clip: true
        visible: root.wallpaper.preferences.lyrics

        readonly property int activeIndex: root.controller ? root.controller.activeIndex : -1
        readonly property string songIdentity: root.controller ? root.controller.songIdentity : ""
        readonly property bool running: root.controller ? root.controller.timerRunning : false
        readonly property real position: root.wallpaper.playback.position
        readonly property real shownPosition: root.controller ? root.controller.shownPosition : root.wallpaper.playback.position
        readonly property real playbackRate: root.wallpaper.playback.playbackRate

        onWidthChanged: if (root.controller) root.controller.viewportWidth = Math.max(1, width)
        onHeightChanged: if (root.controller) root.controller.viewportHeight = Math.max(1, height)

        // Centered placeholder when waiting for synced lines or when track has no synced lyrics.
        Item {
            anchors.centerIn: parent
            width: Math.min(parent.width - 32, 920)
            height: placeholderMain.implicitHeight
            visible: root.controller && root.controller.visibleLyricCount === 0
            opacity: root.controller ? root.controller.trackTransition * 0.85 : 0.85

            Text {
                x: 2; y: 3
                width: parent.width
                text: root.placeholderText
                textFormat: Text.PlainText
                font.family: Theme.fontFamily
                font.pixelSize: root.compact ? 22 : 30
                font.weight: Font.Medium
                color: "#55000000"
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
            }
            Text {
                id: placeholderMain
                width: parent.width
                text: root.placeholderText
                textFormat: Text.PlainText
                font.family: Theme.fontFamily
                font.pixelSize: root.compact ? 22 : 30
                font.weight: Font.Medium
                color: Theme.textSecondary
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
            }
        }

        // Flying & drifting lyric delegates (capped at <= 12 in C++ controller).
        Repeater {
            id: flyingRepeater
            objectName: "flyingLyricsRepeater"
            model: root.controller ? root.controller.lyricsModel : null
            delegate: Item {
                id: lyricItem
                required property var lyricId
                required property string text
                required property string secondaryText
                required property var words
                required property bool hasWords
                required property real posX
                required property real posY
                required property real itemOpacity
                required property real itemScale
                required property real itemRotation
                required property bool isActive
                required property string phase
                objectName: isActive ? "flyingActiveLyricItem" : "flyingDriftingLyricItem"

                readonly property int mainPixelSize: root.compact ? (isActive ? 30 : 24) : (isActive ? 46 : 34)
                readonly property int subPixelSize: root.compact ? (isActive ? 17 : 14) : (isActive ? 24 : 18)
                readonly property int activeWordIndex: isActive && hasWords ? Timing.wordIndex(words, lyricStage.shownPosition) : -1
                readonly property real primaryHeight: hasWords ? wordFlow.height : primaryMain.implicitHeight

                width: Math.min(lyricStage.width * 0.86, 1080)
                height: primaryHeight + (secondaryText.length > 0 ? secondaryMain.implicitHeight + 10 : 0)
                x: posX - width * 0.5
                y: posY - height * 0.5
                z: isActive ? 10 : 1
                opacity: itemOpacity
                scale: itemScale
                rotation: itemRotation
                transformOrigin: Item.Center

                // Word-by-word progressive reveal (both KRC and tokenized LRC) with high-contrast outline + glow.
                Flow {
                    id: wordFlow
                    objectName: "flyingWordFlow"
                    visible: lyricItem.hasWords
                    readonly property real unwrappedWidth: {
                        let total = 0
                        for (const child of children) {
                            if (child !== wordRepeater) total += child.width
                        }
                        return total
                    }
                    width: Math.max(1, Math.min(lyricItem.width, Math.ceil(unwrappedWidth)))
                    height: childrenRect.height
                    anchors.horizontalCenter: parent.horizontalCenter
                    spacing: 0

                    Repeater {
                        id: wordRepeater
                        model: lyricItem.words
                        delegate: Item {
                            id: wordItem
                            required property var modelData
                            required property int index
                            objectName: "flyingWord_" + index
                            readonly property real wordStart: Number(modelData.time_ms || 0)
                            readonly property bool appeared: !lyricItem.isActive || lyricStage.shownPosition >= wordStart
                            readonly property real progress: lyricItem.isActive
                                ? Timing.wordProgress(modelData, lyricStage.shownPosition) : 1
                            readonly property bool isCurrentWord: lyricItem.isActive && index === lyricItem.activeWordIndex

                            width: baseWord.implicitWidth
                            height: Math.ceil(baseWord.implicitHeight * 1.28)
                            opacity: wordItem.appeared ? 1.0 : 0.0
                            scale: !wordItem.appeared ? 0.68 : (wordItem.isCurrentWord && root.wordAnimAllowed ? 1.12 : 1.0)
                            transformOrigin: Item.Center

                            Behavior on opacity {
                                NumberAnimation {
                                    duration: root.wordAnimAllowed ? 150 : 0
                                    easing.type: Easing.OutCubic
                                }
                            }
                            Behavior on scale {
                                NumberAnimation {
                                    duration: root.wordAnimAllowed ? 200 : 0
                                    easing.type: Easing.OutBack
                                }
                            }

                            transform: Translate {
                                y: !wordItem.appeared ? 12 : (wordItem.isCurrentWord && root.wordAnimAllowed ? -4 : 0)
                                Behavior on y {
                                    NumberAnimation {
                                        duration: root.wordAnimAllowed ? 180 : 0
                                        easing.type: Easing.OutCubic
                                    }
                                }
                            }

                            // Soft drop shadow.
                            Text {
                                x: 2
                                anchors.verticalCenter: parent.verticalCenter
                                anchors.verticalCenterOffset: 4
                                text: wordItem.modelData.text
                                textFormat: Text.PlainText
                                font.family: Theme.fontFamily
                                font.pixelSize: lyricItem.mainPixelSize
                                font.weight: lyricItem.isActive ? Font.Bold : Font.Medium
                                color: lyricItem.isActive ? "#66000000" : "#44000000"
                            }
                            // Active-word outer glow halo.
                            Text {
                                objectName: "flyingWordGlow_" + wordItem.index
                                visible: wordItem.isCurrentWord
                                anchors.verticalCenter: parent.verticalCenter
                                text: wordItem.modelData.text
                                textFormat: Text.PlainText
                                font.family: Theme.fontFamily
                                font.pixelSize: lyricItem.mainPixelSize
                                font.weight: lyricItem.isActive ? Font.Bold : Font.Medium
                                style: Text.Outline
                                styleColor: root.activeGlowColor
                                color: root.activeGlowColor
                                scale: 1.06
                                opacity: 0.85
                            }
                            // Appeared / drifting word body with high-contrast outline.
                            Text {
                                id: baseWord
                                anchors.verticalCenter: parent.verticalCenter
                                text: wordItem.modelData.text
                                textFormat: Text.PlainText
                                font.family: Theme.fontFamily
                                font.pixelSize: lyricItem.mainPixelSize
                                font.weight: lyricItem.isActive ? Font.Bold : Font.Medium
                                style: Text.Outline
                                styleColor: lyricItem.isActive ? root.activeOutlineColor : root.driftingOutlineColor
                                color: lyricItem.isActive ? root.highlightColor : root.driftingColor
                            }
                            // Bright karaoke reveal sweep on the active word.
                            Item {
                                id: revealClip
                                objectName: "flyingWordReveal_" + wordItem.index
                                visible: wordItem.isCurrentWord && wordItem.progress > 0
                                y: -4
                                width: wordItem.width * wordItem.progress
                                height: wordItem.height + 8
                                clip: true

                                Text {
                                    objectName: "flyingWordHighlightText_" + wordItem.index
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: wordItem.modelData.text
                                    textFormat: Text.PlainText
                                    font.family: Theme.fontFamily
                                    font.pixelSize: lyricItem.mainPixelSize
                                    font.weight: lyricItem.isActive ? Font.Bold : Font.Medium
                                    style: Text.Outline
                                    styleColor: root.activeOutlineColor
                                    color: root.currentWordColor
                                }
                            }
                        }
                    }
                }

                // Plain text fallback (used only when words list is empty).
                Text {
                    visible: !lyricItem.hasWords
                    x: 2; y: 4
                    width: parent.width
                    text: lyricItem.text
                    textFormat: Text.PlainText
                    font.family: Theme.fontFamily
                    font.pixelSize: lyricItem.mainPixelSize
                    font.weight: lyricItem.isActive ? Font.Bold : Font.Medium
                    color: lyricItem.isActive ? "#66000000" : "#44000000"
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                }
                Text {
                    visible: !lyricItem.hasWords && lyricItem.isActive
                    width: parent.width
                    text: lyricItem.text
                    textFormat: Text.PlainText
                    font.family: Theme.fontFamily
                    font.pixelSize: lyricItem.mainPixelSize
                    font.weight: lyricItem.isActive ? Font.Bold : Font.Medium
                    style: Text.Outline
                    styleColor: root.activeGlowColor
                    color: root.activeGlowColor
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    opacity: 0.85
                }
                Text {
                    id: primaryMain
                    objectName: "flyingPlainPrimary"
                    visible: !lyricItem.hasWords
                    width: parent.width
                    text: lyricItem.text
                    textFormat: Text.PlainText
                    font.family: Theme.fontFamily
                    font.pixelSize: lyricItem.mainPixelSize
                    font.weight: lyricItem.isActive ? Font.Bold : Font.Medium
                    style: Text.Outline
                    styleColor: lyricItem.isActive ? root.activeOutlineColor : root.driftingOutlineColor
                    color: lyricItem.isActive ? root.highlightColor : root.driftingColor
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                }

                // Bilingual merged secondary line (e.g., translation / romaji).
                Text {
                    visible: lyricItem.secondaryText.length > 0
                    x: 1; y: lyricItem.primaryHeight + 12
                    width: parent.width
                    text: lyricItem.secondaryText
                    textFormat: Text.PlainText
                    font.family: Theme.fontFamily
                    font.pixelSize: lyricItem.subPixelSize
                    font.weight: Font.Normal
                    color: "#66000000"
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                }
                Text {
                    id: secondaryMain
                    visible: lyricItem.secondaryText.length > 0
                    y: lyricItem.primaryHeight + 10
                    width: parent.width
                    text: lyricItem.secondaryText
                    textFormat: Text.PlainText
                    font.family: Theme.fontFamily
                    font.pixelSize: lyricItem.subPixelSize
                    font.weight: Font.Normal
                    style: Text.Outline
                    styleColor: "#b0120d1c"
                    color: lyricItem.isActive ? "#f5f1fa" : root.driftingColor
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                }
            }
        }

        // Subtle next-line cue pinned at bottom of the stage when enabled.
        Text {
            id: nextPreview
            objectName: "flyingNextLinePreview"
            anchors.bottom: parent.bottom
            anchors.horizontalCenter: parent.horizontalCenter
            width: Math.min(parent.width - 32, 860)
            visible: root.wallpaper.preferences.nextLine && text.length > 0
            text: root.controller ? root.controller.nextLineText : ""
            textFormat: Text.PlainText
            font.family: Theme.fontFamily
            font.pixelSize: root.compact ? 15 : 18
            style: Text.Outline
            styleColor: "#b0120d1c"
            color: "#e6e0f0"
            horizontalAlignment: Text.AlignHCenter
            elide: Text.ElideRight
            opacity: 0.85
        }
    }

    // Crisp compact track card anchored at the bottom.
    Rectangle {
        id: trackCard
        objectName: "flyingTrackCard"
        anchors.bottom: parent.bottom
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottomMargin: root.desktopPanelHeight + (root.compact ? 20 : 32)
        width: Math.min(parent.width - (root.compact ? 32 : 80), 660)
        height: cardContent.implicitHeight + 28
        radius: Theme.radiusLg
        color: Theme.bgSurface
        border.color: Theme.borderSubtle
        border.width: 1
        opacity: root.controller ? root.controller.trackTransition : 1.0

        RowLayout {
            id: cardContent
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            anchors.leftMargin: 18
            anchors.rightMargin: 20
            spacing: 18

            AlbumArt {
                readonly property real artEdge: root.compact ? 76 : 92
                Layout.preferredWidth: artEdge
                Layout.preferredHeight: artEdge
                minimumDimension: artEdge
                maxDimension: artEdge
                decodeScale: root.wallpaper.screen.devicePixelRatio
                hasSong: root.wallpaper.hasSong
                coverUrl: root.wallpaper.song.cover_url || ""
                playbackState: root.wallpaper.playback.state
            }

            WallpaperTrackInfo {
                Layout.fillWidth: true
                wallpaper: root.wallpaper
                titleSize: root.compact ? 18 : 22
            }
        }
    }
}
