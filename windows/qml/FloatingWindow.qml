import QtQuick
import Quickshell

// Quickshell's FloatingWindow on Windows: an ordinary top-level window, but
// without the system title bar (the app paints the whole window and is dragged
// by its empty field). The host keeps native resizing, snap and the shadow;
// minimise / maximise / close sit in the top-right corner and light up on hover.
Window {
    id: w

    property real implicitWidth: 800
    property real implicitHeight: 600
    property size minimumSize: Qt.size(0, 0)
    property size maximumSize: Qt.size(16777215, 16777215)
    signal closed()

    readonly property bool maximized: visibility === Window.Maximized

    function toggleMaximized() {
        if (maximized) showNormal();
        else showMaximized();
    }

    flags: Qt.Window | Qt.FramelessWindowHint
    width: implicitWidth
    height: implicitHeight
    minimumWidth: minimumSize.width
    minimumHeight: minimumSize.height
    maximumWidth: maximumSize.width
    maximumHeight: maximumSize.height
    visible: true
    onClosing: w.closed()
    onVisibleChanged: if (visible) Quickshell.customFrame(w)
    Component.onCompleted: if (visible) Quickshell.customFrame(w)

    // ---- Caption buttons

    Item {
        id: caption
        z: 100000
        anchors.top: parent.top
        anchors.right: parent.right
        width: row.width
        height: 32
        // Faint until the pointer comes near, so they do not sit on the artwork.
        opacity: hover.hovered ? 1 : w.active ? 0.35 : 0.2
        Behavior on opacity { NumberAnimation { duration: 160 } }

        HoverHandler { id: hover }

        Row {
            id: row
            anchors.top: parent.top
            anchors.right: parent.right

            CaptionButton { kind: "min"; onClicked: w.showMinimized() }
            CaptionButton { kind: w.maximized ? "restore" : "max"; onClicked: w.toggleMaximized() }
            CaptionButton { kind: "close"; danger: true; onClicked: w.close() }
        }
    }

    component CaptionButton: Item {
        id: btn
        property string kind
        property bool danger: false
        signal clicked()

        width: 46
        height: 32
        Accessible.role: Accessible.Button
        Accessible.name: kind === "min" ? "Свернуть" : kind === "close" ? "Закрыть" : kind === "max" ? "Развернуть" : "Восстановить"

        Rectangle {
            anchors.fill: parent
            color: btn.danger ? (area.pressed ? "#f1707a" : "#e81123")
                : area.pressed ? Qt.rgba(1, 1, 1, 0.22) : Qt.rgba(1, 1, 1, 0.12)
            opacity: area.containsMouse ? 1 : 0
            Behavior on opacity { NumberAnimation { duration: 120 } }
        }

        // Glyphs in the Windows 11 style, 10 px, drawn with hairlines.
        Item {
            anchors.centerIn: parent
            width: 10
            height: 10

            Rectangle { // minimise
                visible: btn.kind === "min"
                anchors.verticalCenter: parent.verticalCenter
                width: 10; height: 1
                color: "white"
            }
            Rectangle { // maximise
                visible: btn.kind === "max"
                anchors.fill: parent
                color: "transparent"
                border.color: "white"; border.width: 1
                radius: 1.5
            }
            Item { // restore: two overlapping frames
                visible: btn.kind === "restore"
                anchors.fill: parent
                Rectangle {
                    x: 2; y: 0; width: 8; height: 8
                    color: "transparent"; border.color: "white"; border.width: 1; radius: 1.5
                }
                Rectangle {
                    x: 0; y: 2; width: 8; height: 8
                    color: "#00000000"; border.color: "white"; border.width: 1; radius: 1.5
                }
            }
            Item { // close
                visible: btn.kind === "close"
                anchors.fill: parent
                Rectangle { anchors.centerIn: parent; width: 13; height: 1; rotation: 45; color: "white"; antialiasing: true }
                Rectangle { anchors.centerIn: parent; width: 13; height: 1; rotation: -45; color: "white"; antialiasing: true }
            }
        }

        MouseArea {
            id: area
            anchors.fill: parent
            hoverEnabled: true
            onClicked: btn.clicked()
        }
    }
}
