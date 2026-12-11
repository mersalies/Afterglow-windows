import QtQuick

// Quickshell's FloatingWindow on Windows: an ordinary top-level window.
Window {
    id: w

    property real implicitWidth: 800
    property real implicitHeight: 600
    property size minimumSize: Qt.size(0, 0)
    property size maximumSize: Qt.size(16777215, 16777215)
    signal closed()

    width: implicitWidth
    height: implicitHeight
    minimumWidth: minimumSize.width
    minimumHeight: minimumSize.height
    maximumWidth: maximumSize.width
    maximumHeight: maximumSize.height
    visible: true
    onClosing: w.closed()
}
