pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id: root
    required property var controller
    required property var translator
    required property var rack
    required property bool eqEnabled
    property var extensionDsp: ({})
    property var convolution: ({})
    property var convolutionStatus: ({})
    property var signalPath: ({})
    property bool managedByParent: false
    property bool pending: false
    property string errorText: ""
    property bool isDefaultOrderOverride: false
    property var orderOverride: null
    property string selectedEffect: ""

    signal toggleEffectRequested(string effectId, bool nextEnabled)
    signal moveEffectRequested(int index, int step)
    signal resetOrderRequested()
    signal editEffectRequested(string effectId)

    readonly property var builtinDefaultOrder: ["equalizer", "compressor", "crossfeed", "stereo_field", "channel_matrix", "convolution"]
    readonly property var nodes: extensionDsp.nodes || ({})
    readonly property var order: orderOverride !== null
        ? orderOverride
        : (extensionDsp.order || rack.order || ["equalizer", "compressor", "crossfeed", "stereo_field", "channel_matrix", "convolution"])
    readonly property var computedDefaultOrder: {
        const current = order || []
        const result = []
        for (const id of builtinDefaultOrder) {
            if (current.indexOf(id) >= 0)
                result.push(id)
        }
        for (const id of current) {
            if (result.indexOf(id) < 0)
                result.push(id)
        }
        return result
    }
    readonly property bool isDefaultOrder: managedByParent
        ? isDefaultOrderOverride
        : JSON.stringify(order) === JSON.stringify(computedDefaultOrder)

    property bool localPending: false
    property string localErrorText: ""
    readonly property bool busy: managedByParent ? pending : localPending
    readonly property string displayedError: managedByParent ? errorText : localErrorText

    readonly property var subtitles: ({
        equalizer: "audio_eq_subtitle",
        compressor: "audio_compressor_subtitle",
        crossfeed: "audio_crossfeed_subtitle",
        stereo_field: "audio_stereo_field_subtitle",
        channel_matrix: "audio_channel_matrix_subtitle",
        convolution: "audio_convolution_subtitle"
    })

    spacing: Theme.spaceMd

    function t(key) { return translator.text(key, translator.language) }
    function padIndex(index) { return (index + 1 < 10 ? "0" : "") + (index + 1) }
    function effectTitle(effectId) {
        const node = nodes[effectId]
        return node ? String(node.name || effectId) : t("audio_dsp_" + effectId)
    }
    function effectSubtitle(effectId) {
        const node = nodes[effectId]
        if (node) {
            if (node.error)
                return t(node.error)
            const count = (node.parameters || []).length
            return count > 0 ? t("audio_extension_dsp_subtitle").arg(count) : t("audio_extension_dsp_no_params")
        }
        if (effectId === "convolution" && convolutionStatus.taps > 0) {
            return t("audio_convolution_format")
                .arg(t("audio_convolution_layout_" + convolutionStatus.channels))
                .arg(convolutionStatus.sample_rate)
                .arg(convolutionStatus.taps)
        }
        return subtitles[effectId] ? t(subtitles[effectId]) : ""
    }
    function isOn(effectId) {
        if (nodes[effectId])
            return Boolean(nodes[effectId].requested_enabled ?? nodes[effectId].enabled)
        if (effectId === "equalizer")
            return eqEnabled
        if (effectId === "convolution")
            return Boolean(convolution.enabled)
        return Boolean((rack[effectId] || {}).enabled)
    }
    function canToggle(effectId) {
        const node = nodes[effectId]
        if (busy)
            return false
        if (node && node.error && !isOn(effectId))
            return false
        if (effectId === "convolution")
            return Boolean(convolution.path) && convolutionStatus.state !== "loading"
        return true
    }
    function submitLocal(patch, external) {
        if (!controller || !enabled || localPending)
            return
        localErrorText = ""
        localPending = true
        if (external)
            controller.setExtensionDsp(patch)
        else
            controller.setDspRack(patch)
    }
    function handleToggle(effectId, nextEnabled) {
        if (managedByParent) {
            toggleEffectRequested(effectId, nextEnabled)
            return
        }
        if (nodes[effectId])
            submitLocal({id: effectId, enabled: nextEnabled}, true)
        else if (effectId === "equalizer")
            controller.setEqualizer({enabled: nextEnabled})
        else if (effectId === "convolution")
            controller.setConvolution({enabled: nextEnabled})
        else {
            const patch = {}
            patch[effectId] = {enabled: nextEnabled}
            submitLocal(patch, false)
        }
    }
    function handleMove(index, step) {
        if (managedByParent) {
            moveEffectRequested(index, step)
            return
        }
        const updated = order.slice()
        const target = index + step
        if (target < 0 || target >= updated.length)
            return
        const moving = updated[index]
        updated[index] = updated[target]
        updated[target] = moving
        submitLocal({order: updated}, Boolean(Object.keys(nodes).length))
    }
    function handleResetOrder() {
        if (managedByParent) {
            resetOrderRequested()
            return
        }
        submitLocal({order: computedDefaultOrder.slice()}, Boolean(Object.keys(nodes).length))
    }

    Connections {
        target: root.managedByParent ? null : root.controller
        ignoreUnknownSignals: true
        function onConvolutionEditFinished(error) {
            if (root.selectedEffect !== "convolution")
                root.localErrorText = error ? root.t(error) : ""
        }
        function onDspRackEditFinished(error) {
            root.localPending = false
            root.localErrorText = error.startsWith("extension_dsp_") ? root.t(error) : error
        }
    }

    // Header: Kicker, heading, hint, and reset-order action
    RowLayout {
        Layout.fillWidth: true
        spacing: Theme.spaceMd

        ColumnLayout {
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            spacing: 4

            Label {
                Layout.fillWidth: true
                text: root.t("audio_dsp_rack_kicker")
                textFormat: Text.PlainText
                font.pixelSize: Theme.fontCaption - 1
                font.weight: Font.DemiBold
                font.letterSpacing: 1.1
                color: Theme.accentPrimary
                elide: Text.ElideRight
            }
            Label {
                Layout.fillWidth: true
                text: root.t("audio_dsp_rack_heading")
                textFormat: Text.PlainText
                font.pixelSize: Theme.fontTitle - 2
                font.weight: Font.DemiBold
                color: Theme.textPrimary
                wrapMode: Text.WordWrap
            }
            Label {
                Layout.fillWidth: true
                text: root.t("audio_dsp_rack_hint")
                textFormat: Text.PlainText
                font.pixelSize: Theme.fontCaption
                color: Theme.textMuted
                wrapMode: Text.WordWrap
            }
        }

        TextButton {
            id: resetBtn
            objectName: "dspResetOrder"
            Layout.alignment: Qt.AlignBottom
            subtle: true
            text: root.t("audio_dsp_rack_default_order")
            enabled: !root.busy && !root.isDefaultOrder
            cornerRadius: Theme.glassRadiusSm
            leftPadding: Theme.spaceMd
            rightPadding: Theme.spaceMd
            Accessible.name: text
            onClicked: root.handleResetOrder()
            contentItem: RowLayout {
                spacing: 6
                opacity: resetBtn.enabled ? 1.0 : 0.55
                Glyph {
                    kind: "reset"
                    size: 14
                    color: Theme.textSecondary
                }
                Text {
                    text: resetBtn.text
                    textFormat: Text.PlainText
                    font: resetBtn.font
                    color: Theme.textSecondary
                    verticalAlignment: Text.AlignVCenter
                }
            }
        }
    }

    // Draggable-style card list of DSP processing stages
    ColumnLayout {
        Layout.fillWidth: true
        spacing: Theme.spaceSm

        Repeater {
            model: root.order
            delegate: Rectangle {
                id: card
                required property int index
                required property string modelData
                readonly property var node: root.nodes[modelData] || null
                readonly property bool active: root.isOn(modelData)
                readonly property bool hasFault: Boolean(node && node.error)

                Layout.fillWidth: true
                implicitHeight: Math.max(66, cardRow.implicitHeight + 20)
                radius: Theme.glassRadiusMd
                color: active
                    ? Qt.rgba(Theme.accentPrimary.r, Theme.accentPrimary.g, Theme.accentPrimary.b, Theme.isDark ? 0.16 : 0.12)
                    : Theme.glassSurface
                border.width: 1
                border.color: hasFault ? Theme.statusError
                            : active ? Qt.rgba(Theme.accentPrimary.r, Theme.accentPrimary.g, Theme.accentPrimary.b, 0.55)
                            : Theme.glassBorder

                Behavior on color { ColorAnimation { duration: Theme.reducedMotion ? 0 : Theme.durationFast } }
                Behavior on border.color { ColorAnimation { duration: Theme.reducedMotion ? 0 : Theme.durationFast } }

                RowLayout {
                    id: cardRow
                    anchors.fill: parent
                    anchors.leftMargin: 14
                    anchors.rightMargin: 14
                    anchors.topMargin: 10
                    anchors.bottomMargin: 10
                    spacing: Theme.spaceSm

                    Glyph {
                        kind: "drag_handle"
                        size: 16
                        color: Theme.textMuted
                        Layout.alignment: Qt.AlignVCenter
                    }

                    Label {
                        Layout.preferredWidth: 26
                        Layout.alignment: Qt.AlignVCenter
                        text: root.padIndex(card.index)
                        textFormat: Text.PlainText
                        font.family: Theme.fontFamilyMonospace
                        font.pixelSize: Theme.fontCaption
                        font.weight: Font.Medium
                        color: card.active ? Theme.accentPrimary : Theme.textMuted
                        horizontalAlignment: Text.AlignHCenter
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        Layout.alignment: Qt.AlignVCenter
                        spacing: 2

                        Label {
                            Layout.fillWidth: true
                            text: root.effectTitle(card.modelData)
                            textFormat: Text.PlainText
                            font.pixelSize: Theme.fontBody
                            font.weight: Font.DemiBold
                            color: Theme.textPrimary
                            elide: Text.ElideRight
                        }
                        Label {
                            Layout.fillWidth: true
                            text: root.effectSubtitle(card.modelData)
                            textFormat: Text.PlainText
                            font.pixelSize: Theme.fontCaption
                            color: card.hasFault ? Theme.statusError : Theme.textMuted
                            elide: Text.ElideRight
                        }
                    }

                    CheckBox {
                        id: toggle
                        objectName: "dspToggle_" + card.modelData
                        Layout.alignment: Qt.AlignVCenter
                        Layout.preferredWidth: 40
                        Layout.minimumWidth: 40
                        Layout.maximumWidth: 40
                        implicitWidth: 40
                        implicitHeight: 24
                        padding: 0
                        spacing: 0
                        text: root.effectTitle(card.modelData)
                        checked: card.active
                        enabled: root.canToggle(card.modelData)
                        Accessible.name: text
                        contentItem: Label {
                            width: 0
                            height: 0
                            visible: false
                            text: toggle.text
                            textFormat: Text.PlainText
                        }
                        indicator: Rectangle {
                            x: (parent.width - width) / 2
                            y: (parent.height - height) / 2
                            width: 38
                            height: 22
                            radius: 11
                            opacity: toggle.enabled ? 1.0 : 0.42
                            color: toggle.checked ? Theme.accentPrimary : Theme.glassSurfaceHover
                            border.width: 1
                            border.color: toggle.activeFocus ? Theme.accentPrimary
                                        : toggle.checked ? Theme.accentPrimary
                                        : Theme.glassBorder
                            Behavior on color { ColorAnimation { duration: Theme.reducedMotion ? 0 : Theme.durationFast } }

                            Rectangle {
                                x: toggle.checked ? parent.width - width - 3 : 3
                                anchors.verticalCenter: parent.verticalCenter
                                width: 16
                                height: 16
                                radius: 8
                                color: toggle.checked ? Theme.textOnAccent : Theme.textSecondary
                                Behavior on x { NumberAnimation { duration: Theme.reducedMotion ? 0 : Theme.durationFast; easing.type: Easing.OutCubic } }
                            }
                        }
                        ToolTip.visible: hovered
                        ToolTip.text: root.t("audio_dsp_enable_module") + " · " + toggle.text
                        ToolTip.delay: 300
                        onClicked: {
                            const next = checked
                            checked = Qt.binding(() => root.isOn(card.modelData))
                            root.handleToggle(card.modelData, next)
                        }
                    }

                    TextButton {
                        objectName: "dspEdit_" + card.modelData
                        Layout.alignment: Qt.AlignVCenter
                        subtle: true
                        cornerRadius: Theme.glassRadiusSm
                        implicitHeight: 32
                        leftPadding: 10
                        rightPadding: 10
                        text: root.t("audio_dsp_edit")
                        Accessible.name: text + " " + toggle.text
                        onClicked: {
                            if (root.managedByParent)
                                root.editEffectRequested(card.modelData)
                            else
                                root.selectedEffect = root.selectedEffect === card.modelData ? "" : card.modelData
                        }
                    }

                    RowLayout {
                        Layout.alignment: Qt.AlignVCenter
                        spacing: 4

                        TextButton {
                            id: upBtn
                            objectName: "dspUp_" + card.modelData
                            subtle: true
                            cornerRadius: Theme.glassRadiusSm
                            implicitWidth: 32
                            implicitHeight: 32
                            leftPadding: 0
                            rightPadding: 0
                            enabled: !root.busy && card.index > 0
                            Accessible.name: root.t("audio_dsp_move_up") + " " + toggle.text
                            ToolTip.visible: hovered
                            ToolTip.text: root.t("audio_dsp_move_up")
                            ToolTip.delay: 300
                            onClicked: root.handleMove(card.index, -1)
                            contentItem: Item {
                                implicitWidth: 14
                                implicitHeight: 14
                                Glyph {
                                    anchors.centerIn: parent
                                    width: 14; height: 14; size: 14
                                    kind: "arrow_up"
                                    color: Theme.textPrimary
                                    opacity: upBtn.enabled ? 1.0 : 0.36
                                }
                            }
                        }

                        TextButton {
                            id: downBtn
                            objectName: "dspDown_" + card.modelData
                            subtle: true
                            cornerRadius: Theme.glassRadiusSm
                            implicitWidth: 32
                            implicitHeight: 32
                            leftPadding: 0
                            rightPadding: 0
                            enabled: !root.busy && card.index + 1 < root.order.length
                            Accessible.name: root.t("audio_dsp_move_down") + " " + toggle.text
                            ToolTip.visible: hovered
                            ToolTip.text: root.t("audio_dsp_move_down")
                            ToolTip.delay: 300
                            onClicked: root.handleMove(card.index, 1)
                            contentItem: Item {
                                implicitWidth: 14
                                implicitHeight: 14
                                Glyph {
                                    anchors.centerIn: parent
                                    width: 14; height: 14; size: 14
                                    kind: "arrow_down"
                                    color: Theme.textPrimary
                                    opacity: downBtn.enabled ? 1.0 : 0.36
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    // Fixed Output Safety Stage card
    Rectangle {
        id: safetySection
        objectName: "dspFixedSafetySection"
        Layout.fillWidth: true
        implicitHeight: safetyRow.implicitHeight + 24
        radius: Theme.glassRadiusMd
        color: Qt.rgba(Theme.statusSuccess.r, Theme.statusSuccess.g, Theme.statusSuccess.b, Theme.isDark ? 0.14 : 0.10)
        border.width: 1
        border.color: Qt.rgba(Theme.statusSuccess.r, Theme.statusSuccess.g, Theme.statusSuccess.b, 0.35)

        readonly property var rackPath: root.signalPath.rack || ({})
        readonly property var outputPath: root.signalPath.output || ({})
        readonly property var headroomPath: rackPath.headroom || ({})
        readonly property var limiterPath: rackPath.limiter || ({})

        RowLayout {
            id: safetyRow
            anchors.fill: parent
            anchors.margins: 14
            spacing: Theme.spaceMd

            Glyph {
                Layout.alignment: Qt.AlignTop
                Layout.topMargin: 2
                kind: "lock"
                size: 18
                color: Theme.statusSuccess
            }

            ColumnLayout {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                spacing: 4

                Label {
                    Layout.fillWidth: true
                    text: root.t("audio_dsp_fixed_safety_title")
                    textFormat: Text.PlainText
                    font.pixelSize: Theme.fontBody
                    font.weight: Font.DemiBold
                    color: Theme.statusSuccess
                    wrapMode: Text.WordWrap
                }
                Label {
                    Layout.fillWidth: true
                    text: root.t("audio_dsp_fixed_safety_desc")
                    textFormat: Text.PlainText
                    font.pixelSize: Theme.fontCaption
                    color: Theme.textSecondary
                    wrapMode: Text.WordWrap
                }
                Label {
                    Layout.fillWidth: true
                    visible: Boolean(safetySection.outputPath.sample_rate > 0)
                    text: visible ? root.t("audio_path_protection")
                        .arg(safetySection.headroomPath.active
                             ? Number(safetySection.headroomPath.gain_db || 0).toFixed(1) + " dB"
                             : root.t("audio_replay_off"))
                        .arg(safetySection.limiterPath.active && safetySection.outputPath.callback_sample_rate > 0
                             ? root.t("audio_path_lookahead").arg((1000 * Number(root.signalPath.limiter_lookahead_frames || 0) / safetySection.outputPath.callback_sample_rate).toFixed(1))
                             : root.t("audio_replay_off")) : ""
                    textFormat: Text.PlainText
                    font.pixelSize: Theme.fontCaption
                    color: Theme.statusSuccess
                    wrapMode: Text.WordWrap
                }
            }
        }
    }

    Label {
        objectName: "dspRackError"
        Layout.fillWidth: true
        visible: root.displayedError !== ""
        text: root.displayedError
        textFormat: Text.PlainText
        wrapMode: Text.WordWrap
        color: Theme.statusError
    }
}
