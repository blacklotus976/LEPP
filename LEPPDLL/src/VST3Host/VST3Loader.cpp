#include "VST3Loader.h"
#include "VST3Common.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include <iostream>

namespace LEPP_VST3 {

ScanResult scanAndClassify(const std::string& vst3Path) {
    ScanResult result;

    std::string error;
    auto module = loadModuleCached(vst3Path, error);   // never unloaded (VST3Common.h)
    if (!module) {
        result.loaded = false;
        result.errorMessage = "Not a loadable VST3 module: " + (error.empty() ? std::string("unknown error") : error);
        return result;
    }

    module->getFactory().setHostContext(&hostApplication());

    for (const auto& info : module->getFactory().classInfos()) {
        // Real plugin classes are "Audio Module Class" (kVstAudioEffectClass);
        // a module can also expose unrelated helper classes (test suites,
        // etc.) we don't care about here.
        if (info.category() != kVstAudioEffectClass) continue;

        PluginClassInfo classInfo;
        classInfo.name = info.name();
        classInfo.uid = info.ID();
        classInfo.subCategories = info.subCategoriesString();

        bool isInstrument = false, isFx = false;
        for (const auto& sub : info.subCategories()) {
            if (sub == Steinberg::Vst::PlugType::kInstrument ||
                sub.rfind("Instrument", 0) == 0) isInstrument = true;
            if (sub == Steinberg::Vst::PlugType::kFx || sub.rfind("Fx", 0) == 0) isFx = true;
        }
        // "Fx|Instrument" (kFxInstrument) explicitly means "usable as either"
        // — treat those as instruments since that's the more specific ask
        // (an insert effect you can also play as a synth is still, first,
        // playable).
        classInfo.kind = isInstrument ? PluginKind::Instrument
                        : isFx        ? PluginKind::Effect
                                      : PluginKind::Unknown;

        result.classes.push_back(std::move(classInfo));
    }

    if (result.classes.empty()) {
        result.loaded = false;
        result.errorMessage = "Module loaded but exposes no Audio Module Class (not a real VST3 instrument/effect).";
        return result;
    }

    result.loaded = true;
    result.module = module;
    return result;
}

} // namespace LEPP_VST3
