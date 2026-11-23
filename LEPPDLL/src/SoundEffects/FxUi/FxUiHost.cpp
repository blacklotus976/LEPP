#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "FxUiHost.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <chrono>

namespace {

// Folder of the module this code lives in (lepp.dll) -- lepp_fxui.exe ships next to it.
std::string moduleDir() {
    HMODULE self = nullptr;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCSTR>(&moduleDir), &self);
    char path[MAX_PATH] = {};
    GetModuleFileNameA(self, path, MAX_PATH);
    std::string s(path);
    const size_t slash = s.find_last_of("\\/");
    return slash == std::string::npos ? std::string(".") : s.substr(0, slash);
}

void copyStr(char* dst, size_t cap, const char* src) {
    if (!src) src = "";
    strncpy_s(dst, cap, src, _TRUNCATE);
}

} // namespace

void FxUiHost::setParam(fxui::Param& p, const char* name, const char* label, const char* group,
                        float lo, float hi, float value, fxui::Kind kind,
                        std::initializer_list<const char*> options) {
    std::memset(&p, 0, sizeof(p));
    copyStr(p.name, sizeof(p.name), name);
    copyStr(p.label, sizeof(p.label), label);
    copyStr(p.group, sizeof(p.group), group);
    p.lo = lo; p.hi = hi; p.value = value;
    p.kind = (uint8_t)kind;
    int n = 0;
    for (const char* o : options) {
        if (n >= fxui::kMaxOptions) break;
        copyStr(p.options[n++], sizeof(p.options[0]), o);
    }
    p.optionCount = (uint8_t)n;
}

bool FxUiHost::open(const char* screen, Callbacks cb) {
    if (m_running.load()) return true;
    close();   // reap a previous, user-closed instance
    m_cb = std::move(cb);

    static std::atomic<int> counter{0};
    char mapName[96];
    sprintf_s(mapName, "Local\\LEPP_FXUI_%lu_%d", GetCurrentProcessId(), counter.fetch_add(1));

    HANDLE map = CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                    (DWORD)sizeof(fxui::Shared), mapName);
    if (!map) return false;
    auto* shm = static_cast<fxui::Shared*>(MapViewOfFile(map, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(fxui::Shared)));
    if (!shm) { CloseHandle(map); return false; }
    std::memset(shm, 0, sizeof(*shm));
    shm->magic = fxui::kMagic;
    shm->version = fxui::kVersion;
    copyStr(shm->screen, sizeof(shm->screen), screen);
    if (m_cb.describe) m_cb.describe(*shm);
    if (m_cb.tick) m_cb.tick(*shm);
    for (int i = 0; i < shm->paramCount; ++i) shm->uiValue[i] = shm->params[i].value;

    const std::string exe = moduleDir() + "\\lepp_fxui.exe";
    std::string cmd = "\"" + exe + "\" " + mapName;
    STARTUPINFOA si{}; si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessA(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        std::cerr << "[FxUi] could not start " << exe << " (error " << GetLastError() << ")\n";
        UnmapViewOfFile(shm); CloseHandle(map);
        return false;
    }
    CloseHandle(pi.hThread);
    m_mapping = map;
    m_process = pi.hProcess;
    m_shm = shm;
    m_stop.store(false);
    m_running.store(true);
    m_thread = std::thread(&FxUiHost::serviceLoop, this);
    return true;
}

void FxUiHost::serviceLoop() {
    int32_t seen[fxui::kMaxParams] = {};
    int32_t seenTap = 0, seenSwitch = 0, seenCmd = 0;
    bool userClosed = false;
    while (!m_stop.load()) {
        fxui::Shared& s = *m_shm;
        const int n = std::min<int>(s.paramCount, fxui::kMaxParams);
        for (int i = 0; i < n; ++i) {
            const int32_t q = s.uiSeq[i];
            if (q != seen[i]) {
                seen[i] = q;
                MemoryBarrier();
                if (m_cb.onChange) m_cb.onChange(i, s.uiValue[i]);
            }
        }
        if (s.tapCount != seenTap) { seenTap = s.tapCount; if (m_cb.onTap) m_cb.onTap(); }
        while (seenCmd != s.cmdWrite) {
            MemoryBarrier();
            if (m_cb.onCommand) m_cb.onCommand(s.cmds[(unsigned)seenCmd % fxui::kCmdSlots]);
            ++seenCmd;
        }
        if (s.switchRequest != seenSwitch) { seenSwitch = s.switchRequest; if (m_cb.onSwitch) m_cb.onSwitch(); }
        if (m_cb.tick) m_cb.tick(s);

        if (s.uiClosed || WaitForSingleObject((HANDLE)m_process, 0) == WAIT_OBJECT_0) { userClosed = true; break; }
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
    m_running.store(false);
    if (userClosed && m_cb.onClosed) m_cb.onClosed();
}

void FxUiHost::close() {
    if (m_shm) m_shm->closeRequest = 1;
    m_stop.store(true);
    if (m_thread.joinable()) {
        if (m_thread.get_id() == std::this_thread::get_id()) m_thread.detach();
        else m_thread.join();
    }
    if (m_process) {
        if (WaitForSingleObject((HANDLE)m_process, 1500) != WAIT_OBJECT_0) TerminateProcess((HANDLE)m_process, 0);
        CloseHandle((HANDLE)m_process);
        m_process = nullptr;
    }
    if (m_shm) { UnmapViewOfFile(m_shm); m_shm = nullptr; }
    if (m_mapping) { CloseHandle((HANDLE)m_mapping); m_mapping = nullptr; }
    m_running.store(false);
}
