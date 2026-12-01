import QtQuick
import QtQuick.Controls

TextField {
    id: field
    implicitHeight: Math.max(Theme.controlMinHeight, contentHeight + topPadding + bottomPadding)
    leftPadding: Theme.spaceMd
    rightPadding: Theme.spaceMd
    color: Theme.textPrimary
    placeholderTextColor: Theme.textMuted
    selectionColor: Theme.accentPrimary
    selectedTextColor: Theme.textOnAccent
    font.family: Theme.fontFamily
    font.pixelSize: Theme.fontBody
    selectByMouse: true
    property real cornerRadius: Theme.glassRadiusSm
    background: Rectangle {
        radius: field.cornerRadius
        color: field.enabled ? Theme.glassSurface : "transparent"
        border.color: field.activeFocus ? Theme.accentPrimary : Theme.glassBorder
        border.width: field.activeFocus ? 2 : 1
    }
}
