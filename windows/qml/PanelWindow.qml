import QtQuick
import Quickshell
import Quickshell.Wayland

// Quickshell's PanelWindow (a wlr layer surface) on Windows: a borderless,
// click-through, see-through window over the whole screen it is given. Only the
// "everything anchored" overlay Afterglow uses is supported.
// WlrLayershell.layer Overlay keeps it above all windows; Top (Afterglow sets it
// while a full-screen app is in front) lets that app cover it.
Window {
    id: w

    // Quickshell hands a ShellScreen (QScreen) here; Qt Quick's Window.screen wants
    // its own wrapper type, so this one shadows it. The window lands on that screen
    // through its position below.
    property var screen: null
    property PanelAnchors anchors: PanelAnchors {}
    property int exclusionMode: 0
    property int exclusiveZone: 0
    property var mask: null
    property real implicitWidth: 0
    property real implicitHeight: 0

    readonly property bool overlay: WlrLayershell.layer === WlrLayer.Overlay
    readonly property rect area: screen?.geometry ?? Qt.rect(0, 0, 800, 600)

    flags: Qt.FramelessWindowHint | Qt.Tool | Qt.WindowTransparentForInput
         | Qt.WindowDoesNotAcceptFocus | Qt.NoDropShadowWindowHint
         | (overlay ? Qt.WindowStaysOnTopHint : 0)
    color: "transparent"
    // One pixel taller than the screen: a window exactly the size of the monitor
    // is taken for a full-screen app (and loses its transparency on some drivers).
    x: area.x
    y: area.y
    width: area.width
    height: area.height + 1
    visible: true
}
