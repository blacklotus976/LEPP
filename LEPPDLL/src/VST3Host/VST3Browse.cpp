#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shobjidl.h>

#include "VST3Browse.h"
#include "VST3InstrumentEngine.h"
#include "VST3EffectAdapter.h"
#include "ENGINES_PARAMS.h"
#include <iostream>

namespace ComponentRegistry {

std::string browseForVst3Folder() {
    std::string result;
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    bool needUninit = SUCCEEDED(hr);
    // RPC_E_CHANGED_MODE means some other COM usage on this thread already
    // picked a different concurrency model — that's fine, the dialog still
    // works, we just must not call CoUninitialize for an init we didn't do.
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) return result;

    IFileDialog* dialog = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                    IID_PPV_ARGS(&dialog)))) {
        DWORD opts = 0;
        dialog->GetOptions(&opts);
        dialog->SetOptions(opts | FOS_PICKFOLDERS | FOS_PATHMUSTEXIST | FOS_FORCEFILESYSTEM);
        dialog->SetTitle(L"Select a .vst3 plugin bundle");

        IShellItem* startFolder = nullptr;
        if (SUCCEEDED(SHCreateItemFromParsingName(
                L"C:\\Program Files\\Common Files\\VST3", nullptr, IID_PPV_ARGS(&startFolder)))) {
            dialog->SetFolder(startFolder);
            startFolder->Release();
        }

        if (SUCCEEDED(dialog->Show(nullptr))) {
            IShellItem* item = nullptr;
            if (SUCCEEDED(dialog->GetResult(&item))) {
                PWSTR pathW = nullptr;
                if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &pathW))) {
                    int len = WideCharToMultiByte(CP_UTF8, 0, pathW, -1, nullptr, 0, nullptr, nullptr);
                    if (len > 0) {
                        std::string buf(len, '\0');
                        WideCharToMultiByte(CP_UTF8, 0, pathW, -1, buf.data(), len, nullptr, nullptr);
                        buf.resize(strlen(buf.c_str()));
                        result = buf;
                    }
                    CoTaskMemFree(pathW);
                }
                item->Release();
            }
        }
        dialog->Release();
    }

    if (needUninit) CoUninitialize();
    return result;
}

VST3BrowseResult browseAndScanVst3(const std::string& vst3Path, LEPP_VST3::PluginKind wantKind) {
    VST3BrowseResult result;
    auto scan = LEPP_VST3::scanAndClassify(vst3Path);
    if (!scan.loaded) {
        result.errorMessage = scan.errorMessage;
        return result;
    }
    for (auto& c : scan.classes) {
        if (c.kind == wantKind) result.matches.push_back(c);
    }
    if (result.matches.empty()) {
        result.errorMessage = "'" + vst3Path + "' loaded, but exposes no " +
            (wantKind == LEPP_VST3::PluginKind::Instrument ? std::string("Instrument") : std::string("Fx")) +
            " class — it's not a " +
            (wantKind == LEPP_VST3::PluginKind::Instrument ? std::string("music engine") : std::string("sound effect")) +
            " VST3.";
        return result;
    }
    result.ok = true;
    result.modulePath = vst3Path;
    return result;
}

std::unique_ptr<IMusicEngine> createVst3MusicEngine(const std::string& vst3Path, const LEPP_VST3::PluginClassInfo& classInfo) {
    auto engine = std::make_unique<VST3InstrumentEngine>();
    std::map<std::string, std::string> params;
    params["vst3_path"] = vst3Path;
    params["vst3_class_uid"] = classInfo.uid.toString();
    params["sample_rate"] = std::to_string(SAMPLE_RATE);
    if (!engine->init(params)) {
        std::cerr << "[VST3Browse] createVst3MusicEngine: init failed for '" << classInfo.name << "'." << std::endl;
        return nullptr;
    }
    return engine;
}

std::unique_ptr<ISoundEffect> createVst3SoundEffect(const std::string& vst3Path, const LEPP_VST3::PluginClassInfo& classInfo,
                                                    int sampleRate) {
    auto fx = std::make_unique<VST3EffectAdapter>();
    std::map<std::string, std::string> params;
    params["vst3_path"] = vst3Path;
    params["vst3_class_uid"] = classInfo.uid.toString();
    if (!fx->init(params, sampleRate)) {
        std::cerr << "[VST3Browse] createVst3SoundEffect: init failed for '" << classInfo.name << "'." << std::endl;
        return nullptr;
    }
    return fx;
}

} // namespace ComponentRegistry
