import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ComboBox {
    id: control
    implicitHeight: Theme.controlMinHeight
    font.family: Theme.fontFamily
    font.pixelSize: Theme.fontBody
    leftPadding: Theme.spaceMd
    rightPadding: 36
    property string prefix: ""
    contentItem: RowLayout {
        spacing: Theme.spaceSm
        Text {
            visible: control.prefix !== ""
            textFormat: Text.PlainText
            text: control.prefix
            font.family: control.font.family
            font.pixelSize: Theme.fontBodySecondary
            color: control.enabled ? Theme.textMuted : Theme.textDisabled
            verticalAlignment: Text.AlignVCenter
        }
        Text {
            Layout.fillWidth: true
            textFormat: Text.PlainText
            text: control.displayText
            font: control.font
            color: control.enabled ? Theme.textPrimary : Theme.textDisabled
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
        }
    }
    indicator: Glyph {
        x: control.width - width - Theme.spaceMd
        y: (control.height - height) / 2
        width: 18; height: 18; size: 18
        kind: "chevron_down"
        color: Theme.textMuted
    }
    background: Rectangle {
        color: !control.enabled ? Theme.glassSurfaceDisabled
               : control.down ? Theme.glassSurfaceActive
               : control.hovered ? Theme.glassSurfaceHover
               : Theme.glassSurface
        radius: Theme.glassRadiusSm
        border.color: !control.enabled ? Theme.glassBorderSubtle
                      : control.activeFocus ? Theme.accentPrimary
                      : Theme.glassBorder
    }
    delegate: ItemDelegate {
        id: option
        required property var modelData
        required property int index
        width: control.width - 8
        highlighted: control.highlightedIndex === index
        contentItem: Text {
            textFormat: Text.PlainText
            text: typeof option.modelData === "object" ? option.modelData[control.textRole] : option.modelData
            color: Theme.textPrimary; font: control.font; elide: Text.ElideRight; verticalAlignment: Text.AlignVCenter
        }
        background: Rectangle { color: option.highlighted ? Theme.glassSurfaceActive : "transparent"; radius: Theme.glassRadiusSm - 2 }
    }
    popup: Popup {
        y: control.height + 4; width: control.width; padding: 4
        implicitHeight: Math.min(contentItem.implicitHeight + 8, 280)
        contentItem: ListView {
            clip: true; implicitHeight: contentHeight
            model: control.popup.visible ? control.delegateModel : null
            currentIndex: control.highlightedIndex
            ScrollIndicator.vertical: ScrollIndicator {}
        }
        background: Rectangle { color: Theme.glassIsland; radius: Theme.glassRadiusMd; border.color: Theme.glassBorder }
    }
}
