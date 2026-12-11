// A window app in every build: no console opens on launch. When started from a
// terminal, output still goes there (see attach_console).
#![windows_subsystem = "windows"]

fn main() {
    attach_console();
    if std::env::args().any(|a| a == "--probe") {
        afterglow_lib::probe();
        return;
    }
    afterglow_lib::run()
}

/// Started from a terminal (`npm run tauri dev`, `afterglow.exe --probe`): print
/// into it. Started by double click: there is none, and nothing happens.
fn attach_console() {
    #[cfg(windows)]
    unsafe {
        use windows::Win32::System::Console::{ATTACH_PARENT_PROCESS, AttachConsole};
        let _ = AttachConsole(ATTACH_PARENT_PROCESS);
    }
}
