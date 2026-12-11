import QtQuick
import Quickshell.Io

// Quickshell.Io Process. The parsers are plain QML properties here because
// `stdout` and `stderr` are C macros on Windows; ProcessCore reads them by name.
ProcessCore {
    property QtObject stdout: null
    property QtObject stderr: null
}
