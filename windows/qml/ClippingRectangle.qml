import QtQuick
import QtQuick.Effects

// Quickshell.Widgets ClippingRectangle: a rounded rectangle whose children are
// clipped to its rounded shape, with the border drawn over them.
Item {
    id: root

    property alias color: fill.color
    property real radius: 0
    property alias border: frame.border
    property alias topLeftRadius: fill.topLeftRadius
    property alias topRightRadius: fill.topRightRadius
    property alias bottomLeftRadius: fill.bottomLeftRadius
    property alias bottomRightRadius: fill.bottomRightRadius
    property bool contentUnderBorder: false
    readonly property alias contentItem: content
    default property alias contentData: content.data

    Rectangle {
        id: fill
        anchors.fill: parent
        radius: root.radius
        antialiasing: true
    }

    Item {
        id: content
        anchors.fill: parent
        // Only paid for when there is a corner to cut.
        layer.enabled: root.radius > 0 && root.visible && root.width > 0
        layer.smooth: true
        layer.effect: MultiEffect {
            maskEnabled: true
            maskSource: mask
            maskThresholdMin: 0.5
            maskSpreadAtMin: 1.0
        }
        clip: root.radius <= 0
    }

    Rectangle {
        id: mask
        anchors.fill: parent
        radius: root.radius
        topLeftRadius: fill.topLeftRadius
        topRightRadius: fill.topRightRadius
        bottomLeftRadius: fill.bottomLeftRadius
        bottomRightRadius: fill.bottomRightRadius
        antialiasing: true
        visible: false
        layer.enabled: true
        layer.smooth: true
    }

    Rectangle {
        id: frame
        anchors.fill: parent
        radius: root.radius
        topLeftRadius: fill.topLeftRadius
        topRightRadius: fill.topRightRadius
        bottomLeftRadius: fill.bottomLeftRadius
        bottomRightRadius: fill.bottomRightRadius
        color: "transparent"
        border.width: 0
        antialiasing: true
    }
}
