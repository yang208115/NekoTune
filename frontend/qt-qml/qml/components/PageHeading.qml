import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id: heading
    property string title: ""
    property string subtitle: ""
    spacing: 4
    Label {
        Layout.fillWidth: true
        text: heading.title
        textFormat: Text.PlainText
        color: Theme.textPrimary
        font.pixelSize: Theme.fontTitle
        font.weight: Font.DemiBold
        elide: Text.ElideRight
    }
    Label {
        Layout.fillWidth: true
        visible: text.length > 0
        text: heading.subtitle
        textFormat: Text.PlainText
        color: Theme.textMuted
        font.pixelSize: Theme.fontBodySecondary
        wrapMode: Text.WordWrap
    }
}
