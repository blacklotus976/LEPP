// WinOs.cpp -- see WinOs.h. The only file of LEPP Studio that includes <windows.h>.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <psapi.h>
#include <intrin.h>
#include <tlhelp32.h>
#include <dxgi1_4.h>
#pragma comment(lib, "dxgi.lib")
#include <ctime>
#include <iostream>
#include "WinOs.h"
#include <thread>
#include <shobjidl.h>
#include "ControlConfig.h"

namespace os {

std::string exeDir() {
    char p[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, p, MAX_PATH);
    std::string s = p;
    return s.substr(0, s.find_last_of("\\/"));
}

bool fileExists(const std::string& p) {
    const DWORD a = GetFileAttributesA(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

bool ensureEngineDll(const std::string& dir0) {
    ControlConfig& cfg = ControlConfig::instance();
    cfg.load(dir0 + "\\lepp_control.json");
    if (cfg.engineDllDir.empty()) cfg.engineDllDir = dir0;
    for (;;) {
        const std::string dir = cfg.engineDllDir, dll = dir + "\\lepp.dll";
        std::string problem;
        if (fileExists(dll)) {
            SetDllDirectoryA(dir.c_str());   // its dependencies (portaudio, fftw, raylib...) live there too
            if (LoadLibraryExA(dll.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH)) { cfg.save(); return true; }
            problem = "lepp.dll in\n" + dir + "\nexists but could not be loaded (error " + std::to_string(GetLastError()) +
                      "; a dependency such as portaudio.dll may be missing).";
        } else {
            problem = "The LEPP engine (lepp.dll) was not found in:\n" + dir;
        }
        const std::string msg = problem + "\n\nClick OK to point to lepp.dll.";
        if (MessageBoxA(nullptr, msg.c_str(), "LEPP Studio - engine DLL", MB_OKCANCEL | MB_ICONWARNING) != IDOK) return false;
        const std::string picked = openFile("LEPP engine (lepp.dll)\0lepp.dll\0All DLLs (*.dll)\0*.dll\0", "Point LEPP Studio to lepp.dll");
        if (picked.empty()) return false;
        cfg.engineDllDir = picked.substr(0, picked.find_last_of("\\/"));
    }
}

std::string openFile(const char* filter, const char* title) {
    char file[MAX_PATH] = {};
    OPENFILENAMEA ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.lpstrFilter = filter;
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = title;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    return GetOpenFileNameA(&ofn) ? std::string(file) : std::string();
}

std::string saveFile(const std::string& suggested, const char* filter, const char* defExt, const char* title) {
    char file[MAX_PATH] = {};
    strncpy_s(file, suggested.c_str(), _TRUNCATE);
    OPENFILENAMEA ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.lpstrFilter = filter;
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = title;
    ofn.lpstrDefExt = defExt;
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    return GetSaveFileNameA(&ofn) ? std::string(file) : std::string();
}

std::string pickFolder(const char* title) {
    // The old SHBrowseForFolder needs an STA COM thread; Studio's main thread is
    // not one, so the dialog could hang. The modern folder dialog runs on its
    // OWN thread set up for it, and we wait for the answer.
    std::string result;
    std::wstring wtitle;
    for (const char* c = title ? title : ""; *c; ++c) wtitle.push_back((wchar_t)(unsigned char)*c);
    std::thread t([&] {
        if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))) return;
        IFileOpenDialog* dlg = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg))) && dlg) {
            DWORD opt = 0; dlg->GetOptions(&opt);
            dlg->SetOptions(opt | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
            if (!wtitle.empty()) dlg->SetTitle(wtitle.c_str());
            if (SUCCEEDED(dlg->Show(GetForegroundWindow()))) {
                IShellItem* item = nullptr;
                if (SUCCEEDED(dlg->GetResult(&item)) && item) {
                    PWSTR w = nullptr;
                    if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &w)) && w) {
                        // ANSI, like the old picker: the rest of Studio opens paths with the narrow (A) APIs
                        const int n = WideCharToMultiByte(CP_ACP, 0, w, -1, nullptr, 0, nullptr, nullptr);
                        if (n > 1) { result.resize((size_t)n); WideCharToMultiByte(CP_ACP, 0, w, -1, result.data(), n, nullptr, nullptr); result.pop_back(); }
                        CoTaskMemFree(w);
                    }
                    item->Release();
                }
            }
            dlg->Release();
        }
        CoUninitialize();
    });
    t.join();
    return result;
}

void openInExplorer(const std::string& path) {
    if (!path.empty()) ShellExecuteA(nullptr, "open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

bool recycle(const std::vector<std::string>& paths) {
    if (paths.empty()) return true;
    std::string list;
    for (const auto& p : paths) { list += p; list.push_back('\0'); }
    list.push_back('\0');
    SHFILEOPSTRUCTA op{};
    op.wFunc = FO_DELETE;
    op.pFrom = list.c_str();
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT;
    return SHFileOperationA(&op) == 0 && !op.fAnyOperationsAborted;
}

std::string timestamp() {
    std::time_t t = std::time(nullptr);
    std::tm tm{};
    localtime_s(&tm, &t);
    char b[32];
    std::strftime(b, sizeof(b), "%Y%m%d_%H%M%S", &tm);
    return b;
}

size_t processMemoryBytes() {
    PROCESS_MEMORY_COUNTERS pmc{};
    return GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc)) ? pmc.WorkingSetSize : 0;
}

MemStats sampleMemory() {
    MemStats m;
    MEMORYSTATUSEX ms{ sizeof(ms) };
    if (GlobalMemoryStatusEx(&ms)) { m.sysTotal = ms.ullTotalPhys; m.sysUsed = ms.ullTotalPhys - ms.ullAvailPhys; }
    PROCESS_MEMORY_COUNTERS_EX pmc{};
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&pmc, sizeof(pmc))) {
        m.lepWorking = pmc.WorkingSetSize; m.lepPrivate = pmc.PrivateUsage; m.lepPeak = pmc.PeakWorkingSetSize;
    }
    DWORD h = 0; if (GetProcessHandleCount(GetCurrentProcess(), &h)) m.handles = h;
    SYSTEM_INFO si; GetSystemInfo(&si); m.cores = (int)si.dwNumberOfProcessors;

    // CPU: process time since the last sample / wall time / cores
    static ULONGLONG lastProc = 0, lastWall = 0;
    FILETIME c, e, k, u; GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u);
    const ULONGLONG proc = (((ULONGLONG)k.dwHighDateTime << 32) | k.dwLowDateTime) + (((ULONGLONG)u.dwHighDateTime << 32) | u.dwLowDateTime);
    FILETIME now; GetSystemTimeAsFileTime(&now);
    const ULONGLONG wall = ((ULONGLONG)now.dwHighDateTime << 32) | now.dwLowDateTime;
    if (lastWall && wall > lastWall) m.cpuPercent = 100.0 * (double)(proc - lastProc) / (double)(wall - lastWall) / m.cores;
    lastProc = proc; lastWall = wall;

    // threads of this process, and the screens (lepp_fxui.exe) it started
    const DWORD me = GetCurrentProcessId();
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W pe{ sizeof(pe) };
        for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe)) {
            if (pe.th32ProcessID == me) m.threads = pe.cntThreads;
            if (pe.th32ParentProcessID == me && _wcsicmp(pe.szExeFile, L"lepp_fxui.exe") == 0) {
                ++m.screens;
                if (HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID)) {
                    PROCESS_MEMORY_COUNTERS pc{}; if (K32GetProcessMemoryInfo(p, &pc, sizeof(pc))) m.screensWorking += pc.WorkingSetSize;
                    CloseHandle(p);
                }
            }
        }
        CloseHandle(snap);
    }

    // graphics: what Windows counts for THIS process on the first adapter (any API, OpenGL included)
    static IDXGIAdapter3* ad = nullptr; static bool tried = false; static std::string name;
    if (!tried) {
        tried = true;
        IDXGIFactory1* f = nullptr;
        if (SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), (void**)&f)) && f) {
            IDXGIAdapter1* a = nullptr;
            if (SUCCEEDED(f->EnumAdapters1(0, &a)) && a) {
                DXGI_ADAPTER_DESC1 d{}; a->GetDesc1(&d);
                char nb[128] = {}; WideCharToMultiByte(CP_UTF8, 0, d.Description, -1, nb, sizeof(nb), nullptr, nullptr); name = nb;
                a->QueryInterface(__uuidof(IDXGIAdapter3), (void**)&ad);
                a->Release();
            }
            f->Release();
        }
    }
    m.gpuName = name;
    if (ad) {
        DXGI_QUERY_VIDEO_MEMORY_INFO li{}, ni{};
        if (SUCCEEDED(ad->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &li))) { m.gpuUsed = li.CurrentUsage; m.gpuBudget = li.Budget; }
        if (SUCCEEDED(ad->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &ni))) m.gpuShared = ni.CurrentUsage;
    }
    return m;
}

bool cpuSupported() {
    int r[4] = {};
    __cpuid(r, 0); if (r[0] < 7) return false;
    __cpuid(r, 1);
    const bool osSaves = (r[2] & (1 << 27)) != 0, avx = (r[2] & (1 << 28)) != 0, fma = (r[2] & (1 << 12)) != 0;
    if (!osSaves || !avx || !fma) return false;
    if ((_xgetbv(0) & 6) != 6) return false;              // Windows saves the wide registers
    __cpuidex(r, 7, 0);
    return (r[1] & (1 << 5)) != 0;                         // AVX2
}

void fatalBox(const char* message) { MessageBoxA(nullptr, message, "LEPP Studio", MB_OK | MB_ICONERROR); }

} // namespace os
