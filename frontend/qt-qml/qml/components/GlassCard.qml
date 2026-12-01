import QtQuick

// Reusable frosted-glass Bento surface with subtle top rim highlight.
Rectangle {
    id: card
    property bool elevated: false
    property bool interactive: false
    property bool hovered: false
    property bool selected: false

    radius: Theme.glassRadiusLg
    border.width: 1
    border.color: selected ? Theme.accentPrimary : Theme.glassBorder
    color: selected ? Theme.glassSurfaceActive
         : interactive && hovered ? Theme.glassSurfaceHover
         : elevated ? Theme.glassIsland
         : Theme.glassSurface

    Behavior on color {
        ColorAnimation { duration: Theme.reducedMotion ? 0 : Theme.durationFast }
    }
    Behavior on border.color {
        ColorAnimation { duration: Theme.reducedMotion ? 0 : Theme.durationFast }
    }

    // Top inner rim specular highlight for depth without heavy shadows.
    Rectangle {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.leftMargin: Math.min(parent.radius, 18)
        anchors.rightMargin: Math.min(parent.radius, 18)
        anchors.topMargin: 1
        height: 1
        color: Theme.glassHighlight
        opacity: card.elevated ? 0.9 : 0.65
    }
}
