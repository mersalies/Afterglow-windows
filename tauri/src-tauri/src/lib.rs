//! Afterglow core: media sessions and lyrics for the UI in ../src.

mod audio;
mod clips;
mod lyrics;
mod media;

use std::collections::HashMap;
use std::sync::{Arc, Mutex};
use tauri::{Manager, State};

struct AppState {
    media: media::Shared,
    clips: Arc<clips::Clips>,
    http: reqwest::Client,
    lyrics: Mutex<HashMap<String, lyrics::Lyrics>>,
}

/// The last known state, for a UI that has just loaded.
#[tauri::command]
fn now_playing(state: State<'_, AppState>) -> Option<media::NowPlaying> {
    state.media.lock().unwrap().clone()
}

/// toggle | play | pause | next | previous | seek (with positionMs).
/// `async` keeps the blocking system call off the UI thread.
#[tauri::command(async)]
fn media_control(action: String, position_ms: Option<u64>) -> Result<(), String> {
    media::control(&action, position_ms)
}

#[tauri::command]
async fn find_lyrics(
    state: State<'_, AppState>,
    artist: String,
    title: String,
    album: String,
    duration_ms: u64,
) -> Result<lyrics::Lyrics, String> {
    let q = lyrics::Query { artist, title, album, duration_ms };
    let key = q.key();
    if let Some(hit) = state.lyrics.lock().unwrap().get(&key) {
        return Ok(hit.clone());
    }
    let found = lyrics::find(&state.http, &q).await;
    state.lyrics.lock().unwrap().insert(key, found.clone());
    Ok(found)
}

/// The clip for a track: remembered, else searched (`any`: the user asked for
/// one, take the best hit). Searching takes a few seconds; it runs off the UI.
#[tauri::command]
async fn clip_pick(
    state: State<'_, AppState>,
    artist: String,
    title: String,
    duration_ms: u64,
    any: bool,
    exclude: Option<String>,
) -> Result<clips::Pick, String> {
    let c = state.clips.clone();
    tauri::async_runtime::spawn_blocking(move || {
        c.pick(&artist, &title, duration_ms as f64 / 1000.0, any, exclude.as_deref())
    })
        .await
        .map_err(|e| e.to_string())?
}

/// The clip's file name in the cache (downloaded first if needed); the UI
/// plays it as clip://localhost/<name>.
#[tauri::command]
async fn clip_fetch(state: State<'_, AppState>, id: String) -> Result<String, String> {
    let c = state.clips.clone();
    tauri::async_runtime::spawn_blocking(move || c.fetch(&id))
        .await
        .map_err(|e| e.to_string())?
        .map(|p| p.file_name().map(|n| n.to_string_lossy().into_owned()).unwrap_or_default())
}

/// Remember a clip for the track, or "no clip" when `clip` is null.
#[tauri::command]
fn clip_remember(state: State<'_, AppState>, artist: String, title: String, clip: Option<clips::Candidate>) {
    state.clips.remember(&artist, &title, clip.as_ref());
}

/// Where the user's own .lrc / .txt files go (created if missing).
#[tauri::command]
fn lyrics_folder() -> String {
    let dir = lyrics::folder();
    let _ = std::fs::create_dir_all(&dir);
    dir.to_string_lossy().into_owned()
}

/// `afterglow --probe`: print what the core sees (track, lyrics) and exit.
/// For checking the core without the window.
pub fn probe() {
    let np = media::read_once();
    println!("{}", serde_json::to_string_pretty(&np.as_ref().map(|n| {
        let mut n = n.clone();
        n.cover = n.cover.map(|c| format!("{}… ({} bytes)", &c[..c.len().min(30)], c.len()));
        n
    })).unwrap());
    let Some(np) = np else { return };
    let clips = clips::Clips::new();
    match clips.pick(&np.artist, &np.title, np.duration_ms as f64 / 1000.0, false, None) {
        Ok(p) => {
            println!("clip: hidden={} chosen={:?}", p.hidden, p.chosen.as_ref().map(|c| (&c.id, &c.title, c.score)));
            for c in p.candidates.iter().take(4) {
                println!("  {:>3} {} {} ({}s)", c.score, c.id, c.title, c.duration);
            }
            if let Some(c) = p.chosen {
                let t = std::time::Instant::now();
                println!("clip file: {:?} in {:.1}s", clips.fetch(&c.id), t.elapsed().as_secs_f64());
            }
        }
        Err(e) => println!("clip: error {e}"),
    }
    let rt = tauri::async_runtime::block_on(async {
        let q = lyrics::Query { artist: np.artist, title: np.title, album: np.album, duration_ms: np.duration_ms };
        lyrics::find(&lyrics::client(), &q).await
    });
    println!("lyrics: source={:?} synced={} lines={}", rt.source, rt.synced, rt.lines.len());
    for l in rt.lines.iter().take(6) {
        println!("  [{:>6}] {}", l.time_ms, l.text);
    }
}

#[cfg_attr(mobile, tauri::mobile_entry_point)]
pub fn run() {
    let shared: media::Shared = Arc::new(Mutex::new(None));
    let clips = Arc::new(clips::Clips::new());
    let clips_dir = clips.dir().to_path_buf();
    tauri::Builder::default()
        .plugin(tauri_plugin_opener::init())
        .manage(AppState {
            media: shared.clone(),
            clips,
            http: lyrics::client(),
            lyrics: Mutex::new(HashMap::new()),
        })
        .register_uri_scheme_protocol("clip", move |_ctx, request| clips::serve(&clips_dir, &request))
        .setup(move |app| {
            let window = app.get_webview_window("main").expect("main window");
            // Frosted glass behind the transparent page: Mica on Windows 11,
            // acrylic as the fallback. A plain dark window if neither works.
            #[cfg(windows)]
            {
                use window_vibrancy::{apply_acrylic, apply_mica};
                if apply_mica(&window, Some(true)).is_err() {
                    let _ = apply_acrylic(&window, Some((18, 18, 24, 120)));
                }
            }
            let _ = window;
            let playing = Arc::new(std::sync::atomic::AtomicBool::new(false));
            media::spawn(app.handle().clone(), shared.clone(), playing.clone());
            audio::spawn(app.handle().clone(), playing);
            Ok(())
        })
        .invoke_handler(tauri::generate_handler![
            now_playing,
            media_control,
            find_lyrics,
            lyrics_folder,
            clip_pick,
            clip_fetch,
            clip_remember
        ])
        .run(tauri::generate_context!())
        .expect("error while running Afterglow");
}
