//! What the music sounds like right now, for everything that moves with it.
//! Listens to the default output device (WASAPI loopback: whatever plays is
//! heard), 24 log-spaced bars from 40 Hz to 12 kHz, 45 frames a second, with
//! automatic sensitivity, plus bass level and kick detection. Emits
//! `audio://levels` while something plays.

use serde::Serialize;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::Arc;
use tauri::{AppHandle, Emitter};

pub const EVENT: &str = "audio://levels";
pub const BARS: usize = 24;
const FFT: usize = 4096;
const FPS: f64 = 45.0;
const LOW: f64 = 40.0;
const HIGH: f64 = 12000.0;

#[derive(Serialize, Clone)]
#[serde(rename_all = "camelCase")]
pub struct Levels {
    /// 0..1 per bar, low to high.
    pub bars: Vec<f32>,
    /// 0..1, low-frequency energy (the first four bars).
    pub bass: f32,
    /// 0..1, overall energy.
    pub energy: f32,
    /// Set on the frame a kick is heard: its strength, 0..1.
    pub kick: Option<f32>,
}

/// Turns raw spectra into bars: log bands, treble lift, autosens, cava-like
/// fall-off; then bass and kicks. Kept apart from the capture so it can be tested.
pub struct Analyzer {
    lo: Vec<usize>,
    hi: Vec<usize>,
    eq: Vec<f32>,
    level: Vec<f32>,
    fall: Vec<f32>,
    sens: f64,
    bass_avg: f32,
    since_kick_ms: f64,
}

impl Analyzer {
    pub fn new(rate: f64) -> Self {
        let bin_hz = rate / FFT as f64;
        let (mut lo, mut hi, mut eq) = (vec![0; BARS], vec![0; BARS], vec![0.0; BARS]);
        for b in 0..BARS {
            let f0 = LOW * (HIGH / LOW).powf(b as f64 / BARS as f64);
            let f1 = LOW * (HIGH / LOW).powf((b + 1) as f64 / BARS as f64);
            lo[b] = ((f0 / bin_hz).floor() as usize).max(1);
            hi[b] = ((f1 / bin_hz).ceil() as usize).max(lo[b] + 1).min(FFT / 2);
            // Music is loudest low down: lift the treble like cava's equaliser.
            eq[b] = ((f0 + f1) / 2.0 / LOW).powf(0.45) as f32;
        }
        Analyzer { lo, hi, eq, level: vec![0.0; BARS], fall: vec![0.0; BARS], sens: 1.0, bass_avg: 0.0, since_kick_ms: 1e9 }
    }

    /// `mags`: magnitudes of the FFT bins (FFT/2 of them), one frame.
    pub fn frame(&mut self, mags: &[f32], frame_ms: f64) -> Levels {
        let mut raw = [0f32; BARS];
        let mut peak = 0f32;
        for b in 0..BARS {
            let m = mags[self.lo[b]..self.hi[b]].iter().cloned().fold(0f32, f32::max);
            raw[b] = m / (FFT as f32 / 4.0) * self.eq[b];
            peak = peak.max(raw[b]);
        }
        let mut over = false;
        for b in 0..BARS {
            let mut v = (raw[b] as f64 * self.sens) as f32;
            if v > 1.0 {
                over = true;
                v = 1.0;
            }
            // Rise at once, fall with gravity.
            if v >= self.level[b] {
                self.level[b] = v;
                self.fall[b] = 0.0;
            } else {
                self.fall[b] += 0.012;
                self.level[b] = v.max(self.level[b] - self.fall[b] * self.fall[b] * 6.0 - 0.004);
            }
        }
        // Autosens: loud parts just touch the top, quiet music still moves.
        if over {
            self.sens *= 0.985;
        } else if peak > 1e-4 {
            self.sens = (self.sens * 1.002).min(2000.0);
        }

        let bars: Vec<f32> = self.level.iter().map(|v| v.clamp(0.0, 1.0)).collect();
        let energy = bars.iter().sum::<f32>() / BARS as f32;
        let bass = (bars[0] + bars[1] + bars[2] + bars[3]) / 4.0;
        // A kick: bass jumping well above its recent average.
        self.since_kick_ms += frame_ms;
        let kick = if bass > self.bass_avg * 1.35 + 0.08 && self.since_kick_ms > 180.0 {
            self.since_kick_ms = 0.0;
            Some((bass - self.bass_avg + 0.3).min(1.0))
        } else {
            None
        };
        self.bass_avg = self.bass_avg * 0.94 + bass * 0.06;
        Levels { bars, bass, energy, kick }
    }

    pub fn silence() -> Levels {
        Levels { bars: vec![0.0; BARS], bass: 0.0, energy: 0.0, kick: None }
    }
}

/// Runs for the life of the app. `playing` says whether anyone wants levels;
/// while nothing plays, one silent frame is sent and the capture idles.
pub fn spawn(app: AppHandle, playing: Arc<AtomicBool>) {
    std::thread::Builder::new()
        .name("audio".into())
        .spawn(move || platform::run(app, playing))
        .expect("audio thread");
}

fn emit(app: &AppHandle, l: &Levels) {
    let _ = app.emit(EVENT, l);
}

#[cfg(windows)]
mod platform {
    use super::*;
    use rustfft::{FftPlanner, num_complex::Complex};
    use std::time::{Duration, Instant};
    use windows::Win32::Media::Audio::{
        AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, IAudioCaptureClient, IAudioClient,
        IMMDeviceEnumerator, MMDeviceEnumerator, eConsole, eRender,
    };
    use windows::Win32::System::Com::{
        CLSCTX_ALL, COINIT_MULTITHREADED, CoCreateInstance, CoInitializeEx, CoTaskMemFree,
    };

    const BUFFERFLAGS_SILENT: u32 = 2;
    const WAVE_FORMAT_IEEE_FLOAT: u16 = 3;
    const WAVE_FORMAT_EXTENSIBLE: u16 = 0xFFFE;

    pub fn run(app: AppHandle, playing: Arc<AtomicBool>) {
        unsafe {
            let _ = CoInitializeEx(None, COINIT_MULTITHREADED);
        }
        loop {
            // Returns when the device changes or fails: start over on the new one.
            if let Err(e) = capture(&app, &playing) {
                eprintln!("afterglow: audio capture: {e}");
            }
            emit(&app, &Analyzer::silence());
            std::thread::sleep(Duration::from_secs(2));
        }
    }

    fn default_device_id(en: &IMMDeviceEnumerator) -> String {
        unsafe {
            let Ok(dev) = en.GetDefaultAudioEndpoint(eRender, eConsole) else { return String::new() };
            let Ok(id) = dev.GetId() else { return String::new() };
            let s = id.to_string().unwrap_or_default();
            CoTaskMemFree(Some(id.0 as _));
            s
        }
    }

    fn capture(app: &AppHandle, playing: &AtomicBool) -> windows::core::Result<()> {
        unsafe {
            let en: IMMDeviceEnumerator = CoCreateInstance(&MMDeviceEnumerator, None, CLSCTX_ALL)?;
            let dev = en.GetDefaultAudioEndpoint(eRender, eConsole)?;
            let dev_id = default_device_id(&en);
            let client: IAudioClient = dev.Activate(CLSCTX_ALL, None)?;
            let wf = client.GetMixFormat()?;
            let tag = (*wf).wFormatTag;
            let channels = (*wf).nChannels as usize;
            let bits = (*wf).wBitsPerSample;
            let rate = (*wf).nSamplesPerSec as f64;
            let is_float = match tag {
                WAVE_FORMAT_IEEE_FLOAT => true,
                // WAVEFORMATEXTENSIBLE: SubFormat starts at byte 24; KSDATAFORMAT_SUBTYPE_IEEE_FLOAT is {00000003-…}.
                WAVE_FORMAT_EXTENSIBLE => std::ptr::read_unaligned((wf as *const u8).add(24) as *const u32) == 3,
                _ => false,
            };
            let init = client.Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, 10_000_000, 0, wf, None);
            CoTaskMemFree(Some(wf as _));
            init?;
            let cap: IAudioCaptureClient = client.GetService()?;
            client.Start()?;

            let mut ring = vec![0f32; FFT];
            let mut head = 0usize;
            let window: Vec<f32> = (0..FFT)
                .map(|i| 0.5 * (1.0 - (2.0 * std::f32::consts::PI * i as f32 / (FFT - 1) as f32).cos()))
                .collect();
            let fft = FftPlanner::<f32>::new().plan_fft_forward(FFT);
            let mut buf = vec![Complex::new(0f32, 0f32); FFT];
            let mut mags = vec![0f32; FFT / 2];
            let mut an = Analyzer::new(rate);
            let frame = Duration::from_secs_f64(1.0 / FPS);
            let mut next = Instant::now();
            let mut last_check = next;
            let mut quiet_sent = false;

            loop {
                // Drain everything captured since the last frame.
                loop {
                    let packet = cap.GetNextPacketSize()?;
                    if packet == 0 {
                        break;
                    }
                    let mut data: *mut u8 = std::ptr::null_mut();
                    let mut frames = 0u32;
                    let mut flags = 0u32;
                    cap.GetBuffer(&mut data, &mut frames, &mut flags, None, None)?;
                    let silent = flags & BUFFERFLAGS_SILENT != 0;
                    for f in 0..frames as usize {
                        let mut sum = 0f32;
                        if !silent && channels > 0 {
                            for c in 0..channels {
                                let i = f * channels + c;
                                sum += match (is_float, bits) {
                                    (true, 32) => *(data as *const f32).add(i),
                                    (_, 16) => *(data as *const i16).add(i) as f32 / 32768.0,
                                    (false, 32) => *(data as *const i32).add(i) as f32 / 2147483648.0,
                                    (_, 24) => {
                                        let s = data.add(i * 3);
                                        let v = ((*s.add(2) as i32) << 24 | (*s.add(1) as i32) << 16 | (*s as i32) << 8) >> 8;
                                        v as f32 / 8388608.0
                                    }
                                    _ => 0.0,
                                };
                            }
                            sum /= channels as f32;
                        }
                        ring[head] = sum;
                        head = (head + 1) % FFT;
                    }
                    cap.ReleaseBuffer(frames)?;
                }

                if playing.load(Ordering::Relaxed) {
                    quiet_sent = false;
                    for i in 0..FFT {
                        buf[i] = Complex::new(ring[(head + i) % FFT] * window[i], 0.0);
                    }
                    fft.process(&mut buf);
                    for (m, c) in mags.iter_mut().zip(buf.iter()) {
                        *m = c.norm();
                    }
                    emit(app, &an.frame(&mags, 1000.0 / FPS));
                } else if !quiet_sent {
                    quiet_sent = true;
                    emit(app, &Analyzer::silence());
                }

                let now = Instant::now();
                if now - last_check > Duration::from_secs(2) {
                    last_check = now;
                    if default_device_id(&en) != dev_id {
                        let _ = client.Stop();
                        return Ok(()); // headphones plugged in etc.
                    }
                }
                next += frame;
                if next < now {
                    next = now;
                }
                // Idle more slowly while nothing plays; the buffer holds a second.
                let wait = if quiet_sent { Duration::from_millis(250) } else { next - now };
                std::thread::sleep(wait);
            }
        }
    }
}

#[cfg(not(windows))]
mod platform {
    use super::*;
    // PipeWire capture is not written yet: everything stays still.
    pub fn run(app: AppHandle, _playing: Arc<AtomicBool>) {
        emit(&app, &Analyzer::silence());
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn detects_a_kick_and_levels_stay_in_range() {
        let mut an = Analyzer::new(48000.0);
        let quiet = vec![0.0f32; FFT / 2];
        let mut loud = vec![0.0f32; FFT / 2];
        for m in loud.iter_mut().take(12) {
            *m = 1000.0; // low bins: bass
        }
        for _ in 0..30 {
            an.frame(&quiet, 22.0);
        }
        let hit = an.frame(&loud, 22.0);
        assert!(hit.kick.is_some(), "kick expected");
        assert!(hit.bass > 0.5);
        assert!(hit.bars.iter().all(|v| (0.0..=1.0).contains(v)));
        // No second kick within 180 ms.
        assert!(an.frame(&loud, 22.0).kick.is_none());
    }
}
