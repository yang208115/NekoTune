import QtQuick
import QtQuick.Controls

CheckBox {
    id: toggleCtrl
    hoverEnabled: true
    spacing: 10
    padding: 0
    implicitHeight: Math.max(28, labelText.implicitHeight + 4)

    indicator: Rectangle {
        x: toggleCtrl.leftPadding
        y: (toggleCtrl.height - height) / 2
        width: 38
        height: 22
        radius: 11
        opacity: toggleCtrl.enabled ? 1.0 : 0.42
        color: toggleCtrl.checked ? Theme.accentPrimary : Theme.glassSurfaceHover
        border.width: 1
        border.color: toggleCtrl.activeFocus ? Theme.accentPrimary
                    : toggleCtrl.checked ? Theme.accentPrimary
                    : Theme.glassBorder
        Behavior on color { ColorAnimation { duration: Theme.reducedMotion ? 0 : Theme.durationFast } }

        Rectangle {
            x: toggleCtrl.checked ? parent.width - width - 3 : 3
            anchors.verticalCenter: parent.verticalCenter
            width: 16
            height: 16
            radius: 8
            color: toggleCtrl.checked ? Theme.textOnAccent : Theme.textSecondary
            Behavior on x { NumberAnimation { duration: Theme.reducedMotion ? 0 : Theme.durationFast; easing.type: Easing.OutCubic } }
        }
    }

    contentItem: Text {
        id: labelText
        leftPadding: toggleCtrl.indicator.width + toggleCtrl.spacing
        text: toggleCtrl.text
        textFormat: Text.PlainText
        wrapMode: Text.WordWrap
        font: toggleCtrl.font
        color: toggleCtrl.enabled ? Theme.textPrimary : Theme.textMuted
        verticalAlignment: Text.AlignVCenter
    }
}
