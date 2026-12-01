import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Button {
    id: item

    property string iconKind: ""
    property bool current: false
    property bool compact: false

    hoverEnabled: true
    implicitHeight: Math.max(36, Theme.controlMinHeight)
    leftPadding: Theme.spaceMd
    rightPadding: Theme.spaceMd
    font.family: Theme.fontFamily
    font.pixelSize: Theme.fontBody
    font.weight: current ? Font.DemiBold : Font.Normal

    Accessible.role: Accessible.Button
    Accessible.name: item.text
    Accessible.selected: item.current

    contentItem: RowLayout {
        spacing: 10
        Glyph {
            visible: item.iconKind !== ""
            Layout.preferredWidth: 20
            Layout.preferredHeight: 20
            kind: item.iconKind
            size: 20
            color: !item.enabled ? Theme.textDisabled : item.current ? Theme.accentPrimary : Theme.textMuted
        }
        Text {
            Layout.fillWidth: true
            text: item.text
            textFormat: Text.PlainText
            font: item.font
            color: !item.enabled ? Theme.textDisabled : item.current ? Theme.textPrimary : Theme.textSecondary
            horizontalAlignment: Text.AlignLeft
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
        }
    }

    background: Rectangle {
        id: bg
        radius: Theme.glassRadiusSm
        color: item.current ? Theme.glassSurfaceActive
               : item.down ? Theme.glassSurfaceActive
               : item.hovered ? Theme.glassSurfaceHover
               : "transparent"
        Behavior on color { ColorAnimation { duration: Theme.reducedMotion ? 0 : Theme.durationFast } }
        Rectangle {
            x: 0
            anchors.verticalCenter: parent.verticalCenter
            width: 3
            height: 16
            radius: 1.5
            color: Theme.accentPrimary
            visible: item.current
        }
        Rectangle {
            anchors.fill: parent
            anchors.margins: -2
            radius: bg.radius + 2
            color: "transparent"
            border.color: Theme.accentPrimary
            border.width: 2
            visible: item.activeFocus
        }
    }
}
