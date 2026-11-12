// WinOs.cpp -- see WinOs.h. The only file of LEPP Studio that includes <windows.h>.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <psapi.h>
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

} // namespace os
