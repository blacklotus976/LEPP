// CardInput.cpp -- see CardInput.h.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "CardInput.h"
#include "PedalCaptureDevice.h"
#include <windows.h>
#include <Audioclient.h>
#include <mmdeviceapi.h>
#include <mmreg.h>
#include <ksmedia.h>
#include <functiondiscoverykeys_devpkey.h>

namespace lepp_rec {
namespace {
const CLSID kEnumerator = __uuidof(MMDeviceEnumerator);
const IID kEnumeratorI = __uuidof(IMMDeviceEnumerator);
const IID kClient = __uuidof(IAudioClient);
const IID kCapture = __uuidof(IAudioCaptureClient);
template <class T> void drop(T*& p) { if (p) { p->Release(); p = nullptr; } }
std::wstring wide(const std::string& s) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w((size_t)std::max(0, n - 1), L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    return w;
}
} // namespace

std::vector<CardInput::Device> CardInput::list() {
    std::vector<Device> v;
    for (const auto& d : PedalCaptureDevice::listCaptureDevices()) v.push_back({ d.name, d.id });
    v.push_back({ "What the computer is playing", "loopback" });
    return v;
}

bool CardInput::open(const Device& device, int sampleRate, std::string& err) {
    close();
    if (m_ring.empty()) m_ring.assign(kCapacity, 0.0f);
    m_device = device;
    m_rate = sampleRate > 0 ? sampleRate : 48000;
    m_write.store(0); m_read.store(0); m_lost.store(0); m_primed = false;
    m_openState.store(0);
    m_keep.store(true);
    m_thread = std::thread(&CardInput::loop, this);
    for (int i = 0; i < 400 && m_openState.load() == 0; ++i) Sleep(5);
    if (m_openState.load() != 1) {
        err = m_openState.load() == 0 ? "The sound card did not answer." : m_openError;
        close();
        return false;
    }
    return true;
}

void CardInput::close() {
    m_keep.store(false);
    if (m_thread.joinable()) m_thread.join();
    m_running.store(false);
    peakL.store(0.0f); peakR.store(0.0f);
}

void CardInput::loop() {
    const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IMMDeviceEnumerator* en = nullptr; IMMDevice* dev = nullptr; IAudioClient* client = nullptr; IAudioCaptureClient* cap = nullptr;
    const bool loopback = m_device.id == "loopback";
    const auto failed = [&](const char* what, HRESULT hr) {
        char b[220];
        sprintf_s(b, "%s (0x%08lX)", what, (unsigned long)hr);
        m_openError = b;
        m_openState.store(-1);
    };
    do {
        HRESULT hr = CoCreateInstance(kEnumerator, nullptr, CLSCTX_ALL, kEnumeratorI, (void**)&en);
        if (FAILED(hr)) { failed("Windows audio devices are not available", hr); break; }
        hr = loopback ? en->GetDefaultAudioEndpoint(eRender, eConsole, &dev)
                      : m_device.id.empty() ? en->GetDefaultAudioEndpoint(eCapture, eConsole, &dev)
                                            : en->GetDevice(wide(m_device.id).c_str(), &dev);
        if (FAILED(hr)) { failed("That input is not there any more", hr); break; }
        hr = dev->Activate(kClient, CLSCTX_ALL, nullptr, (void**)&client);
        if (FAILED(hr)) { failed("Could not open that input", hr); break; }
        // Ask for the card's own signal: no Windows noise suppression or automatic gain.
        const auto askRaw = [&] {
            IAudioClient2* c2 = nullptr;
            bool raw = false;
            if (!loopback && SUCCEEDED(client->QueryInterface(__uuidof(IAudioClient2), (void**)&c2))) {
                AudioClientProperties pr{};
                pr.cbSize = sizeof(pr);
                pr.eCategory = AudioCategory_Media;
                pr.Options = AUDCLNT_STREAMOPTIONS_RAW;
                raw = SUCCEEDED(c2->SetClientProperties(&pr));
                c2->Release();
            }
            return raw;
        };
        bool raw = askRaw();
        WAVEFORMATEXTENSIBLE f{};
        f.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
        f.Format.nChannels = 2;
        f.Format.nSamplesPerSec = (DWORD)m_rate;
        f.Format.wBitsPerSample = 32;
        f.Format.nBlockAlign = 8;
        f.Format.nAvgBytesPerSec = (DWORD)m_rate * 8;
        f.Format.cbSize = sizeof(f) - sizeof(WAVEFORMATEX);
        f.Samples.wValidBitsPerSample = 32;
        f.dwChannelMask = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT;
        f.SubFormat = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
        const DWORD flags = AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY | (loopback ? AUDCLNT_STREAMFLAGS_LOOPBACK : 0);
        hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 1000000 /* 100 ms */, 0, &f.Format, nullptr);
        if (FAILED(hr) && raw) {   // this driver refuses raw: the ordinary stream then
            raw = false;
            drop(client);
            if (SUCCEEDED(dev->Activate(kClient, CLSCTX_ALL, nullptr, (void**)&client)))
                hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 1000000, 0, &f.Format, nullptr);
        }
        rawMode.store(raw);
        if (FAILED(hr)) {
            failed(hr != AUDCLNT_E_DEVICE_IN_USE ? "The card refused the stream" : loopback ? "The sound output holds the card exclusively: choose WASAPI shared or PortAudio as output to record what the computer plays" : "Another program or LEPP input holds this card exclusively", hr);
            break;
        }
        hr = client->GetService(kCapture, (void**)&cap);
        if (FAILED(hr)) { failed("The card gave no capture service", hr); break; }
        hr = client->Start();
        if (FAILED(hr)) { failed("The card would not start", hr); break; }
        m_running.store(true);
        m_openState.store(1);
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
        while (m_keep.load()) {
            UINT32 packet = 0;
            if (FAILED(cap->GetNextPacketSize(&packet))) break;
            if (packet == 0) { Sleep(2); continue; }
            BYTE* data = nullptr; UINT32 frames = 0; DWORD fl = 0;
            if (FAILED(cap->GetBuffer(&data, &frames, &fl, nullptr, nullptr))) break;
            const size_t n = (size_t)frames * 2, w = m_write.load(std::memory_order_relaxed);
            const size_t room = kCapacity - (w - m_read.load(std::memory_order_acquire));
            if (n > room) m_lost.fetch_add(frames);
            else {
                const float* in = (fl & AUDCLNT_BUFFERFLAGS_SILENT) ? nullptr : reinterpret_cast<const float*>(data);
                for (size_t i = 0; i < n; ++i) m_ring[(w + i) & (kCapacity - 1)] = in ? in[i] : 0.0f;
                m_write.store(w + n, std::memory_order_release);
            }
            cap->ReleaseBuffer(frames);
        }
        client->Stop();
    } while (false);
    m_running.store(false);
    drop(cap); drop(client); drop(dev); drop(en);
    if (SUCCEEDED(co)) CoUninitialize();
}

void CardInput::pull(float* out, size_t frames) {
    const size_t n = frames * 2, w = m_write.load(std::memory_order_acquire);
    size_t r = m_read.load(std::memory_order_relaxed);
    if (m_flush.exchange(false, std::memory_order_relaxed)) { r = w; m_primed = false; }
    size_t avail = w - r;
    // Two clocks: if the card runs ahead of the output, skip back to a short lag.
    const size_t maxLag = (size_t)m_rate * 2 / 5 + n;      // 200 ms of stereo
    if (avail > maxLag) { const size_t skip = avail - n * 2; m_lost.fetch_add(skip / 2, std::memory_order_relaxed); r += skip; avail -= skip; }
    // Start only with a little in hand, or every block would underrun by a bit.
    if (!m_primed && avail >= n * 2) m_primed = true;
    if (!m_primed || avail < n) {
        if (m_primed) m_lost.fetch_add(frames, std::memory_order_relaxed);
        m_primed = false;
        std::memset(out, 0, n * sizeof(float));
        m_read.store(r, std::memory_order_release);
    } else {
        for (size_t i = 0; i < n; ++i) out[i] = m_ring[(r + i) & (kCapacity - 1)];
        m_read.store(r + n, std::memory_order_release);
    }
    const float g = gain.load(std::memory_order_relaxed);
    for (size_t i = 0; i < n; ++i) out[i] *= g;
    fx.process(out, frames);
    float pl = 0.0f, pr = 0.0f;
    for (size_t i = 0; i < frames; ++i) { pl = std::max(pl, std::fabs(out[2 * i])); pr = std::max(pr, std::fabs(out[2 * i + 1])); }
    if (pl > peakL.load(std::memory_order_relaxed)) peakL.store(pl, std::memory_order_relaxed);
    if (pr > peakR.load(std::memory_order_relaxed)) peakR.store(pr, std::memory_order_relaxed);
}

} // namespace lepp_rec
