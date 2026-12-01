import QtQuick
import "../components"
Item {
    required property var shell
    required property var controllers
    required property var translator
    required property var transport
    ExtensionsPanel { anchors.fill: parent; anchors.margins: 6; anchors.bottomMargin: 4; client: controllers.extensions; themeController: controllers.theme || null; onAppearanceRequested: shell.navigate("appearance"); translator: parent.translator }
}
