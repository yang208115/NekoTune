import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Reusable row interaction is distinct from the collection's action policy.
// A single click selects; double click/Enter requests activation.
// The explicit play control can toggle a currently audible occurrence.
// Download rows keep selection independent from their download button.
// Unavailable audio disables playback while metadata actions can remain usable.
// Display all provider/user text as plain text to preserve literal content.
Rectangle {
    id: row
    required property var song
    property int rowIndex: 0
    property bool selected: false
    property bool current: false
    property bool playing: false
    property bool available: true
    property bool connected: true
    property bool compact: false
    property bool downloadRow: false
    property bool downloadEnabled: false
    property bool reorderEnabled: false
    signal reorderStarted()
    signal reorderMoved(real sceneY)
    signal reorderFinished()
    signal reorderCancelled()
    signal downloadRequested()
    property bool showCheckbox: false
    property bool showAlbum: false
    property bool selectionActive: false
    property bool showPlayCount: false
    property string playObjectName: ""
    property string checkboxObjectName: ""
    property var menuActions: []
    signal selectedRequested(int modifiers)
    signal checkboxRequested()
    signal activated()
    signal playClicked()
    signal actionRequested(string action)
    height: implicitHeight
    implicitHeight: Math.max(Theme.songRowHeight, trackMetadata.implicitHeight + 12, Theme.songThumbnailSize + 12)
    radius: Theme.radiusSm
    color: (selected || current) ? Theme.bgSelected : hover.hovered ? Theme.bgHover : "transparent"
    border.color: "transparent"
    activeFocusOnTab: true
    Accessible.role: Accessible.ListItem
    Accessible.name: String(song.title || i18n.text("untitled", i18n.language)) + " " + String(song.artist || "")
    Accessible.selected: selected

    // Current playback gets an independent accent marker, distinct from
    // keyboard focus and row selection (Section 7.1).
    Rectangle {
        objectName: "trackCurrentMarker"
        anchors.left: parent.left
        anchors.leftMargin: 3
        anchors.verticalCenter: parent.verticalCenter
        width: 3
        height: 20
        radius: 1.5
        color: Theme.accentPrimary
        visible: row.current && !row.selected
    }
    Rectangle {
        objectName: "trackFocusRing"
        anchors.fill: parent
        anchors.margins: -4
        radius: row.radius + 4
        color: "transparent"
        border.color: Theme.accentPrimary
        border.width: 2
        visible: row.activeFocus
    }
    z: activeFocus ? 1 : 0
    Keys.onReturnPressed: if (!downloadRow && available && connected) activated()
    Keys.onEnterPressed: if (!downloadRow && available && connected) activated()
    HoverHandler { id: hover }
    ToolTip.visible: hover.hovered || activeFocus
    ToolTip.text: String(song.title || "") + (song.artist ? " — " + song.artist : "")
    ToolTip.delay: 800
    function openMenu(anchor, px, py) { contextMenu.openAt(anchor, px, py) }
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        onClicked: mouse => {
            row.forceActiveFocus()
            if (mouse.button === Qt.RightButton && row.menuActions.length) {
                if (!row.selected) row.selectedRequested(0)
                row.openMenu(row, mouse.x, mouse.y)
            } else row.selectedRequested(mouse.modifiers)
        }
        onDoubleClicked: mouse => {
            if (mouse.button === Qt.LeftButton && !row.downloadRow && row.available && row.connected) row.activated()
        }
    }
    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 8
        anchors.rightMargin: 8
        spacing: Theme.spaceMd
        Item {
            visible: row.reorderEnabled
            Layout.preferredWidth: 24
            Layout.fillHeight: true
            Accessible.role: Accessible.Button
            Accessible.name: i18n.text("reorder_queue", i18n.language)
            Glyph { anchors.centerIn: parent; width: 18; height: 18; size: 18; kind: "queue"; color: Theme.textMuted }
            MouseArea {
                objectName: "queueDragHandle"
                anchors.fill: parent
                preventStealing: true
                cursorShape: pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                onPressed: mouse => { row.reorderStarted(); row.reorderMoved(mapToItem(null, mouse.x, mouse.y).y) }
                onPositionChanged: mouse => { if (pressed) row.reorderMoved(mapToItem(null, mouse.x, mouse.y).y) }
                onReleased: { row.reorderFinished() }
                onCanceled: row.reorderCancelled()
            }
        }
        CheckBox {
            id: selectionBox
            visible: row.showCheckbox
            opacity: row.selected || row.selectionActive || hover.hovered || activeFocus ? 1 : 0
            checked: row.selected
            objectName: row.checkboxObjectName
            Accessible.name: i18n.text("select_song", i18n.language).replace("%1", String(row.song.title || ""))
            Layout.preferredWidth: 28
            onClicked: row.checkboxRequested()
            indicator: Rectangle {
                width: 20; height: 20; radius: Theme.radiusSm / 2
                anchors.centerIn: parent
                color: selectionBox.checked ? Theme.accentPrimary : Theme.bgSurface
                border.color: Theme.borderControl
                Rectangle { anchors.centerIn: parent; width: 8; height: 8; radius: 2; color: Theme.textOnAccent; visible: selectionBox.checked }
            }
            contentItem: Item {}
        }
        Item {
            Layout.preferredWidth: 32
            Layout.preferredHeight: Theme.songThumbnailSize
            Label {
                anchors.centerIn: parent
                text: String(row.rowIndex + 1)
                visible: row.downloadRow || (!hover.hovered && !row.selected && !row.current && !row.activeFocus)
                color: Theme.textMuted
                font.pixelSize: Theme.fontCaption
            }
            IconButton {
                anchors.centerIn: parent
                objectName: row.playObjectName
                implicitWidth: 32; implicitHeight: 36
                kind: row.current && row.playing ? "pause" : "play"
                glyphColor: row.current ? Theme.accentPrimary : Theme.textPrimary
                visible: !row.downloadRow && (hover.hovered || row.selected || row.current || row.activeFocus)
                enabled: row.available && row.connected
                tooltipText: i18n.text(row.current && row.playing ? "pause" : "play", i18n.language)
                onClicked: row.playClicked()
            }
        }
        Item {
            Layout.preferredWidth: Theme.songThumbnailSize
            Layout.preferredHeight: Theme.songThumbnailSize
            visible: !row.compact
            Rectangle {
                anchors.fill: parent
                radius: Theme.radiusSm
                color: Theme.bgSurface
                clip: true
                SizedImage { anchors.fill: parent; source: "qrc:/artwork/default-cover.png"; fillMode: Image.PreserveAspectCrop; mipmap: true }
                SizedImage { objectName: "trackCover"; anchors.fill: parent; source: String(row.song.cover_url || ""); fillMode: Image.PreserveAspectCrop; asynchronous: true; visible: status === Image.Ready }
            }
        }
        ColumnLayout {
            id: trackMetadata
            Layout.fillWidth: true
            Layout.preferredWidth: 3
            Layout.minimumWidth: 0
            spacing: 2
            Label {
                Layout.fillWidth: true
                text: row.song.title || i18n.text("untitled", i18n.language)
                textFormat: Text.PlainText
                color: row.current ? Theme.accentPrimary : row.available ? Theme.textPrimary : Theme.textMuted
                font.pixelSize: Theme.fontBody
                font.weight: row.current ? Font.DemiBold : Font.Normal
                elide: Text.ElideRight
            }
            ArtistNames {
                objectName: "trackArtists"
                visible: !row.showAlbum
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                summarizeOverflow: row.compact
                remainingTextTemplate: i18n.text("additional_artists", i18n.language)
                artist: row.available ? String(row.song.artist || "") : ""
                fallbackText: row.available ? String(row.song.path || "").split("/").pop()
                                            : i18n.text("file_unavailable", i18n.language)
                color: row.available ? Theme.textMuted : Theme.statusWarning
                font.pixelSize: Theme.fontCaption
            }
        }
        ArtistNames {
            objectName: "trackArtistColumn"
            visible: row.showAlbum
            Layout.fillWidth: true; Layout.preferredWidth: 2; Layout.minimumWidth: 0
            summarizeOverflow: true
            remainingTextTemplate: i18n.text("additional_artists", i18n.language)
            artist: row.available ? String(row.song.artist || "") : ""
            fallbackText: i18n.text(row.available ? "unknown_artist" : "file_unavailable", i18n.language)
            color: row.available ? Theme.textSecondary : Theme.statusWarning
            font.pixelSize: Theme.fontBodySecondary
        }
        Label {
            objectName: "trackAlbum"
            visible: row.showAlbum
            Layout.fillWidth: true
            Layout.preferredWidth: 2
            Layout.minimumWidth: 0
            text: String(row.song.album || "")
            textFormat: Text.PlainText
            color: Theme.textMuted
            font.pixelSize: Theme.fontBodySecondary
            elide: Text.ElideRight
        }
        Label {
            objectName: "trackPlayCount"
            Layout.preferredWidth: 80
            horizontalAlignment: Text.AlignRight
            visible: row.showPlayCount
            text: i18n.text("library_play_count", i18n.language).replace("%1", Number(row.song.play_count || 0))
            color: Theme.textMuted
            font.pixelSize: Theme.fontCaption
        }
        Label {
            objectName: "trackDuration"
            text: {
                const duration = Number(row.song.duration || row.song.duration_ms || 0)
                if (duration <= 0) return "--:--"
                const seconds = Math.floor(duration / 1000)
                return Math.floor(seconds / 60) + ":" + ("0" + seconds % 60).slice(-2)
            }
            color: Theme.textMuted
            font.pixelSize: Theme.fontCaption
            Layout.preferredWidth: 44
            horizontalAlignment: Text.AlignRight
        }
        TextButton { text: i18n.text("extension_download", i18n.language); visible: row.downloadRow; enabled: row.downloadEnabled; subtle: true; onClicked: row.downloadRequested() }
        IconButton {
            visible: row.menuActions.length > 0
            id: more
            objectName: "trackMoreButton"
            kind: "more"
            implicitWidth: 32; implicitHeight: 36
            tooltipText: i18n.text("track_actions", i18n.language)
            onClicked: row.openMenu(more)
        }
    }
    ActionMenu { id: contextMenu; objectName: "trackActionMenu"; actions: row.menuActions; extensionContext: "song"; contextData: ({song: row.song}); onChosen: action => row.actionRequested(action) }
}
