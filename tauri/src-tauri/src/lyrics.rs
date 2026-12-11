//! Synced lyrics. Sources in order, until one has time stamps:
//!   1. the user's own files in <data dir>/afterglow/lyrics ("Artist - Title.lrc",
//!      "Title.lrc", subfolders too; always wins, a plain file included)
//!   2. LRCLIB (lrclib.net), most exact query first
//!   3. NetEase Cloud Music, only on a matching artist, title and duration
//! If nothing synced turns up, the first plain text found is shown.

use regex::Regex;
use serde::{Deserialize, Serialize};
use std::path::{Path, PathBuf};
use std::sync::LazyLock;
use std::time::Duration;

#[derive(Serialize, Clone, Debug)]
#[serde(rename_all = "camelCase")]
pub struct Line {
    /// Start of the line; 0 for every line of plain lyrics.
    pub time_ms: u64,
    pub text: String,
}

#[derive(Serialize, Clone, Debug, Default)]
#[serde(rename_all = "camelCase")]
pub struct Lyrics {
    pub synced: bool,
    pub lines: Vec<Line>,
    /// Where they came from ("file", "lrclib", "netease"), empty when none.
    pub source: String,
}

#[derive(Clone, Debug)]
pub struct Query {
    pub artist: String,
    pub title: String,
    pub album: String,
    pub duration_ms: u64,
}

impl Query {
    pub fn key(&self) -> String {
        format!("{}\u{1}{}\u{1}{}", norm(&self.artist), norm(&self.title), self.duration_ms / 2000)
    }
    fn secs(&self) -> f64 {
        self.duration_ms as f64 / 1000.0
    }
    fn first_artist(&self) -> String {
        static SEP: LazyLock<Regex> =
            LazyLock::new(|| Regex::new(r"(?i)/|,|&| feat\.?| ft\.?| x ").unwrap());
        SEP.split(&self.artist).next().unwrap_or("").trim().to_string()
    }
    fn clean_title(&self) -> String {
        static PARENS: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"\s*[\(\[].*?[\)\]]").unwrap());
        static DASH: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"\s+-\s+.*$").unwrap());
        static FEAT: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"(?i)\s+(feat|ft)\.?\s.*$").unwrap());
        let t = PARENS.replace_all(&self.title, "");
        let t = DASH.replace(&t, "");
        FEAT.replace(&t, "").trim().to_string()
    }
}

/// Letters and digits only, lowercase, ё as е: "Artist - Title (Live)" and the
/// player's tags compare equal.
pub fn norm(s: &str) -> String {
    s.to_lowercase().replace('ё', "е").chars().filter(|c| c.is_alphanumeric()).collect()
}

enum Found {
    Synced(String),
    Plain(String),
    Nothing,
}

pub fn folder() -> PathBuf {
    dirs::data_dir().unwrap_or_else(std::env::temp_dir).join("afterglow").join("lyrics")
}

pub fn client() -> reqwest::Client {
    reqwest::Client::builder()
        .user_agent(concat!("Afterglow/", env!("CARGO_PKG_VERSION")))
        .timeout(Duration::from_secs(12))
        .build()
        .expect("http client")
}

pub async fn find(http: &reqwest::Client, q: &Query) -> Lyrics {
    let mut plain = String::new();
    let mut plain_from = "";

    // 1. Own files: a plain one of the user's beats anything online.
    match from_folder(q) {
        Found::Synced(t) => return finish(&t, true, "file"),
        Found::Plain(t) => return finish(&t, false, "file"),
        Found::Nothing => {}
    }
    // 2. LRCLIB
    match from_lrclib(http, q).await {
        Found::Synced(t) => return finish(&t, true, "lrclib"),
        Found::Plain(t) => {
            plain = t;
            plain_from = "lrclib";
        }
        Found::Nothing => {}
    }
    // 3. NetEase
    if let Found::Synced(t) = from_netease(http, q).await {
        return finish(&t, true, "netease");
    }
    if plain.trim().is_empty() { Lyrics::default() } else { finish(&plain, false, plain_from) }
}

fn finish(text: &str, synced: bool, source: &str) -> Lyrics {
    let lines = if synced {
        parse_lrc(text)
    } else {
        text.lines()
            .map(str::trim)
            .filter(|l| !l.is_empty())
            .map(|l| Line { time_ms: 0, text: l.to_string() })
            .collect()
    };
    Lyrics { synced, lines, source: source.into() }
}

static STAMP: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"\[(\d+):(\d+(?:\.\d+)?)\]").unwrap());

fn has_stamps(text: &str) -> bool {
    text.lines().any(|l| STAMP.is_match(l))
}

/// "[01:02.50][02:10.00]text" → one line per stamp, sorted by time.
pub fn parse_lrc(text: &str) -> Vec<Line> {
    let mut out = Vec::new();
    for raw in text.lines() {
        let body = STAMP.replace_all(raw, "").trim().to_string();
        let body = if body.is_empty() { "♪".to_string() } else { body };
        for c in STAMP.captures_iter(raw) {
            let m: u64 = c[1].parse().unwrap_or(0);
            let s: f64 = c[2].parse().unwrap_or(0.0);
            out.push(Line { time_ms: m * 60_000 + (s * 1000.0).round() as u64, text: body.clone() });
        }
    }
    out.sort_by_key(|l| l.time_ms);
    out
}

// ---------------------------------------------------------------- 1. own files

fn lyric_files(dir: &Path, depth: u32, out: &mut Vec<PathBuf>) {
    let Ok(entries) = std::fs::read_dir(dir) else { return };
    for e in entries.flatten() {
        let p = e.path();
        if p.is_dir() {
            if depth < 3 {
                lyric_files(&p, depth + 1, out);
            }
        } else if let Some(ext) = p.extension().and_then(|x| x.to_str()) {
            if ext.eq_ignore_ascii_case("lrc") || ext.eq_ignore_ascii_case("txt") {
                out.push(p);
            }
        }
    }
}

fn from_folder(q: &Query) -> Found {
    let dir = folder();
    let _ = std::fs::create_dir_all(&dir);
    let mut files = Vec::new();
    lyric_files(&dir, 1, &mut files);
    if files.is_empty() {
        return Found::Nothing;
    }
    let (first, clean) = (q.first_artist(), q.clean_title());
    let want = [
        norm(&format!("{}{}", q.artist, q.title)),
        norm(&format!("{first}{}", q.title)),
        norm(&format!("{first}{clean}")),
        norm(&q.title),
        norm(&clean),
    ];
    let name = |p: &PathBuf| norm(p.file_stem().and_then(|s| s.to_str()).unwrap_or(""));
    for w in want.iter().filter(|w| !w.is_empty()) {
        if let Some(hit) = files.iter().find(|f| &name(f) == w) {
            let Ok(body) = std::fs::read_to_string(hit) else { continue };
            return if has_stamps(&body) { Found::Synced(body) } else { Found::Plain(body) };
        }
    }
    Found::Nothing
}

// ---------------------------------------------------------------- 2. LRCLIB

#[derive(Deserialize, Debug)]
#[serde(rename_all = "camelCase")]
struct LrclibHit {
    synced_lyrics: Option<String>,
    plain_lyrics: Option<String>,
    duration: Option<f64>,
}

async fn get_json<T: for<'de> Deserialize<'de>>(http: &reqwest::Client, url: &str, query: &[(&str, String)]) -> Option<T> {
    let r = http.get(url).query(query).send().await.ok()?;
    if !r.status().is_success() {
        return None;
    }
    r.json::<T>().await.ok()
}

async fn from_lrclib(http: &reqwest::Client, q: &Query) -> Found {
    const BASE: &str = "https://lrclib.net/api/";
    let (first, clean) = (q.first_artist(), q.clean_title());
    let secs = q.secs();
    let dur = format!("{}", secs.round() as u64);

    // Closest duration first, synced before plain; far-off durations are other songs.
    let pick = |mut list: Vec<LrclibHit>| -> Option<LrclibHit> {
        let near = |x: &LrclibHit| if secs > 0.0 { x.duration.map(|d| (d - secs).abs()).unwrap_or(0.0) } else { 0.0 };
        list.retain(|x| near(x) < 12.0);
        list.sort_by(|a, b| {
            let sa = a.synced_lyrics.as_deref().is_some_and(|s| !s.is_empty());
            let sb = b.synced_lyrics.as_deref().is_some_and(|s| !s.is_empty());
            sb.cmp(&sa).then(near(a).partial_cmp(&near(b)).unwrap_or(std::cmp::Ordering::Equal))
        });
        list.into_iter().next()
    };

    let mut plain: Option<String> = None;
    let mut consider = |hit: Option<LrclibHit>| -> Option<String> {
        let hit = hit?;
        if let Some(s) = hit.synced_lyrics.filter(|s| !s.trim().is_empty()) {
            return Some(s);
        }
        if plain.is_none() {
            plain = hit.plain_lyrics.filter(|s| !s.trim().is_empty());
        }
        None
    };

    if !q.album.is_empty() && secs > 0.0 {
        let hit = get_json::<LrclibHit>(http, &format!("{BASE}get"), &[
            ("artist_name", q.artist.clone()),
            ("track_name", q.title.clone()),
            ("album_name", q.album.clone()),
            ("duration", dur.clone()),
        ]).await;
        if let Some(s) = consider(hit) {
            return Found::Synced(s);
        }
    }
    let mut get = vec![("artist_name", first.clone()), ("track_name", clean.clone())];
    if secs > 0.0 {
        get.push(("duration", dur.clone()));
    }
    if let Some(s) = consider(get_json::<LrclibHit>(http, &format!("{BASE}get"), &get).await) {
        return Found::Synced(s);
    }
    let fields = get_json::<Vec<LrclibHit>>(http, &format!("{BASE}search"),
        &[("track_name", clean.clone()), ("artist_name", first.clone())]).await;
    if let Some(s) = consider(fields.and_then(pick)) {
        return Found::Synced(s);
    }
    let free = get_json::<Vec<LrclibHit>>(http, &format!("{BASE}search"), &[("q", format!("{clean} {first}"))]).await;
    if let Some(s) = consider(free.and_then(pick)) {
        return Found::Synced(s);
    }
    match plain {
        Some(p) => Found::Plain(p),
        None => Found::Nothing,
    }
}

// ---------------------------------------------------------------- 3. NetEase

#[derive(Deserialize)]
struct NeSearch {
    result: Option<NeResult>,
}
#[derive(Deserialize)]
struct NeResult {
    songs: Option<Vec<NeSong>>,
}
#[derive(Deserialize)]
struct NeSong {
    id: u64,
    name: String,
    #[serde(default)]
    artists: Vec<NeArtist>,
    #[serde(default)]
    duration: u64,
}
#[derive(Deserialize)]
struct NeArtist {
    name: String,
}
#[derive(Deserialize)]
struct NeLyric {
    lrc: Option<NeLrc>,
}
#[derive(Deserialize)]
struct NeLrc {
    lyric: Option<String>,
}

async fn from_netease(http: &reqwest::Client, q: &Query) -> Found {
    let (first, clean) = (q.first_artist(), q.clean_title());
    let (a, c) = (norm(&first), norm(&clean));
    if a.is_empty() || c.is_empty() {
        return Found::Nothing;
    }
    let secs = q.secs();
    let Some(search) = get_json::<NeSearch>(http, "https://music.163.com/api/search/get",
        &[("type", "1".into()), ("limit", "10".into()), ("s", format!("{first} {clean}"))]).await
    else {
        return Found::Nothing;
    };
    let songs = search.result.and_then(|r| r.songs).unwrap_or_default();
    let song = songs.into_iter().find(|s| {
        let name = norm(&s.name);
        let artists = norm(&s.artists.iter().map(|x| x.name.as_str()).collect::<String>());
        let len = s.duration as f64 / 1000.0;
        artists.contains(&a)
            && (name == c || name.starts_with(&c) || (c.starts_with(&name) && name.chars().count() > 2))
            && (secs <= 0.0 || len <= 0.0 || (len - secs).abs() < 12.0)
    });
    let Some(song) = song else { return Found::Nothing };
    let Some(lyr) = get_json::<NeLyric>(http, "https://music.163.com/api/song/lyric",
        &[("lv", "1".into()), ("id", song.id.to_string())]).await
    else {
        return Found::Nothing;
    };
    let text = lyr.lrc.and_then(|l| l.lyric).unwrap_or_default();
    // Drop the credit lines NetEase puts first ("作词 : …", "作曲 : …").
    static CREDIT: LazyLock<Regex> =
        LazyLock::new(|| Regex::new(r"^\s*(\[[^\]]*\])+\s*[一-鿿]+\s*[:：]").unwrap());
    let body: String = text.lines().filter(|l| !CREDIT.is_match(l)).collect::<Vec<_>>().join("\n");
    if parse_lrc(&body).iter().any(|l| l.text != "♪") { Found::Synced(body) } else { Found::Nothing }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn parses_multi_stamp_lines() {
        let l = parse_lrc("[00:02.00]b\n[00:01.50][00:03]a\n[00:04.00]");
        let got: Vec<_> = l.iter().map(|x| (x.time_ms, x.text.as_str())).collect();
        assert_eq!(got, vec![(1500, "a"), (2000, "b"), (3000, "a"), (4000, "♪")]);
    }

    #[test]
    fn cleans_query() {
        let q = Query {
            artist: "Макс Корж feat. Кто-то".into(),
            title: "Жить в кайф (Live) - Remastered".into(),
            album: String::new(),
            duration_ms: 0,
        };
        assert_eq!(q.first_artist(), "Макс Корж");
        assert_eq!(q.clean_title(), "Жить в кайф");
        assert_eq!(norm("Ёлка - Прованс!"), "елкапрованс");
    }
}
