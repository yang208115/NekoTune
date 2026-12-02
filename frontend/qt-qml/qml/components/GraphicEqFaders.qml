pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: root
    required property var bands
    property bool compact: false
    property bool frameless: false
    property int sampleRate: 48000
    property int selectedBand: -1
    property int draggingIndex: -1

    signal faderPressed(int index)
    signal faderMoved(int index, real gainDb)
    signal faderReleased(int index, bool cancelled)
    signal faderResetRequested(int index)

    implicitHeight: 240
    radius: frameless ? 0 : Theme.glassRadiusMd
    color: frameless ? "transparent" : Qt.rgba(0.05, 0.05, 0.08, Theme.isDark ? 0.48 : 0.04)
    border.width: frameless ? 0 : 1
    border.color: frameless ? "transparent" : Theme.glassBorder

    function shortFreq(hz) {
        const n = Number(hz)
        if (!Number.isFinite(n)) return ""
        if (n >= 1000) {
            const k = n / 1000
            return (Math.abs(k - Math.round(k)) < 0.05 ? String(Math.round(k)) : k.toFixed(1)) + "k"
        }
        return String(Math.round(n))
    }

    function formatReadout(db) {
        const n = Number(db || 0)
        const r = Math.round(n * 10) / 10
        const safe = (Object.is(r, -0) || r === 0) ? 0 : r
        return (safe > 0 ? "+" : "") + safe.toFixed(1)
    }

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 10
        anchors.rightMargin: 10
        anchors.topMargin: 10
        anchors.bottomMargin: 8
        spacing: 6

        // Left dB scale aligned with fader track height (top readout 18 + spacing 4 = 22, bottom label 16 + spacing 4 = 20)
        Item {
            Layout.preferredWidth: 32
            Layout.fillHeight: true

            Item {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                anchors.topMargin: 22
                anchors.bottomMargin: 20 + (root.compact ? 10 : 0)

                Repeater {
                    model: [
                        {label: "+12", ratio: 0.0},
                        {label: "+6", ratio: 0.25},
                        {label: "0", ratio: 0.5},
                        {label: "-6", ratio: 0.75},
                        {label: "-12", ratio: 1.0}
                    ]
                    delegate: Label {
                        required property var modelData
                        anchors.right: parent.right
                        y: 7 + modelData.ratio * Math.max(1, parent.height - 14) - height / 2
                        text: modelData.label
                        textFormat: Text.PlainText
                        font.pixelSize: Math.max(9, Theme.fontCaption - 1)
                        font.family: Theme.fontFamilyMonospace
                        color: modelData.label === "0" ? Theme.textSecondary : Theme.textMuted
                        opacity: modelData.label === "0" ? 0.9 : 0.65
                    }
                }
            }
        }

        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true

            // Subtle horizontal reference gridlines (+12, +6, 0, -6, -12) across the fader bank
            Item {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                anchors.topMargin: 22
                anchors.bottomMargin: 20 + (root.compact ? 10 : 0)

                Repeater {
                    model: [0.0, 0.25, 0.5, 0.75, 1.0]
                    delegate: Rectangle {
                        required property real modelData
                        anchors.left: parent.left
                        anchors.right: parent.right
                        y: 7 + modelData * Math.max(1, parent.height - 14)
                        height: 1
                        color: modelData === 0.5 ? Theme.textSecondary : Theme.glassBorder
                        opacity: modelData === 0.5 ? 0.40 : 0.25
                    }
                }
            }

            // 10-band full-width mode (integer model prevents delegate destruction during gain edits)
            RowLayout {
                anchors.fill: parent
                visible: !root.compact
                spacing: 4

                Repeater {
                    model: !root.compact ? (root.bands ? root.bands.length : 0) : 0
                    delegate: FaderColumn {
                        required property int index
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        bandIndex: index
                    }
                }
            }

            // 31-band horizontally scrollable mode (integer model prevents delegate destruction)
            Flickable {
                id: faderFlick
                anchors.fill: parent
                visible: root.compact
                clip: true
                contentWidth: Math.max(width, (root.bands ? root.bands.length : 0) * 32)
                contentHeight: height
                flickableDirection: Flickable.HorizontalFlick
                interactive: root.draggingIndex < 0
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.horizontal: ScrollBar {
                    policy: faderFlick.contentWidth > faderFlick.width ? ScrollBar.AsNeeded : ScrollBar.AlwaysOff
                }

                Row {
                    height: faderFlick.height - (faderFlick.contentWidth > faderFlick.width ? 10 : 0)
                    spacing: 2

                    Repeater {
                        model: root.compact ? (root.bands ? root.bands.length : 0) : 0
                        delegate: FaderColumn {
                            required property int index
                            width: Math.max(30, Math.floor((faderFlick.width - Math.max(0, (root.bands ? root.bands.length : 1) - 1) * 2) / Math.max(1, (root.bands ? root.bands.length : 1))))
                            height: parent.height
                            bandIndex: index
                        }
                    }
                }
            }
        }
    }

    component FaderColumn: Item {
        id: col
        required property int bandIndex

        readonly property var band: (root.bands && bandIndex >= 0 && bandIndex < root.bands.length) ? root.bands[bandIndex] : null
        readonly property real freq: Number(band && band.frequency_hz !== undefined ? band.frequency_hz : 1000)
        readonly property real gain: Number(band && band.gain_db !== undefined ? band.gain_db : 0)
        readonly property bool nonZero: Math.abs(gain) > 0.05
        readonly property bool bandSupported: freq * 2 < (root.sampleRate || 48000)
        readonly property bool active: root.selectedBand === bandIndex || faderMouse.containsMouse || faderMouse.pressed

        objectName: "graphicEqFader_" + bandIndex
        opacity: (band && band.enabled === false) || !bandSupported ? 0.42 : 1.0

        Accessible.role: Accessible.Slider
        Accessible.name: root.shortFreq(freq) + " Hz"

        // Subtle column highlight on hover/drag
        Rectangle {
            anchors.fill: parent
            anchors.topMargin: -2
            anchors.bottomMargin: -2
            radius: 8
            color: col.active ? Qt.rgba(1, 1, 1, Theme.isDark ? 0.055 : 0.35) : "transparent"
            Behavior on color { ColorAnimation { duration: Theme.reducedMotion ? 0 : 100 } }
        }

        ColumnLayout {
            anchors.fill: parent
            spacing: 4

            Label {
                Layout.fillWidth: true
                Layout.preferredHeight: 18
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
                text: root.formatReadout(col.gain)
                textFormat: Text.PlainText
                font.pixelSize: Math.max(9, Theme.fontCaption - 1)
                font.family: Theme.fontFamilyMonospace
                font.weight: col.nonZero ? Font.DemiBold : Font.Normal
                color: col.nonZero ? Theme.accentPrimary : Theme.textMuted
                opacity: col.nonZero || col.active ? 1.0 : 0.45
            }

            Item {
                id: trackArea
                Layout.fillWidth: true
                Layout.fillHeight: true

                readonly property real capW: root.compact ? 14 : 18
                readonly property real capH: 10
                readonly property real pad: 7
                readonly property real usable: Math.max(1, height - pad * 2)
                readonly property real norm: (12 - Math.max(-12, Math.min(12, col.gain))) / 24
                readonly property real thumbY: pad + norm * usable
                readonly property real zeroY: pad + 0.5 * usable

                // Recessed fader slot rail
                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter
                    y: trackArea.pad
                    width: 4
                    height: trackArea.usable
                    radius: 2
                    color: Qt.rgba(Theme.textPrimary.r, Theme.textPrimary.g, Theme.textPrimary.b, Theme.isDark ? 0.13 : 0.15)
                }

                // Soft accent glow around active bar
                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: 8
                    radius: 4
                    y: Math.min(trackArea.thumbY, trackArea.zeroY)
                    height: Math.abs(trackArea.thumbY - trackArea.zeroY)
                    color: Theme.accentPrimary
                    opacity: col.nonZero ? 0.22 : 0.0
                }

                // Bidirectional center-zero solid accent bar
                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: 4
                    radius: 2
                    y: Math.min(trackArea.thumbY, trackArea.zeroY)
                    height: Math.abs(trackArea.thumbY - trackArea.zeroY)
                    color: Theme.accentPrimary
                }

                // Studio hardware pill fader cap
                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter
                    y: trackArea.thumbY - height / 2
                    width: col.active ? trackArea.capW + 2 : trackArea.capW
                    height: col.active ? trackArea.capH + 1 : trackArea.capH
                    radius: height / 2
                    color: col.active ? Theme.accentPrimary : Theme.bgRaised
                    border.width: 1.5
                    border.color: col.active ? Theme.textOnAccent
                                : col.nonZero ? Theme.accentPrimary
                                : Theme.borderControl

                    Rectangle {
                        anchors.centerIn: parent
                        width: Math.max(4, parent.width - 8)
                        height: 1.5
                        radius: 1
                        color: col.active ? Theme.textOnAccent : Theme.textSecondary
                        opacity: col.active ? 0.9 : 0.55
                    }

                    Behavior on width { NumberAnimation { duration: Theme.reducedMotion ? 0 : 80 } }
                    Behavior on height { NumberAnimation { duration: Theme.reducedMotion ? 0 : 80 } }
                }

                MouseArea {
                    id: faderMouse
                    objectName: "graphicEqFaderHit_" + col.bandIndex
                    anchors.fill: parent
                    hoverEnabled: true
                    preventStealing: true
                    cursorShape: Qt.SizeVerCursor

                    property real pressY: 0
                    property real startGain: 0
                    property bool moved: false
                    property bool doubleClickHandled: false

                    function emitGainAt(mouseY, modifiers) {
                        const shiftHeld = Boolean(modifiers & Qt.ShiftModifier)
                        let rawGain
                        if (shiftHeld) {
                            const deltaDb = -(mouseY - pressY) / trackArea.usable * 24 * 0.25
                            rawGain = startGain + deltaDb
                        } else {
                            const frac = Math.max(0, Math.min(1, (mouseY - trackArea.pad) / trackArea.usable))
                            rawGain = 12 - frac * 24
                            if (Math.abs(rawGain) < 0.25)
                                rawGain = 0
                        }
                        const clamped = Math.max(-12, Math.min(12, Math.round(rawGain * 10) / 10))
                        root.faderMoved(col.bandIndex, clamped === 0 ? 0 : clamped)
                    }

                    onPressed: mouse => {
                        doubleClickHandled = false
                        pressY = mouse.y
                        startGain = col.gain
                        moved = false
                        root.draggingIndex = col.bandIndex
                        root.faderPressed(col.bandIndex)
                    }
                    onPositionChanged: mouse => {
                        if (!pressed) return
                        if (!moved && Math.abs(mouse.y - pressY) < 2)
                            return
                        moved = true
                        emitGainAt(mouse.y, mouse.modifiers)
                    }
                    onReleased: mouse => {
                        if (root.draggingIndex === col.bandIndex)
                            root.draggingIndex = -1
                        if (doubleClickHandled) {
                            doubleClickHandled = false
                            root.faderReleased(col.bandIndex, true)
                            return
                        }
                        emitGainAt(mouse.y, mouse.modifiers)
                        root.faderReleased(col.bandIndex, false)
                    }
                    onCanceled: {
                        doubleClickHandled = false
                        if (root.draggingIndex === col.bandIndex)
                            root.draggingIndex = -1
                        root.faderReleased(col.bandIndex, true)
                    }
                    onDoubleClicked: {
                        doubleClickHandled = true
                        if (root.draggingIndex === col.bandIndex)
                            root.draggingIndex = -1
                        root.faderResetRequested(col.bandIndex)
                    }
                }
            }

            Label {
                Layout.fillWidth: true
                Layout.preferredHeight: 16
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
                text: root.shortFreq(col.freq)
                textFormat: Text.PlainText
                font.pixelSize: Math.max(9, Theme.fontCaption - 1)
                color: col.active ? Theme.textPrimary : Theme.textSecondary
            }
        }
    }
}
