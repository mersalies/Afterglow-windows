//! The music video behind the window. Searches YouTube for the track (yt-dlp),
//! picks only uploads that look like a real clip, and keeps a muted copy (480p)
//! in <local data>/afterglow/clips: YouTube refuses its stream URLs outside
//! yt-dlp, so the clip is cached first. Choices per track ("this clip", "no
//! clip") are remembered in clips.json, in the same format as the QML version,
//! so clips and picks from it carry over.

use regex::Regex;
use serde::{Deserialize, Serialize};
use std::collections::{BTreeMap, HashSet};
use std::path::{Path, PathBuf};
use std::process::Command;
use std::sync::{LazyLock, Mutex};
use std::time::{Duration, SystemTime};

/// Clip cache limit; the oldest clips go first.
const LIMIT_BYTES: u64 = 300 * 1024 * 1024;
/// Video only (the backdrop is muted), no taller than 480p, H.264 first: every
/// WebView plays it.
const FORMAT: &str = "bv*[height<=480][ext=mp4][vcodec^=avc1]/bv*[height<=480][ext=mp4]/bv*[height<=480]/bv*";

#[derive(Serialize, Deserialize, Clone, Debug, PartialEq)]
#[serde(rename_all = "camelCase")]
pub struct Candidate {
    pub id: String,
    pub title: String,
    /// Seconds (0 when YouTube did not say).
    pub duration: f64,
    #[serde(default)]
    pub score: i32,
    /// Looks like a music video ("video", "клип", MV, a VEVO channel).
    #[serde(default)]
    pub clip: bool,
}

/// What clips.json keeps per track: a clip, or "none".
#[derive(Serialize, Deserialize, Clone, Debug)]
#[serde(untagged)]
enum Saved {
    None { none: bool },
    Clip { id: String, #[serde(default)] title: String, #[serde(default)] duration: f64 },
}

#[derive(Serialize, Deserialize, Default)]
struct PicksFile {
    #[serde(default)]
    picks: BTreeMap<String, Saved>,
}

#[derive(Serialize, Clone, Debug)]
#[serde(rename_all = "camelCase")]
pub struct Pick {
    /// The clip to show, if any.
    pub chosen: Option<Candidate>,
    /// Everything the search found, best first (empty for a remembered pick).
    pub candidates: Vec<Candidate>,
    /// The user said "no clip" for this track before.
    pub hidden: bool,
}

pub struct Clips {
    dir: PathBuf,
    picks: Mutex<PicksFile>,
    downloading: Mutex<HashSet<String>>,
}

pub fn key(artist: &str, title: &str) -> String {
    if title.is_empty() { String::new() } else { format!("{artist}\u{1}{title}") }
}

impl Clips {
    pub fn new() -> Self {
        let base = dirs::data_local_dir().unwrap_or_else(std::env::temp_dir).join("afterglow");
        let picks = std::fs::read_to_string(base.join("clips.json"))
            .ok()
            .and_then(|s| serde_json::from_str(&s).ok())
            .unwrap_or_default();
        Clips { dir: base.join("clips"), picks: Mutex::new(picks), downloading: Mutex::new(HashSet::new()) }
    }

    /// The folder clips are kept in (the UI plays them from there).
    pub fn dir(&self) -> &Path {
        &self.dir
    }

    fn save(&self) {
        let picks = self.picks.lock().unwrap();
        let Some(base) = self.dir.parent() else { return };
        let _ = std::fs::create_dir_all(base);
        if let Ok(s) = serde_json::to_string_pretty(&*picks) {
            let tmp = base.join("clips.json.part");
            if std::fs::write(&tmp, s).is_ok() {
                let _ = std::fs::rename(&tmp, base.join("clips.json"));
            }
        }
    }

    pub fn remember(&self, artist: &str, title: &str, c: Option<&Candidate>) {
        let k = key(artist, title);
        if k.is_empty() {
            return;
        }
        let v = match c {
            Some(c) => Saved::Clip { id: c.id.clone(), title: c.title.clone(), duration: c.duration },
            None => Saved::None { none: true },
        };
        self.picks.lock().unwrap().picks.insert(k, v);
        self.save();
    }

    /// The remembered clip for a track, else a search. `any`: the user asked
    /// for a clip, so take the best hit even if it does not look like one;
    /// `exclude`: the clip on screen, which "another clip" must not bring back.
    pub fn pick(&self, artist: &str, title: &str, duration_s: f64, any: bool, exclude: Option<&str>) -> Result<Pick, String> {
        let k = key(artist, title);
        if !any {
            match self.picks.lock().unwrap().picks.get(&k) {
                Some(Saved::None { .. }) => return Ok(Pick { chosen: None, candidates: vec![], hidden: true }),
                Some(Saved::Clip { id, title, duration }) => {
                    let c = Candidate { id: id.clone(), title: title.clone(), duration: *duration, score: 0, clip: true };
                    return Ok(Pick { chosen: Some(c), candidates: vec![], hidden: false });
                }
                None => {}
            }
        }
        let found = search(artist, title)?;
        let ranked = rank(found, artist, title, duration_s);
        let chosen = ranked
            .iter()
            .find(|c| Some(c.id.as_str()) != exclude)
            .filter(|c| any || good(c))
            .cloned();
        if let Some(c) = &chosen {
            self.remember(artist, title, Some(c));
        }
        Ok(Pick { chosen, candidates: ranked, hidden: false })
    }

    /// The clip on disk (downloaded now if needed). Returns its path.
    pub fn fetch(&self, id: &str) -> Result<PathBuf, String> {
        if !Regex::new(r"^[A-Za-z0-9_-]{6,20}$").unwrap().is_match(id) {
            return Err("неверный id клипа".into());
        }
        std::fs::create_dir_all(&self.dir).map_err(|e| e.to_string())?;
        // One download per clip at a time: a second request waits for the first.
        loop {
            if self.downloading.lock().unwrap().insert(id.to_string()) {
                break;
            }
            std::thread::sleep(Duration::from_millis(250));
        }
        let result = (|| {
            if let Some(f) = cached(&self.dir, id) {
                return Ok(f);
            }
            let out = ytdlp()
                .args(["--no-warnings", "-q", "-N", "8", "--http-chunk-size", "2M", "-f", FORMAT, "-o"])
                .arg(self.dir.join(format!("{id}.%(ext)s")))
                .arg(format!("https://www.youtube.com/watch?v={id}"))
                .output()
                .map_err(not_found)?;
            if !out.status.success() {
                return Err(String::from_utf8_lossy(&out.stderr).trim().to_string());
            }
            cached(&self.dir, id).ok_or_else(|| "yt-dlp ничего не скачал".to_string())
        })();
        self.downloading.lock().unwrap().remove(id);
        let f = result?;
        // Used now: newest, kept longest.
        if let Ok(file) = std::fs::File::options().append(true).open(&f) {
            let _ = file.set_modified(SystemTime::now());
        }
        prune(&self.dir, LIMIT_BYTES);
        Ok(f)
    }
}

/// yt-dlp without a console window flashing up for every run.
fn ytdlp() -> Command {
    let exe = which_ytdlp();
    #[allow(unused_mut)]
    let mut c = Command::new(exe);
    #[cfg(windows)]
    {
        use std::os::windows::process::CommandExt;
        c.creation_flags(0x0800_0000); // CREATE_NO_WINDOW
    }
    c
}

fn which_ytdlp() -> PathBuf {
    let name = if cfg!(windows) { "yt-dlp.exe" } else { "yt-dlp" };
    if let Some(paths) = std::env::var_os("PATH") {
        for p in std::env::split_paths(&paths) {
            let f = p.join(name);
            if f.is_file() {
                return f;
            }
        }
    }
    // winget's links folder joins PATH only for shells started after the install.
    if let Some(local) = dirs::data_local_dir() {
        let f = local.join("Microsoft").join("WinGet").join("Links").join(name);
        if f.is_file() {
            return f;
        }
    }
    PathBuf::from(name)
}

fn not_found(e: std::io::Error) -> String {
    if e.kind() == std::io::ErrorKind::NotFound {
        "yt-dlp не найден: winget install yt-dlp.yt-dlp".into()
    } else {
        e.to_string()
    }
}

#[derive(Deserialize)]
struct SearchOut {
    #[serde(default)]
    entries: Vec<Entry>,
}
#[derive(Deserialize)]
struct Entry {
    id: Option<String>,
    title: Option<String>,
    channel: Option<String>,
    uploader: Option<String>,
    duration: Option<f64>,
}

fn clean_title(t: &str) -> String {
    static PARENS: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"\s*[\(\[].*?[\)\]]").unwrap());
    static DASH: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"\s+-\s+.*$").unwrap());
    DASH.replace(&PARENS.replace_all(t, ""), "").trim().to_string()
}

fn search(artist: &str, title: &str) -> Result<Vec<Entry>, String> {
    let q = format!("ytsearch8:{artist} {} official video", clean_title(title));
    let out = ytdlp()
        .args(["--no-warnings", "--flat-playlist", "-J", &q])
        .output()
        .map_err(not_found)?;
    if !out.status.success() {
        return Err(String::from_utf8_lossy(&out.stderr).trim().to_string());
    }
    let parsed: SearchOut = serde_json::from_slice(&out.stdout).map_err(|e| e.to_string())?;
    Ok(parsed.entries)
}

/// Best first. A real clip: the title has the song (and the artist, or it is
/// their channel), says video/клип/MV, is not a lyric video, remix, live take
/// and so on, and lasts about as long as the track.
fn rank(entries: Vec<Entry>, artist: &str, title: &str, length: f64) -> Vec<Candidate> {
    static WHO: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"(?i),|&| feat").unwrap());
    static BAD: LazyLock<Regex> = LazyLock::new(|| {
        Regex::new(r"lyric|текст|\baudio\b|альбом|album|slowed|sped up|speed up|reverb|remix|\blive\b|cover|karaoke|караоке|nightcore|\b8d\b|instrumental|минус|reaction|реакция|tiktok|visualizer|snippet").unwrap()
    });
    // Loose on purpose: uploaders misspell "Official" ("Offical Video") all the time.
    static CLIP: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"\bvideo\b|видео|клип|\bmv\b").unwrap());

    let want = clean_title(title).to_lowercase();
    let who = WHO.split(artist).next().unwrap_or("").trim().to_lowercase();
    let title_bad = BAD.is_match(&title.to_lowercase());
    let mut out: Vec<Candidate> = entries
        .into_iter()
        .filter_map(|e| {
            let id = e.id?;
            let t = e.title.clone().unwrap_or_default();
            let tl = t.to_lowercase();
            let ch = e.channel.or(e.uploader).unwrap_or_default().to_lowercase();
            let mut s = 0;
            s += if !want.is_empty() && tl.contains(&want) { 3 } else { -4 };
            if !who.is_empty() && (tl.contains(&who) || ch.contains(&who)) {
                s += 2;
            }
            let clip = CLIP.is_match(&tl) || ch.ends_with("vevo");
            if clip {
                s += 3;
            }
            if BAD.is_match(&tl) && !title_bad {
                s -= 5;
            }
            let d = e.duration.unwrap_or(0.0);
            if d <= 0.0 {
                s -= 1;
            } else if length > 0.0 {
                s += if (-15.0..=120.0).contains(&(d - length)) { 2 } else { -2 };
            }
            Some(Candidate { id, title: t, duration: d, score: s, clip })
        })
        .collect();
    out.sort_by(|a, b| b.score.cmp(&a.score));
    out
}

fn good(c: &Candidate) -> bool {
    c.clip && c.score >= 5
}

/// A finished download of `id` (any extension, never a .part).
fn cached(dir: &Path, id: &str) -> Option<PathBuf> {
    let prefix = format!("{id}.");
    std::fs::read_dir(dir).ok()?.flatten().map(|e| e.path()).find(|p| {
        let n = p.file_name().and_then(|n| n.to_str()).unwrap_or("");
        n.starts_with(&prefix) && !n.contains(".part") && !n.ends_with(".ytdl") && p.metadata().is_ok_and(|m| m.len() > 0)
    })
}

/// Keep the folder under `limit` bytes, newest files kept; also sweep downloads
/// abandoned half-way (older than an hour).
fn prune(dir: &Path, limit: u64) {
    let Ok(rd) = std::fs::read_dir(dir) else { return };
    let now = SystemTime::now();
    let mut files: Vec<(SystemTime, u64, PathBuf)> = Vec::new();
    for e in rd.flatten() {
        let p = e.path();
        let Ok(m) = e.metadata() else { continue };
        if !m.is_file() {
            continue;
        }
        let modified = m.modified().unwrap_or(now);
        let n = p.file_name().and_then(|n| n.to_str()).unwrap_or("").to_string();
        if n.contains(".part") || n.ends_with(".ytdl") {
            if now.duration_since(modified).unwrap_or_default() > Duration::from_secs(3600) {
                let _ = std::fs::remove_file(&p);
            }
            continue;
        }
        files.push((modified, m.len(), p));
    }
    files.sort_by(|a, b| b.0.cmp(&a.0));
    let mut total = 0;
    for (_, size, p) in files {
        total += size;
        if total > limit {
            let _ = std::fs::remove_file(p);
        }
    }
}

/// Serves `clip://localhost/<file>` (on Windows `http://clip.localhost/<file>`)
/// from the clip folder, with byte ranges so the video can seek. Only plain
/// file names from that folder: nothing else on disk is reachable.
pub fn serve(dir: &Path, request: &tauri::http::Request<Vec<u8>>) -> tauri::http::Response<Vec<u8>> {
    use std::io::{Read, Seek, SeekFrom};
    use tauri::http::{Response, StatusCode, header};

    static NAME: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"^[A-Za-z0-9_-]{6,20}\.(mp4|webm|mkv)$").unwrap());
    let fail = |code: StatusCode| Response::builder().status(code).body(Vec::new()).unwrap();

    let name = request.uri().path().trim_start_matches('/');
    if !NAME.is_match(name) {
        return fail(StatusCode::NOT_FOUND);
    }
    let path = dir.join(name);
    let Ok(mut file) = std::fs::File::open(&path) else { return fail(StatusCode::NOT_FOUND) };
    let len = file.metadata().map(|m| m.len()).unwrap_or(0);
    let mime = if name.ends_with(".webm") { "video/webm" } else if name.ends_with(".mkv") { "video/x-matroska" } else { "video/mp4" };

    // At most 2 MB per answer: the player asks again for the rest.
    const CHUNK: u64 = 2 * 1024 * 1024;
    let range = request
        .headers()
        .get(header::RANGE)
        .and_then(|v| v.to_str().ok())
        .and_then(|v| v.strip_prefix("bytes="))
        .and_then(|v| {
            let (a, b) = v.split_once('-')?;
            let start: u64 = if a.is_empty() { len.saturating_sub(b.parse().ok()?) } else { a.parse().ok()? };
            let end: u64 = if a.is_empty() || b.is_empty() { len.saturating_sub(1) } else { b.parse().ok()? };
            Some((start, end.min(len.saturating_sub(1))))
        });

    let (start, end, status) = match range {
        Some((s, _)) if s >= len => {
            return Response::builder()
                .status(StatusCode::RANGE_NOT_SATISFIABLE)
                .header(header::CONTENT_RANGE, format!("bytes */{len}"))
                .body(Vec::new())
                .unwrap();
        }
        Some((s, e)) => (s, e.min(s + CHUNK - 1), StatusCode::PARTIAL_CONTENT),
        None => (0, len.saturating_sub(1).min(CHUNK - 1), StatusCode::PARTIAL_CONTENT),
    };
    let mut body = vec![0u8; (end + 1 - start) as usize];
    if len == 0 || file.seek(SeekFrom::Start(start)).is_err() || file.read_exact(&mut body).is_err() {
        return fail(StatusCode::INTERNAL_SERVER_ERROR);
    }
    Response::builder()
        .status(status)
        .header(header::CONTENT_TYPE, mime)
        .header(header::ACCEPT_RANGES, "bytes")
        .header(header::CONTENT_RANGE, format!("bytes {start}-{end}/{len}"))
        .header(header::CONTENT_LENGTH, body.len().to_string())
        .header(header::ACCESS_CONTROL_ALLOW_ORIGIN, "*")
        .body(body)
        .unwrap()
}

#[cfg(test)]
mod tests {
    use super::*;

    fn e(id: &str, title: &str, ch: &str, d: f64) -> Entry {
        Entry { id: Some(id.into()), title: Some(title.into()), channel: Some(ch.into()), uploader: None, duration: Some(d) }
    }

    #[test]
    fn ranks_the_official_video_first() {
        let r = rank(
            vec![
                e("aaaaaaaa", "Linkin Park - Numb (Lyrics)", "Lyrics Hub", 186.0),
                e("bbbbbbbb", "Numb [Official Music Video] - Linkin Park", "Linkin Park", 190.0),
                e("cccccccc", "Linkin Park - Numb (Live)", "Fan", 200.0),
            ],
            "Linkin Park",
            "Numb",
            187.0,
        );
        assert_eq!(r[0].id, "bbbbbbbb");
        assert!(good(&r[0]));
        assert!(!good(&r[1]));
    }

    #[test]
    fn serves_ranges_and_nothing_outside() {
        let dir = std::env::temp_dir().join("afterglow-clip-test");
        std::fs::create_dir_all(&dir).unwrap();
        std::fs::write(dir.join("abcdefgh.mp4"), b"0123456789").unwrap();
        let req = |path: &str, range: Option<&str>| {
            let mut b = tauri::http::Request::builder().uri(format!("clip://localhost/{path}"));
            if let Some(r) = range {
                b = b.header("Range", r);
            }
            serve(&dir, &b.body(Vec::new()).unwrap())
        };
        let r = req("abcdefgh.mp4", Some("bytes=2-5"));
        assert_eq!(r.status(), 206);
        assert_eq!(r.body(), b"2345");
        assert_eq!(r.headers()["content-range"], "bytes 2-5/10");
        assert_eq!(req("abcdefgh.mp4", Some("bytes=7-")).body(), b"789");
        assert_eq!(req("abcdefgh.mp4", None).body(), b"0123456789");
        assert_eq!(req("..%5Csecret.mp4", None).status(), 404);
        assert_eq!(req("clips.json", None).status(), 404);
    }

    #[test]
    fn reads_the_qml_picks_file() {
        let f: PicksFile = serde_json::from_str(
            r#"{"picks":{"A\u0001B":{"duration":241,"id":"odXROw5Jz3g","title":"T"},"C\u0001D":{"none":true}}}"#,
        )
        .unwrap();
        assert!(matches!(f.picks.get("A\u{1}B"), Some(Saved::Clip { id, .. }) if id == "odXROw5Jz3g"));
        assert!(matches!(f.picks.get("C\u{1}D"), Some(Saved::None { .. })));
    }
}
