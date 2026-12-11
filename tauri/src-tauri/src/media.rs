//! What is playing, from the system's media sessions (on Windows: GSMTC, the
//! sessions shown in the volume flyout). A worker thread polls the current
//! session and emits `media://now-playing` when something visible changes;
//! the UI extrapolates the position between updates.

use serde::Serialize;
use std::sync::{Arc, Mutex};
use std::time::{Duration, SystemTime, UNIX_EPOCH};
use tauri::{AppHandle, Emitter};

pub const EVENT: &str = "media://now-playing";

#[derive(Serialize, Clone, PartialEq, Default, Debug)]
#[serde(rename_all = "camelCase")]
pub struct NowPlaying {
    /// Readable player name ("Spotify", "Chrome", ...).
    pub source: String,
    /// The raw app id the system reports.
    pub source_id: String,
    pub title: String,
    pub artist: String,
    pub album: String,
    pub duration_ms: u64,
    /// Position at `sampled_at` (unix ms).
    pub position_ms: u64,
    pub sampled_at: u64,
    pub playing: bool,
    /// Cover as a data: URL, when the player gives one.
    pub cover: Option<String>,
    pub can_seek: bool,
    pub can_next: bool,
    pub can_prev: bool,
}

pub type Shared = Arc<Mutex<Option<NowPlaying>>>;

pub fn now_ms() -> u64 {
    SystemTime::now().duration_since(UNIX_EPOCH).map(|d| d.as_millis() as u64).unwrap_or(0)
}

/// Worth telling the UI: anything but the position, or a position that is not
/// where the previous state says it should be by now (a seek, a stall).
fn differs(old: &Option<NowPlaying>, new: &Option<NowPlaying>) -> bool {
    match (old, new) {
        (Some(a), Some(b)) => {
            let same_rest = a.source_id == b.source_id && a.title == b.title && a.artist == b.artist
                && a.album == b.album && a.duration_ms == b.duration_ms && a.playing == b.playing
                && a.cover == b.cover && a.can_seek == b.can_seek && a.can_next == b.can_next
                && a.can_prev == b.can_prev;
            if !same_rest {
                return true;
            }
            let expected = a.position_ms as i64
                + if a.playing { b.sampled_at as i64 - a.sampled_at as i64 } else { 0 };
            (b.position_ms as i64 - expected).abs() > 1200
        }
        (None, None) => false,
        _ => true,
    }
}

/// `playing` mirrors whether the current session plays (the audio thread reads it).
pub fn spawn(app: AppHandle, shared: Shared, playing: Arc<std::sync::atomic::AtomicBool>) {
    std::thread::Builder::new()
        .name("media".into())
        .spawn(move || {
            let mut reader = platform::Reader::new();
            loop {
                let snap = reader.read();
                playing.store(snap.as_ref().is_some_and(|n| n.playing), std::sync::atomic::Ordering::Relaxed);
                let changed = {
                    let mut cur = shared.lock().unwrap();
                    let changed = differs(&cur, &snap);
                    if changed {
                        *cur = snap.clone();
                    }
                    changed
                };
                if changed {
                    let _ = app.emit(EVENT, snap);
                }
                std::thread::sleep(Duration::from_millis(400));
            }
        })
        .expect("media thread");
}

pub fn control(action: &str, position_ms: Option<u64>) -> Result<(), String> {
    platform::control(action, position_ms)
}

/// One reading of the current session (see `afterglow --probe`).
pub fn read_once() -> Option<NowPlaying> {
    platform::Reader::new().read()
}

/// "Spotify" from "Spotify.exe", "Chrome" from "Chrome", ...
fn source_name(app_id: &str) -> String {
    let l = app_id.to_lowercase();
    let known = [
        ("spotify", "Spotify"),
        ("msedge", "Edge"),
        ("chrome", "Chrome"),
        ("firefox", "Firefox"),
        ("308046b0af4a39cb", "Firefox"),
        ("opera", "Opera"),
        ("brave", "Brave"),
        ("yandex", "Яндекс"),
        ("vlc", "VLC"),
        ("zune", "Медиаплеер"),
        ("mediaplayer", "Медиаплеер"),
        ("applemusic", "Apple Music"),
    ];
    if let Some((_, name)) = known.iter().find(|(k, _)| l.contains(k)) {
        return name.to_string();
    }
    let base = app_id.rsplit(['\\', '/']).next().unwrap_or(app_id);
    let base = base.split('!').next().unwrap_or(base);
    let base = base.strip_suffix(".exe").or_else(|| base.strip_suffix(".EXE")).unwrap_or(base);
    if base.is_empty() { "Плеер".into() } else { base.to_string() }
}

#[cfg(windows)]
mod platform {
    use super::{NowPlaying, now_ms, source_name};
    use base64::Engine;
    use windows::Media::Control::{
        GlobalSystemMediaTransportControlsSession as Session,
        GlobalSystemMediaTransportControlsSessionManager as Manager,
        GlobalSystemMediaTransportControlsSessionPlaybackStatus as Status,
    };
    use windows::Storage::Streams::DataReader;
    use windows::Win32::System::WinRT::{RO_INIT_MULTITHREADED, RoInitialize};

    /// 100 ns ticks between 1601-01-01 (WinRT DateTime) and 1970-01-01.
    const EPOCH_DIFF: i64 = 116_444_736_000_000_000;

    fn init_thread() {
        // Already initialised (or in another mode) is fine.
        unsafe {
            let _ = RoInitialize(RO_INIT_MULTITHREADED);
        }
    }

    fn manager() -> windows::core::Result<Manager> {
        Manager::RequestAsync()?.get()
    }

    pub struct Reader {
        manager: Option<Manager>,
        cover_key: String,
        cover: Option<String>,
        cover_tries: u32,
    }

    impl Reader {
        pub fn new() -> Self {
            init_thread();
            Reader { manager: None, cover_key: String::new(), cover: None, cover_tries: 0 }
        }

        pub fn read(&mut self) -> Option<NowPlaying> {
            if self.manager.is_none() {
                self.manager = manager().ok();
            }
            let mgr = self.manager.as_ref()?;
            let session = match mgr.GetCurrentSession() {
                Ok(s) => s,
                Err(_) => return None,
            };
            match self.read_session(&session) {
                Ok(np) => Some(np),
                Err(e) => {
                    eprintln!("afterglow: media session: {e}");
                    // Start over with a new manager next time.
                    self.manager = None;
                    None
                }
            }
        }

        fn read_session(&mut self, s: &Session) -> windows::core::Result<NowPlaying> {
            let source_id = s.SourceAppUserModelId()?.to_string();
            let props = s.TryGetMediaPropertiesAsync()?.get()?;
            let title = props.Title()?.to_string();
            let artist = props.Artist()?.to_string();
            let album = props.AlbumTitle()?.to_string();

            let info = s.GetPlaybackInfo()?;
            let playing = info.PlaybackStatus()? == Status::Playing;
            let controls = info.Controls()?;

            let tl = s.GetTimelineProperties()?;
            let start = tl.StartTime()?.Duration;
            let end = tl.EndTime()?.Duration;
            let pos = tl.Position()?.Duration;
            let updated = tl.LastUpdatedTime()?.UniversalTime;

            let now = now_ms();
            let duration_ms = ((end - start).max(0) / 10_000) as u64;
            let mut position_ms = ((pos - start).max(0) / 10_000) as u64;
            // Players report the position at their last update: carry it forward.
            if playing && updated > EPOCH_DIFF {
                let upd_ms = ((updated - EPOCH_DIFF) / 10_000) as u64;
                if now > upd_ms {
                    position_ms += now - upd_ms;
                }
            }
            if duration_ms > 0 {
                position_ms = position_ms.min(duration_ms);
            }

            // The cover is read once per track; players often attach it a moment later.
            let key = format!("{source_id}\u{1}{title}\u{1}{artist}\u{1}{album}");
            if key != self.cover_key {
                self.cover_key = key;
                self.cover = None;
                self.cover_tries = 0;
            }
            if self.cover.is_none() && self.cover_tries < 8 {
                self.cover_tries += 1;
                if let Ok(thumb) = props.Thumbnail() {
                    self.cover = read_thumbnail(&thumb).ok().flatten();
                }
            }

            Ok(NowPlaying {
                source: source_name(&source_id),
                source_id,
                title,
                artist,
                album,
                duration_ms,
                position_ms,
                sampled_at: now,
                playing,
                cover: self.cover.clone(),
                can_seek: controls.IsPlaybackPositionEnabled().unwrap_or(false),
                can_next: controls.IsNextEnabled().unwrap_or(false),
                can_prev: controls.IsPreviousEnabled().unwrap_or(false),
            })
        }
    }

    fn read_thumbnail(
        thumb: &windows::Storage::Streams::IRandomAccessStreamReference,
    ) -> windows::core::Result<Option<String>> {
        let stream = thumb.OpenReadAsync()?.get()?;
        let size = stream.Size()? as u32;
        if size == 0 {
            return Ok(None);
        }
        let mime = stream.ContentType().map(|m| m.to_string()).unwrap_or_default();
        let mime = if mime.starts_with("image/") { mime } else { "image/png".into() };
        let reader = DataReader::CreateDataReader(&stream.GetInputStreamAt(0)?)?;
        reader.LoadAsync(size)?.get()?;
        let mut buf = vec![0u8; size as usize];
        reader.ReadBytes(&mut buf)?;
        let b64 = base64::engine::general_purpose::STANDARD.encode(&buf);
        Ok(Some(format!("data:{mime};base64,{b64}")))
    }

    pub fn control(action: &str, position_ms: Option<u64>) -> Result<(), String> {
        init_thread();
        let run = || -> windows::core::Result<bool> {
            let s = manager()?.GetCurrentSession()?;
            Ok(match action {
                "toggle" => s.TryTogglePlayPauseAsync()?.get()?,
                "play" => s.TryPlayAsync()?.get()?,
                "pause" => s.TryPauseAsync()?.get()?,
                "next" => s.TrySkipNextAsync()?.get()?,
                "previous" => s.TrySkipPreviousAsync()?.get()?,
                "seek" => {
                    let start = s.GetTimelineProperties()?.StartTime()?.Duration;
                    let ticks = start + position_ms.unwrap_or(0) as i64 * 10_000;
                    s.TryChangePlaybackPositionAsync(ticks)?.get()?
                }
                _ => false,
            })
        };
        match run() {
            Ok(true) => Ok(()),
            Ok(false) => Err(format!("плеер не выполнил «{action}»")),
            Err(e) => Err(e.message().to_string()),
        }
    }
}

#[cfg(not(windows))]
mod platform {
    use super::NowPlaying;

    // MPRIS (Linux) is not written yet: nothing plays as far as the app knows.
    pub struct Reader;
    impl Reader {
        pub fn new() -> Self {
            Reader
        }
        pub fn read(&mut self) -> Option<NowPlaying> {
            None
        }
    }

    pub fn control(_action: &str, _position_ms: Option<u64>) -> Result<(), String> {
        Err("на этой системе управление плеером пока не сделано".into())
    }
}
