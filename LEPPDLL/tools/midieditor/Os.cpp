// Os.cpp -- the only file of lepp_midieditor.exe that sees <windows.h>.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "ole32.lib")
#include <filesystem>
#include "Os.h"
#pragma comment(lib, "winmm.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "shell32.lib")

namespace {
HANDLE g_event = nullptr;
std::wstring wide(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    w.resize((size_t)n - 1);
    return w;
}
std::string utf8(const wchar_t* w) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    std::string s((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    s.resize((size_t)n - 1);
    return s;
}
std::wstring wideFilter(const char* filter) {   // "Name\0*.ext\0\0"
    std::wstring out;
    for (const char* p = filter; *p;) {
        out += wide(p);
        out.push_back(L'\0');
        p += strlen(p) + 1;
    }
    out.push_back(L'\0');
    return out;
}
} // namespace

namespace os {

medlink::Shared* openLink(const char* name) {
    HANDLE map = OpenFileMappingA(FILE_MAP_ALL_ACCESS, FALSE, name);
    if (!map) return nullptr;
    void* view = MapViewOfFile(map, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(medlink::Shared));
    CloseHandle(map);
    auto* s = static_cast<medlink::Shared*>(view);
    if (s && (s->magic != medlink::kMagic || s->version != medlink::kVersion)) { UnmapViewOfFile(view); return nullptr; }
    if (s) g_event = OpenEventA(EVENT_MODIFY_STATE, FALSE, s->eventName);
    return s;
}
void notifyLink(medlink::Shared*) { if (g_event) SetEvent(g_event); }
bool parentAlive(unsigned long pid) {
    HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, pid);
    if (!h) return false;
    const bool alive = WaitForSingleObject(h, 0) == WAIT_TIMEOUT;
    CloseHandle(h);
    return alive;
}
void highResTimer(bool on) { if (on) timeBeginPeriod(1); else timeEndPeriod(1); }
void raiseThreadPriority() { SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL); }
void sleepMs(int ms) { Sleep((DWORD)ms); }

bool writeMp3(const std::string& path, const std::vector<short>& pcm, int rate, std::string& err) {
    err = "Windows could not encode the MP3.";
    const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(MFStartup(MF_VERSION))) { if (SUCCEEDED(co)) CoUninitialize(); return false; }
    IMFSinkWriter* w = nullptr; IMFMediaType* out = nullptr; IMFMediaType* in = nullptr;
    bool ok = false;
    DWORD stream = 0;
    do {
        if (FAILED(MFCreateSinkWriterFromURL(wide(path).c_str(), nullptr, nullptr, &w))) { err = "Could not write the file. Is it open in another program?"; break; }
        if (FAILED(MFCreateMediaType(&out))) break;
        out->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio); out->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_MP3);
        out->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2); out->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, (UINT32)rate);
        out->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 320000 / 8);
        if (FAILED(w->AddStream(out, &stream))) break;
        if (FAILED(MFCreateMediaType(&in))) break;
        in->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio); in->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
        in->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2); in->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, (UINT32)rate);
        in->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16); in->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 4);
        in->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, (UINT32)rate * 4);
        if (FAILED(w->SetInputMediaType(stream, in, nullptr))) break;
        if (FAILED(w->BeginWriting())) break;
        const size_t chunk = (size_t)rate * 2;   // a second at a time
        bool fine = true;
        for (size_t at = 0; at < pcm.size() && fine; at += chunk) {
            const size_t n = std::min(chunk, pcm.size() - at);
            IMFMediaBuffer* buf = nullptr; IMFSample* s = nullptr; BYTE* data = nullptr;
            fine = SUCCEEDED(MFCreateMemoryBuffer((DWORD)(n * 2), &buf)) && SUCCEEDED(buf->Lock(&data, nullptr, nullptr));
            if (fine) { memcpy(data, pcm.data() + at, n * 2); buf->Unlock(); buf->SetCurrentLength((DWORD)(n * 2)); fine = SUCCEEDED(MFCreateSample(&s)); }
            if (fine) {
                s->AddBuffer(buf);
                s->SetSampleTime((LONGLONG)(at / 2) * 10000000LL / rate);
                s->SetSampleDuration((LONGLONG)(n / 2) * 10000000LL / rate);
                fine = SUCCEEDED(w->WriteSample(stream, s));
            }
            if (s) s->Release();
            if (buf) buf->Release();
        }
        if (!fine || FAILED(w->Finalize())) break;
        ok = true; err.clear();
    } while (false);
    if (in) in->Release();
    if (out) out->Release();
    if (w) w->Release();
    MFShutdown();
    if (SUCCEEDED(co)) CoUninitialize();
    return ok;
}
void revealFile(const std::string& path) {
    std::wstring p = wide(path);
    for (wchar_t& c : p) if (c == L'/') c = L'\\';
    const std::wstring args = L"/select,\"" + p + L"\"";
    ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
}
void openDocument(const std::string& path) { ShellExecuteW(nullptr, L"open", wide(path).c_str(), nullptr, nullptr, SW_SHOWNORMAL); }
std::string openFile(const char* filter, const char* title) {
    wchar_t file[2048] = { 0 };
    const std::wstring f = wideFilter(filter), t = wide(title);
    OPENFILENAMEW o{}; o.lStructSize = sizeof(o); o.lpstrFilter = f.c_str(); o.lpstrFile = file; o.nMaxFile = 2048; o.lpstrTitle = t.c_str();
    o.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    return GetOpenFileNameW(&o) ? utf8(file) : std::string();
}
std::string saveFile(const std::string& suggested, const char* filter, const char* defExt, const char* title) {
    wchar_t file[2048] = { 0 };
    const std::wstring s = wide(suggested), f = wideFilter(filter), t = wide(title), e = wide(defExt);
    wcsncpy_s(file, s.c_str(), _TRUNCATE);
    OPENFILENAMEW o{}; o.lStructSize = sizeof(o); o.lpstrFilter = f.c_str(); o.lpstrFile = file; o.nMaxFile = 2048; o.lpstrTitle = t.c_str(); o.lpstrDefExt = e.c_str();
    o.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    return GetSaveFileNameW(&o) ? utf8(file) : std::string();
}
bool fileExists(const std::string& path) { std::error_code ec; return std::filesystem::exists(std::filesystem::u8path(path), ec); }
void removeFile(const std::string& path) { std::error_code ec; std::filesystem::remove(std::filesystem::u8path(path), ec); }
long long fileTime(const std::string& path) {
    std::error_code ec;
    const auto t = std::filesystem::last_write_time(std::filesystem::u8path(path), ec);
    return ec ? 0 : (long long)t.time_since_epoch().count();
}
int monitorWorkWidth() {
    RECT r{};
    SystemParametersInfoA(SPI_GETWORKAREA, 0, &r, 0);
    return r.right - r.left;
}

} // namespace os
