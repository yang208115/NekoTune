import QtQuick
import QtQuick.Controls

Button {
    id: button

    property bool subtle: false
    property color lavenderColor: Theme.accentPrimary
    property color subtleBg: Theme.glassSurface
    property color subtleHoverBg: Theme.glassSurfaceHover
    property color subtleBorder: Theme.glassBorder
    property color subtleText: Theme.textSecondary
    property color primaryText: Theme.textOnAccent
    property real cornerRadius: Theme.radiusFull

    hoverEnabled: true
    implicitHeight: Math.max(Theme.controlMinHeight, implicitContentHeight + topPadding + bottomPadding)
    leftPadding: Theme.spaceLg
    rightPadding: Theme.spaceLg
    font.family: Theme.fontFamily
    font.pixelSize: Theme.fontBody
    font.weight: subtle ? Font.Normal : Font.Medium

    Accessible.role: Accessible.Button
    Accessible.name: button.text

    contentItem: Text {
        textFormat: Text.PlainText
        text: button.text
        color: !button.enabled ? Theme.textDisabled : button.subtle ? button.subtleText : button.primaryText
        opacity: button.enabled ? 1.0 : 0.72
        font: button.font
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }

    background: Rectangle {
        id: bgRect
        radius: button.cornerRadius
        border.width: button.subtle || !button.enabled ? 1 : 0
        border.color: !button.enabled ? Theme.glassBorderSubtle
                      : button.hovered ? Theme.borderControl
                      : button.subtleBorder

        color: button.subtle ? (!button.enabled ? Theme.glassSurfaceDisabled
                                : button.down ? Theme.glassSurfaceActive
                                : button.hovered ? button.subtleHoverBg
                                : button.subtleBg)
                             : (!button.enabled ? Theme.glassSurfaceDisabled
                                : button.down ? Theme.accentPressed
                                : button.hovered ? Theme.accentHover
                                : button.lavenderColor)

        // Keyboard focus ring (Section 7.1 & 11)
        Rectangle {
            anchors.fill: parent
            anchors.margins: -2
            radius: bgRect.radius + 2
            color: "transparent"
            border.color: Theme.accentPrimary
            border.width: 2
            visible: button.activeFocus
        }

        Behavior on color {
            ColorAnimation { duration: Theme.reducedMotion ? 0 : Theme.durationFast }
        }
    }
}
