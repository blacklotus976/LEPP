// RegisterComponents.cpp
// Step 8 of the DAW/SDK reorg: the built-in component registration that used
// to live inline in ComponentRegistry.cpp, moved here verbatim once the
// registration mechanism itself (Step 6) was proven working end to end.
// Nothing here changed behavior-wise from the inline version -- same names,
// same factories, same "None"/"Maximilian"/etc strings every dropdown and
// apiconfig.json entry already depends on.
//
// This is the file a future plugin loader's own registration calls sit
// alongside (or a plugin registers into the same maps from its own DLL, via
// the exact same registerXxx() calls declared in ComponentRegistry.h) --
// ComponentRegistry.cpp itself never needs touching to add a component.

// NOMINMAX + WIN32_LEAN_AND_MEAN + <windows.h> MUST be first, before any of
// the engine/API headers below — several (the ASIO SDK chain especially) are
// order-sensitive about windows.h; see the same pattern pinned down in
// GameEngine.cpp's header comment.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "ComponentRegistry.h"

#include "PortAudioAPI.h"
#include "WasapiAPI.h"
#include "AsioAPI.h"

// NOT #include "MaxiEngine.h" here -- ComponentRegistry now lives in
// lepp.dll, a DIFFERENT binary than the one MaxiEngine.cpp/maximilian.h
// (template-heavy internals) compile into. Constructing it directly here
// would either fail to link (its static data doesn't cross a DLL boundary
// via WINDOWS_EXPORT_ALL_SYMBOLS) or, worse, silently compile a SECOND,
// separate copy of maximilian.h's templates with their own disconnected
// static state. lepp_create_maxi_engine() (AudioEngineCore.h) is the one
// place MaxiEngine is `new`'d -- see its comment for the full story.
#include "MaxiFactory.h"

#include "VoiceManager.h"
#include "SoundFontEngine.h"
#include "GuitarStringEngine.h"
#include "DrumEngine.h"
#include "../Engines/TestTone/TestToneEngine.h"
#include "IdentityForwardEngine.h"

#include "NativeKeyboardInputHandler.h"
#include "MidiInputHandlerLight.h"
#include "GuitarFretboardInputHandler.h"
#include "GuitarInputCaptureMode.h"
#include "WasapiInputCaptureMode.h"
#include "AsioGuitarInput.h"

#include "AmpEffect.h"
#include "WaterEffect.h"
#include "CabinetEffect.h"
#include "EqEffect.h"

#include "NoteLayer.h"
#include "MidiEventToVoiceManagerLayer.h"
#include "MidiEventToSoundFontLayer.h"
#include "VST3NoteTranslationLayer.h"

#include "MidiEditorGame.h"
#include "DJModeGame.h"
#include "GuitarVisualizerGame.h"

// A do-nothing input handler for "None" — free-play via the DLL C-API only,
// no local key/MIDI capture. Deliberately not GameEngine::NullInputHandler
// (that one's private to GameEngine) — this keeps the panel decoupled.
namespace {
class NullInputHandler : public IInputHandler {
public:
    bool init(const std::map<std::string, std::string>&) override { return true; }
    void start() override {}
    void stop() override {}
    void setNoteOnCallback(std::function<void(int, bool, int)>) override {}
    void setBlocked(bool) override {}
    void shutdown() override {}
};

// Runs at static-init time, before main().
struct BuiltinRegistration {
    BuiltinRegistration() {
        using namespace ComponentRegistry;

        registerTranslationLayer("None",                      [] { return std::make_unique<NoneLayer>(); });
        registerTranslationLayer("Keyboard/MIDI → LEPPEW",     [] { return std::make_unique<MidiEventToVoiceManagerLayer>(); });
        registerTranslationLayer("Keyboard/MIDI → SoundFont",  [] { return std::make_unique<MidiEventToSoundFontLayer>(); });
        registerTranslationLayer("VST3 Note Router",           [] { return std::make_unique<VST3NoteTranslationLayer>(); });

        registerMusicEngine("LEPPEW",              [] { return std::make_unique<VoiceManager>(); });
        registerMusicEngine("Maximilian",           [] { return std::unique_ptr<IMusicEngine>(lepp_create_maxi_engine()); });
        registerMusicEngine("SoundFontEngine",      [] { return std::make_unique<SoundFontEngine>(); });
        registerMusicEngine("GuitarStringEngine",   [] { return std::make_unique<GuitarStringEngine>(); });
        registerMusicEngine("DrumEngine",           [] { return std::make_unique<DrumEngine>(); });
        registerMusicEngine("IdentityForwardEngine",[] { return std::make_unique<IdentityForwardEngine>(); });
        registerMusicEngine("TestTone",             [] { return std::make_unique<TestToneEngine>(); });

        registerAudioAPI("PortAudio",        [] { return std::make_unique<PortAudioAPI>(); });
        registerAudioAPI("WASAPI_Exclusive", [] { return std::make_unique<WasapiAPI>(); });
        registerAudioAPI("ASIO_Engine",      [] { return std::make_unique<AsioAPI>(); });
        registerAudioAPI("ASIO_GuitarInterface", [] { return std::make_unique<AsioAPI>(true); });

        registerInputHandler("None",                 [] { return std::make_unique<NullInputHandler>(); });
        registerInputHandler("NativeKeyboardHook",    [] { return std::make_unique<NativeKeyboardInputHandler>(); });
        registerInputHandler("MIDI",                  [] { return std::make_unique<MidiInputHandler>(); });
        registerInputHandler("GuitarFretboardInput",  [] { return std::make_unique<GuitarFretboardInputHandler>(); });
        registerInputHandler("GuitarInputCapture",    [] { return std::make_unique<GuitarInputCaptureMode>(); });
        registerInputHandler("WasapiGuitarInput",     [] { return std::make_unique<WasapiInputCaptureMode>(); });
        registerInputHandler("AsioGuitarInput",       [] { return std::make_unique<AsioGuitarInput>(); });

        registerSoundEffect("Lepp-Amp",   [] { return std::make_unique<AmpEffect>(); });
        registerSoundEffect("water", [] { return std::make_unique<WaterEffect>(); });
        registerSoundEffect("cabinet", [] { return std::make_unique<CabinetEffect>(); });
        registerSoundEffect("Lepp-Eq", [] { return std::make_unique<EqEffect>(); });

        // Built-in games (the same names LEPP Control's GAME row uses).
        registerGame("MIDI Editor",       [] { return std::make_unique<MidiEditorGame>(); });
        registerGame("DJ Mode",           [] { return std::make_unique<DJModeGame>(); });
        registerGame("Guitar Visualizer", [] { return std::make_unique<GuitarVisualizerGame>(); });
    }
} g_builtinRegistration;

} // namespace
