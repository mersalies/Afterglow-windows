// `afterglow --spectrum N`: what cava does for Afterglow on Linux. Listens to
// the default output device (WASAPI loopback, so whatever plays is heard) and
// prints N bars per frame, 45 frames a second, in cava's raw ASCII format:
// "v;v;...;v;\n" with v in 0..1000. Audio.qml reads it unchanged.

#include <qt_windows.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <functiondiscoverykeys_devpkey.h>
#include <ksmedia.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <complex>
#include <string>
#include <vector>

namespace {

constexpr int kFft = 4096;
constexpr double kFps = 45.0;
constexpr double kLow = 40.0, kHigh = 12000.0;

template <class T> struct Com {
    T *p = nullptr;
    ~Com() { if (p) p->Release(); }
    T **operator&() { return &p; }
    T *operator->() const { return p; }
    explicit operator bool() const { return p != nullptr; }
};

void fft(std::vector<std::complex<float>> &a)
{
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        const float ang = -2.0f * 3.14159265358979f / float(len);
        const std::complex<float> wl(std::cos(ang), std::sin(ang));
        for (size_t i = 0; i < n; i += len) {
            std::complex<float> w(1, 0);
            for (size_t k = 0; k < len / 2; ++k) {
                const auto u = a[i + k], v = a[i + k + len / 2] * w;
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
                w *= wl;
            }
        }
    }
}

std::wstring defaultDeviceId(IMMDeviceEnumerator *en)
{
    Com<IMMDevice> dev;
    if (FAILED(en->GetDefaultAudioEndpoint(eRender, eConsole, &dev))) return {};
    LPWSTR id = nullptr;
    std::wstring out;
    if (SUCCEEDED(dev->GetId(&id)) && id) { out = id; CoTaskMemFree(id); }
    return out;
}

bool writeOut(HANDLE out, const std::string &s)
{
    DWORD written = 0;
    return WriteFile(out, s.data(), DWORD(s.size()), &written, nullptr) && written == s.size();
}

} // namespace

int runSpectrum(int bars)
{
    bars = std::clamp(bars, 1, 256);
    const HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (out == nullptr || out == INVALID_HANDLE_VALUE) return 1;
    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return 1;

    Com<IMMDeviceEnumerator> en;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en)))) return 1;
    Com<IMMDevice> dev;
    if (FAILED(en->GetDefaultAudioEndpoint(eRender, eConsole, &dev))) return 2;
    const std::wstring devId = defaultDeviceId(en.p);
    Com<IAudioClient> client;
    if (FAILED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void **>(&client)))) return 2;
    WAVEFORMATEX *wf = nullptr;
    if (FAILED(client->GetMixFormat(&wf))) return 2;

    bool isFloat = wf->wFormatTag == WAVE_FORMAT_IEEE_FLOAT;
    if (wf->wFormatTag == WAVE_FORMAT_EXTENSIBLE) {
        auto *ext = reinterpret_cast<WAVEFORMATEXTENSIBLE *>(wf);
        isFloat = IsEqualGUID(ext->SubFormat, KSDATAFORMAT_SUBTYPE_IEEE_FLOAT);
    }
    const int channels = wf->nChannels;
    const int bits = wf->wBitsPerSample;
    const double rate = wf->nSamplesPerSec;

    if (FAILED(client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, 10000000, 0, wf, nullptr))) {
        CoTaskMemFree(wf);
        return 2;
    }
    CoTaskMemFree(wf);
    Com<IAudioCaptureClient> capture;
    if (FAILED(client->GetService(IID_PPV_ARGS(&capture)))) return 2;
    if (FAILED(client->Start())) return 2;

    // Ring of mono samples, newest last.
    std::vector<float> ring(kFft, 0.0f);
    size_t head = 0;
    auto push = [&](float v) { ring[head] = v; head = (head + 1) % kFft; };

    std::vector<float> window(kFft);
    for (int i = 0; i < kFft; ++i) window[i] = 0.5f * (1.0f - std::cos(2.0f * 3.14159265f * i / (kFft - 1)));

    // Log-spaced bar edges as FFT bins; each bar gets at least one bin.
    std::vector<int> lo(bars), hi(bars);
    std::vector<float> eq(bars);
    const double binHz = rate / kFft;
    for (int b = 0; b < bars; ++b) {
        const double f0 = kLow * std::pow(kHigh / kLow, double(b) / bars);
        const double f1 = kLow * std::pow(kHigh / kLow, double(b + 1) / bars);
        lo[b] = std::max(1, int(std::floor(f0 / binHz)));
        hi[b] = std::max(lo[b] + 1, int(std::ceil(f1 / binHz)));
        hi[b] = std::min(hi[b], kFft / 2);
        // Music is loudest low down: lift the treble like cava's equaliser does.
        eq[b] = float(std::pow((f0 + f1) / 2.0 / kLow, 0.45));
    }

    std::vector<std::complex<float>> buf(kFft);
    std::vector<float> level(bars, 0.0f), fall(bars, 0.0f);
    double sens = 1.0;
    const auto frame = std::chrono::duration<double>(1.0 / kFps);
    auto nextFrame = std::chrono::steady_clock::now();
    auto lastDeviceCheck = nextFrame;

    for (;;) {
        // Drain what the device has captured since the last frame.
        UINT32 packet = 0;
        for (;;) {
            HRESULT hr = capture->GetNextPacketSize(&packet);
            if (hr == AUDCLNT_E_DEVICE_INVALIDATED) return 3;
            if (FAILED(hr) || packet == 0) break;
            BYTE *data = nullptr;
            UINT32 frames = 0;
            DWORD flags = 0;
            if (FAILED(capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr))) break;
            const bool silent = flags & AUDCLNT_BUFFERFLAGS_SILENT;
            for (UINT32 f = 0; f < frames; ++f) {
                float sum = 0;
                if (!silent) {
                    for (int c = 0; c < channels; ++c) {
                        const size_t idx = size_t(f) * channels + c;
                        if (isFloat && bits == 32) sum += reinterpret_cast<const float *>(data)[idx];
                        else if (bits == 16) sum += reinterpret_cast<const int16_t *>(data)[idx] / 32768.0f;
                        else if (bits == 32) sum += reinterpret_cast<const int32_t *>(data)[idx] / 2147483648.0f;
                        else if (bits == 24) {
                            const BYTE *s = data + idx * 3;
                            const int32_t v = (int32_t(s[2]) << 24 | int32_t(s[1]) << 16 | int32_t(s[0]) << 8) >> 8;
                            sum += v / 8388608.0f;
                        }
                    }
                }
                push(channels ? sum / channels : 0.0f);
            }
            capture->ReleaseBuffer(frames);
        }

        // Spectrum of the newest kFft samples.
        for (int i = 0; i < kFft; ++i) buf[i] = {ring[(head + i) % kFft] * window[i], 0.0f};
        fft(buf);
        std::vector<float> raw(bars);
        float peak = 0;
        for (int b = 0; b < bars; ++b) {
            float m = 0;
            for (int k = lo[b]; k < hi[b]; ++k) m = std::max(m, std::abs(buf[k]));
            raw[b] = m / (kFft / 4.0f) * eq[b];
            peak = std::max(peak, raw[b]);
        }

        // Autosens: loud parts just touch the top, quiet music still moves.
        std::string line;
        line.reserve(bars * 5 + 2);
        bool over = false;
        for (int b = 0; b < bars; ++b) {
            float v = float(raw[b] * sens);
            if (v > 1.0f) { over = true; v = 1.0f; }
            // Rise at once, fall with gravity (cava's smoothing, roughly).
            if (v >= level[b]) { level[b] = v; fall[b] = 0; }
            else { fall[b] += 0.012f; level[b] = std::max(v, level[b] - fall[b] * fall[b] * 6.0f - 0.004f); }
            line += std::to_string(int(std::lround(std::clamp(level[b], 0.0f, 1.0f) * 1000)));
            line += ';';
        }
        line += '\n';
        if (over) sens *= 0.985;
        else if (peak > 1e-4f) sens = std::min(sens * 1.002, 2000.0);
        if (!writeOut(out, line)) return 0; // Afterglow went away

        const auto now = std::chrono::steady_clock::now();
        if (now - lastDeviceCheck > std::chrono::seconds(2)) {
            lastDeviceCheck = now;
            if (defaultDeviceId(en.p) != devId) return 4; // headphones plugged in etc.: restart on the new device
        }
        nextFrame += std::chrono::duration_cast<std::chrono::steady_clock::duration>(frame);
        if (nextFrame < now) nextFrame = now;
        const auto wait = std::chrono::duration_cast<std::chrono::milliseconds>(nextFrame - now).count();
        if (wait > 0) Sleep(DWORD(wait));
    }
}
