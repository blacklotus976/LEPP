#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <iostream>
#include <vector>
#include <map>
#include <string>
#include <algorithm>
#include <fstream>
#include <sstream>
#include <cctype> 
#include <array>

// Dear ImGui & GLFW
#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"
#include <GLFW/glfw3.h>
#include <commdlg.h>

// Audio Engine
#include "GameEngine.h"
#include "Config.h"
#include "ConfigLoader.h"
#include "ENGINES_PARAMS.h"
#include <nlohmann/json.hpp>

// --- NEW: Track Selection State ---
std::string m_pendingScorePath = "";
std::vector<std::pair<int, std::string>> m_availableTracks;
std::vector<bool> m_trackSelections;
bool m_showTrackModal = false;
// --- NEW: Transpose State ---
int g_absoluteTranspose = 0;
int g_currentlyAppliedTranspose = 0;
// --- NEW: Tempo State ---
double g_absoluteTempo = 1.0;
double g_currentlyAppliedTempo = 1.0;



// --- Lock-Free Visual State ---
struct VisualNote {
    int uid; std::string noteName; float x; float y; float length; ImU32 color; bool isReleased;
};
struct PianoKey {
    std::string noteName; std::string bindKey; float x; int midi; bool isBlack; bool isPressed;
};

// --- NEW: Pre-calculated coordinates for lightning-fast rendering ---
struct PrecomputedFallingNote {
    float startX; double startTimeSec; double durationSec; ImU32 color; NoteHand hand;
};
std::vector<PrecomputedFallingNote> g_fastFallingNotes;

// --- CALL THIS WHENEVER THE SCORE OR MODE CHANGES! ---

std::vector<VisualNote> activeFallingNotes;
std::vector<PianoKey> pianoKeys;
int nextNoteId = 0; int totalWhiteKeys = 0;

// Engine State
bool isEngineMuted = false;
bool sustainActive = false; bool sostenutoActive = false; bool softActive = false;

int currentSequencerMode = 0;

std::vector<std::string> scoreFiles; int selectedScoreIdx = 0;

// Dynamic Settings Overrides
std::map<std::string, std::string> g_userApiOverrides;
std::map<std::string, std::string> g_userMusicOverrides;
std::map<std::string, std::string> g_currentKeyMapping;


int s_activeInputIdx = 1; 
std::string g_inputModeName = "NativeKeyboard"; // current active
std::map<std::string, std::string> g_inputOverrides; // parameters for Apply
// key mapping from current handler (populated via passInfo)

void UpdateKeyMapping() {
    auto json = GameEngine::instance().getInputHandlerInfoJson();
    std::cout << "[VisualTest] passInfo from InputHandler: " << json << std::endl;
    if (json.empty() || json == "{}") { g_currentKeyMapping.clear(); return; }
    try {
        auto j = nlohmann::json::parse(json);
        g_currentKeyMapping = j.get<std::map<std::string, std::string>>();
    } catch (...) { g_currentKeyMapping.clear(); }
}



// UI Mappable Targets
std::map<std::string, std::array<char, 16>> s_kbMapUI; 
std::vector<std::string> allMappableTargets; 

// Dynamic Dropdown Lists
nlohmann::json globalApiConfig; 
int s_activeApiIdx = 0;
int s_activeMusicIdx = 0;
std::vector<std::string> apiNames;
std::vector<std::string> musicNames;
std::vector<const char*> apiCStrs;
std::vector<const char*> musicCStrs;
std::vector<std::string> inputNames;
std::vector<const char*> inputCStrs;






void clearInputBuffer() {
    const long long MAX_CHARS_TO_IGNORE = 9223372036854775807LL; 
    if (std::cin.fail()) std::cin.clear();
    std::cin.ignore(MAX_CHARS_TO_IGNORE, '\n');
}

static void glfw_error_callback(int error, const char* description) {
    std::cerr << "GLFW Error " << error << ": " << description << std::endl;
}

void RefreshScoreFiles() {
    scoreFiles.clear();
    WIN32_FIND_DATAA findData;
    HANDLE hFind = FindFirstFileA((std::string(SCORE_FOLDER_PREFIX) + "*.txt").c_str(), &findData);
    if (hFind != INVALID_HANDLE_VALUE) {
        do { if (!(findData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) scoreFiles.push_back(findData.cFileName); } 
        while (FindNextFileA(hFind, &findData) != 0);
        FindClose(hFind);
    }
    selectedScoreIdx = 0;
}

// Perfect 88-Key Layout (A0 to C8)
void BuildPianoLayout() {
    // Build reverse map: note -> key
    std::map<std::string, std::string> reverseMap;
    for (const auto& [key, note] : g_currentKeyMapping)
        reverseMap[note] = key;

    pianoKeys.clear();
    totalWhiteKeys = 0;
    const char* pitches[] = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};

    for (int midi = 21; midi <= 108; ++midi) {
        int octave = (midi / 12) - 1;
        std::string pitchStr = pitches[midi % 12];
        std::string noteName = "note_" + pitchStr + std::to_string(octave);
        bool isBlack = (pitchStr.length() == 2);
        std::string bind = reverseMap.count(noteName) ? reverseMap[noteName] : "";

        PianoKey pk = {noteName, bind, 0.0f, midi, isBlack, false};
        if (isBlack) {
            pk.x = (float)(((totalWhiteKeys - 1) * 45) + 30);
        } else {
            pk.x = (float)(totalWhiteKeys * 45);
            totalWhiteKeys++;
        }
        pianoKeys.push_back(pk);
    }
}



// --- NEW: Config Fallback UI State ---
bool g_needsConfig = false;
char g_configInputBuf[512] = "";

// bool InitializeEngineConfigs(std::string masterConfigPath) {
//     if (!LoadConfiguration(masterConfigPath)) return false;

//     std::ifstream syncFile(masterConfigPath);
//     if (syncFile.is_open()) {
//         nlohmann::json syncJson;
//         try {
//             syncFile >> syncJson;
//             if (syncJson.contains("paths")) {
//                 API_CONFIG_PATH = syncJson["paths"].value("apiconfig_location", API_CONFIG_PATH);
//                 SAMPLES_PATH = syncJson["paths"].value("samples_path", SAMPLES_PATH);
//                 FOLDER_OPEN_PREFIX = syncJson["paths"].value("folder_open_prefix", FOLDER_OPEN_PREFIX);
//             }
//         } catch(...) {}
//     }
    
//     std::ifstream testConfigFile(API_CONFIG_PATH); 
//     if (testConfigFile.is_open()) testConfigFile >> globalApiConfig;
//     else return false;

//     if (!globalApiConfig.contains("AUDIO_DRIVERS") || !globalApiConfig.contains("MUSIC_ENGINES")) return false;

//     apiNames.clear(); apiCStrs.clear(); musicNames.clear(); musicCStrs.clear();
//     for (auto& el : globalApiConfig["AUDIO_DRIVERS"].items()) apiNames.push_back(el.key());
//     for (const auto& str : apiNames) apiCStrs.push_back(str.c_str());

//     for (auto& el : globalApiConfig["MUSIC_ENGINES"].items()) musicNames.push_back(el.key());
//     for (const auto& str : musicNames) musicCStrs.push_back(str.c_str());
    
//     return true;
// }


bool InitializeEngineConfigs(std::string masterConfigPath) {
    // 1. LoadConfiguration sets all global variables using ResolvePath (Installation Root + Relative Path)
    if (!LoadConfiguration(masterConfigPath)) return false;

    // 2. Open apiconfig using the path ALREADY resolved by ConfigLoader
    // DO NOT manually read the JSON 'paths' block here; it's already handled.
    std::ifstream testConfigFile(API_CONFIG_PATH); 
    if (testConfigFile.is_open()) {
        testConfigFile >> globalApiConfig;
    } else {
        std::cerr << "[VisualTest] ERROR: Could not open resolved API Config: " << API_CONFIG_PATH << std::endl;
        return false;
    }

    if (!globalApiConfig.contains("AUDIO_DRIVERS") || !globalApiConfig.contains("MUSIC_ENGINES")) return false;

    // 3. Populate lists
    apiNames.clear(); apiCStrs.clear(); musicNames.clear(); musicCStrs.clear(); inputNames.clear(); inputCStrs.clear();
    for (auto& el : globalApiConfig["AUDIO_DRIVERS"].items()) apiNames.push_back(el.key());
    for (auto& el : globalApiConfig["MUSIC_ENGINES"].items()) musicNames.push_back(el.key());
    for (auto& el : globalApiConfig["INPUT_MODES"].items()) inputNames.push_back(el.key());
    // Ensure "None" exists (useful for mouse‑only input)
    if (std::find(inputNames.begin(), inputNames.end(), "None") == inputNames.end())
        inputNames.insert(inputNames.begin(), "None");


    // --- FIX: FORCED DEFAULT TO PORTAUDIO (Bypasses alphabetical sorting) ---
    s_activeApiIdx = 0; // Default fallback if PortAudio is missing
    for (int i = 0; i < (int)apiNames.size(); i++) {
        if (apiNames[i] == "PortAudio") {
            s_activeApiIdx = i;
            break;
        }
    }

    // --- FIX: FORCED DEFAULT TO NONE INPUT MODE (Bypasses alphabetical sorting) ---
    s_activeInputIdx = 0; // Default fallback if None is missing
    for (int i = 0; i < (int)inputNames.size(); i
    ) {
        if (inputNames[i] == "None") {
            s_activeInputIdx = i;
            break;
        }
    }
    

    // Refresh C-style strings for ImGui
    for (const auto& str : apiNames) apiCStrs.push_back(str.c_str());
    for (const auto& str : musicNames) musicCStrs.push_back(str.c_str());
    for (const auto& str : inputNames) inputCStrs.push_back(str.c_str());
    
    return true;
}


void BootEngine() {
    if (apiNames.empty() || musicNames.empty()) return;

    std::string api_target   = apiNames[s_activeApiIdx];
    std::string music_target = musicNames[s_activeMusicIdx];
    std::string input_target = inputNames[s_activeInputIdx];   // <-- dynamic, like the others

    // Load default overrides from JSON if they haven't been set yet
    if (g_inputOverrides.empty() && globalApiConfig["INPUT_MODES"].contains(input_target)) {
        auto& params = globalApiConfig["INPUT_MODES"][input_target]["params"];
        for (auto& el : params.items()) {
            std::string val = el.value().is_string() ? el.value().get<std::string>() : el.value().dump();
            g_inputOverrides[el.key()] = val;
        }
    }

    GameEngine::instance().init(api_target, music_target, input_target,
                                SAMPLES_PATH,
                                g_userApiOverrides, g_userMusicOverrides,
                                g_inputOverrides, API_CONFIG_PATH);
    
    auto* eng = GameEngine::instance().getActiveEngine();



    g_inputModeName = input_target;   // for the top‑bar label
    UpdateKeyMapping();
    BuildPianoLayout();
    RefreshScoreFiles();

    // Mappable targets for UI (only used in Settings key‑binding editor)
    allMappableTargets = {"sustain", "soft", "sostenuto"};
    for (const auto& pk : pianoKeys) allMappableTargets.push_back(pk.noteName);
}




void BuildFallingNotes() {
    g_fastFallingNotes.clear();
    if (currentSequencerMode < 3) return; // Only build if Train Mode

    const auto& score = GameEngine::instance().getScore();
    g_fastFallingNotes.reserve(score.size());
    for (const auto& ev : score) {
        if (!ev.isNoteOn || ev.noteName == "sustain" || ev.noteName == "soft" || ev.noteName == "sostenuto") continue;

        float startX = 0; bool isBlack = false;
        for (auto& key : pianoKeys) { 
            if (key.noteName == ev.noteName) { startX = key.x; isBlack = key.isBlack; break; } 
        }
        ImU32 c = isBlack ? IM_COL32(255, 0, 255, 230) : IM_COL32(0, 255, 255, 230);
        g_fastFallingNotes.push_back({startX + (isBlack ? 2.0f : 4.0f), ev.startTimeSec, ev.durationSec, c, ev.hand.value_or(NoteHand::UNKNOWN)});
    }
}



int main() {
    
    
    std::cout << "--- GameEngine Visual Test Harness Start ---" << std::endl;
    MessageBoxA(NULL, "This WINDOWS_EXE is nothing more than a simple test for the runtime of the engine and a demonstration of its capabilities", "Startup Notice", MB_OK | MB_ICONINFORMATION);

    // 1. EXE RELATIVE PATH LOGIC (Searches strictly relative to the physical EXE location)
    char exePath[MAX_PATH];
    GetModuleFileNameA(NULL, exePath, MAX_PATH);
    std::string exeDir = exePath;
    
    // Go up 3 directories: VisualTest.exe -> Release -> build -> root
    for(int i=0; i<3; ++i) { 
        size_t pos = exeDir.find_last_of("\\/");
        if (pos != std::string::npos) exeDir = exeDir.substr(0, pos);
    }
    std::string masterConfigPath = exeDir + "\\config.json";

    std::cout << "\n[1] Attempting to load master configuration from: " << masterConfigPath << std::endl;
    if (!InitializeEngineConfigs(masterConfigPath)) {
        std::cout << "\n[!] Config not found. Deferring to ImGui fallback UI." << std::endl;
        g_needsConfig = true;
    }


    glfwSetErrorCallback(glfw_error_callback);
    if (!glfwInit()) return 1;

    const char* glsl_version = "#version 130";
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);

    GLFWwindow* window = glfwCreateWindow(1300, 900, "LEPP-B C++ Audio Engine - ImGui TestExe", nullptr, nullptr);
    if (window == nullptr) return 1;
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1); 

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO(); (void)io;
    ImGui::StyleColorsDark();
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init(glsl_version);

    float scrollOffsetX = -1000.0f; // Start camera near C4

    // Boot Engine Automatically
    // BootEngine();
    if (!g_needsConfig) {
        BootEngine();
    }

    // GameEngine::instance().onUiNoteOn = [](std::string note) {
    //     if (note == "sustain") { sustainActive = true; return; }
    //     if (note == "sostenuto") { sostenutoActive = true; return; }
    //     if (note == "soft") { softActive = true; return; }

    //     // --- NEW: THE "NO-BOUNCE" FILTER FOR TRAIN MODES ---
    //     bool shouldBounce = true;
    //     if (currentSequencerMode >= 3) {
    //         if (currentSequencerMode == 3) {
    //             shouldBounce = false; // Train All: Nothing bounces
    //         } else {
    //             // Look near the current playhead to see which hand this note belonged to
    //             double playhead = GameEngine::instance().getPlayheadTime();
    //             const auto& score = GameEngine::instance().getScore();
                
    //             for (const auto& ev : score) {
    //                 if (ev.noteName == note && std::abs(ev.startTimeSec - playhead) < 0.15) {
    //                     if (currentSequencerMode == 4 && ev.hand == NoteHand::LEFT) shouldBounce = false;
    //                     if (currentSequencerMode == 5 && ev.hand == NoteHand::RIGHT) shouldBounce = false;
    //                     break;
    //                 }
    //             }
    //         }
    //     }

    //     // We STILL want the bottom keyboard key to light up, even if it doesn't bounce!
    //     float startX = 0; bool isBlack = false;
    //     for (auto& key : pianoKeys) { 
    //         if (key.noteName == note) { key.isPressed = true; startX = key.x; isBlack = key.isBlack; break; } 
    //     }

    //     // Only spawn the upward floating block if it passed the filter
    //     if (shouldBounce) {
    //         ImU32 c = isBlack ? IM_COL32(255, 0, 255, 230) : IM_COL32(0, 255, 255, 230);
    //         activeFallingNotes.push_back({++nextNoteId, note, startX + (isBlack ? 2.0f : 4.0f), 0.0f, 10.0f, c, false});
    //     }
    // };


    GameEngine::instance().onUiNoteOn = [](std::string note, std::optional<NoteHand> optHand) { 
        if (note == "sustain") { sustainActive = true; return; }
        if (note == "sostenuto") { sostenutoActive = true; return; }
        if (note == "soft") { softActive = true; return; }

        // --- THE "NO-BOUNCE" FAST FILTER ---
        bool shouldBounce = true;
        
        if (currentSequencerMode >= 3) {
            if (currentSequencerMode == 3) {
                shouldBounce = false; // Train All: Nothing bounces
            } else {
                shouldBounce = false; 
                
                // Safely unwrap. If in Fast Path (nullopt), defaults to UNKNOWN.
                NoteHand hand = optHand.value_or(NoteHand::UNKNOWN);
                
                // Train Left: User plays Left, PC plays Right (Right bounces)
                if (currentSequencerMode == 4 && hand == NoteHand::RIGHT) shouldBounce = true; 
                // Train Right: User plays Right, PC plays Left (Left bounces)
                if (currentSequencerMode == 5 && hand == NoteHand::LEFT) shouldBounce = true; 
                
                // Manual mouse/keyboard clicks (Free Play) always bounce
                if (hand == NoteHand::UNKNOWN) shouldBounce = true; 
            }
        }

        // Light up the bottom keyboard key
        float startX = 0; bool isBlack = false;
        for (auto& key : pianoKeys) { 
            if (key.noteName == note) { key.isPressed = true; startX = key.x; isBlack = key.isBlack; break; } 
        }

        // Spawn the upward floating block
        if (shouldBounce) {
            ImU32 c = isBlack ? IM_COL32(255, 0, 255, 230) : IM_COL32(0, 255, 255, 230);
            activeFallingNotes.push_back({++nextNoteId, note, startX + (isBlack ? 2.0f : 4.0f), 0.0f, 10.0f, c, false});
        }
    };



    GameEngine::instance().onUiNoteOff = [](std::string note) {
        if (note == "sustain") { sustainActive = false; return; }
        if (note == "sostenuto") { sostenutoActive = false; return; }
        if (note == "soft") { softActive = false; return; }

        for (auto& key : pianoKeys) { if (key.noteName == note) key.isPressed = false; }
        for (auto& n : activeFallingNotes) { if (n.noteName == note && !n.isReleased) n.isReleased = true; }
    };

    std::string lastClickedNote = "";

    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();

        // --- VISUAL FIX: Pause the upward floating blocks too! ---
        // Let upward blocks flow regardless of the pause state!
        for (auto& n : activeFallingNotes) {
            if (!n.isReleased) n.length += 6.0f; else n.y += 6.0f; 
        }
        activeFallingNotes.erase(std::remove_if(activeFallingNotes.begin(), activeFallingNotes.end(),
            [](const VisualNote& n) { return n.y > 2000.0f; }), activeFallingNotes.end());

        // ImGui_ImplOpenGL3_NewFrame();
        // ImGui_ImplGlfw_NewFrame();
        // ImGui::NewFrame();

        // ImGui::SetNextWindowPos(ImVec2(0, 0));
        // ImGui::SetNextWindowSize(io.DisplaySize);
        // ImGui::Begin("MainUI", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus);

        // bool openSettings = false; 
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(io.DisplaySize);
        ImGui::Begin("MainUI", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus);

        // --- FALLBACK CONFIG MODAL ---
        if (g_needsConfig) {
            ImGui::OpenPopup("Config Missing");
        }

        if (ImGui::BeginPopupModal("Config Missing", NULL, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
            ImGui::TextColored(ImVec4(1.0f, 0.2f, 0.2f, 1.0f), "CRITICAL: Could not find config.json automatically.");
            ImGui::Text("Please paste the full absolute path to your config.json:");
            ImGui::Spacing();
            ImGui::InputText("##Path", g_configInputBuf, 512);
            ImGui::Spacing();
            if (ImGui::Button("LOAD CONFIG", ImVec2(200, 40))) {
                std::string tryPath = g_configInputBuf;
                // Clean up quotes if user dragged & dropped the file
                if (!tryPath.empty() && tryPath.front() == '"' && tryPath.back() == '"') {
                    tryPath = tryPath.substr(1, tryPath.length() - 2);
                }
                
                if (InitializeEngineConfigs(tryPath)) {
                    g_needsConfig = false;
                    BootEngine(); // Boot the engine now that we have data!
                    ImGui::CloseCurrentPopup();
                }
            }
            ImGui::EndPopup();
        }

        // If we still don't have a config, skip drawing the rest of the UI!
        if (g_needsConfig) {
            ImGui::End();
            ImGui::Render();
            int display_w, display_h;
            glfwGetFramebufferSize(window, &display_w, &display_h);
            glViewport(0, 0, display_w, display_h);
            glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
            glfwSwapBuffers(window);
            continue; 
        }

        bool openSettings = false;

        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.11f, 0.11f, 0.12f, 1.0f));
        // ============================================================================
        // 1. TOP CONTROL BAR (Load, Mode, Transpose, Tempo)
        // ============================================================================
        // ============================================================================
        // 1. TOP CONTROL BAR (Uniform row heights to prevent stacking/overlap)
        // ============================================================================
        ImGui::BeginChild("TopBar", ImVec2(0, 85), true, ImGuiWindowFlags_NoScrollbar);
        
        // --- ROW 1: System Inputs ---
        ImGui::SetCursorPos(ImVec2(10, 10)); // Fixed starting position
        ImGui::Text("Input: %s", g_inputModeName.c_str());








        ImGui::SameLine(0, 20);
        const char* seqModes[] = { "Free Play", "PC Only", "Jam Mode", "Train All", "Train Left", "Train Right", "DJ Mode" };
        ImGui::SetNextItemWidth(130);
        if (ImGui::Combo("Game", &currentSequencerMode, seqModes, IM_ARRAYSIZE(seqModes))) {
            GameEngine::instance().setSequencerMode(static_cast<SequencerMode>(currentSequencerMode));
            BuildFallingNotes(); 
            if (currentSequencerMode == 0) GameEngine::instance().startGame(); 
        }

        // --- ROW 2: Playback and Loading ---
        ImGui::SetCursorPos(ImVec2(10, 45)); // Drop down to second line
        if (currentSequencerMode != 0) {
            std::string displayPath = m_pendingScorePath.empty() ? "📂 LOAD SCORE" : "📂 " + m_pendingScorePath.substr(m_pendingScorePath.find_last_of("\\/") + 1);
            if (ImGui::Button(displayPath.c_str(), ImVec2(200, 30))) {
                char szFile[260] = { 0 };
                OPENFILENAMEA ofn;
                ZeroMemory(&ofn, sizeof(ofn));
                ofn.lStructSize = sizeof(ofn);
                ofn.hwndOwner = NULL;
                ofn.lpstrFile = szFile;
                ofn.nMaxFile = sizeof(szFile);
                ofn.lpstrFilter = "Music Files (*.mid;*.mxl;*.txt)\0*.mid;*.mxl;*.txt\0All Files\0*.*\0";
                ofn.nFilterIndex = 1;
                ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;

                if (GetOpenFileNameA(&ofn)) {
                    std::string filepath = szFile;
                    std::string ext = filepath.substr(filepath.find_last_of(".") + 1);
                    std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);

                    // Reset modifiers for the new file
                    g_absoluteTranspose = 0; g_currentlyAppliedTranspose = 0;
                    g_absoluteTempo = 1.0; g_currentlyAppliedTempo = 1.0;

                    if (ext == "txt") {
                        // 1. INSTANT LOAD FOR TEXT SCORES
                        GameEngine::instance().loadScoreFromFile(filepath);
                        m_pendingScorePath = filepath; 
                        BuildFallingNotes(); // Refresh visuals immediately
                    } else {
                        // 2. MULTI-TRACK PEEK FOR MIDI / MXL
                        m_pendingScorePath = filepath;
                        std::string jsonStr = GameEngine::instance().peekScoreTracks(filepath);
                        auto j = nlohmann::json::parse(jsonStr);
                        m_availableTracks.clear();
                        for (auto& item : j) {
                            m_availableTracks.push_back({ item["id"], item["name"].get<std::string>() + " (" + std::to_string(item["note_count"].get<int>()) + " notes)" });
                        }
                        m_trackSelections.assign(m_availableTracks.size(), true);
                        m_showTrackModal = true;
                    }
                }
            }

            ImGui::SameLine();
            bool isPlaying = GameEngine::instance().isGamePlaying();
            bool isPaused = GameEngine::instance().isGamePaused();
            if (!isPlaying) {
                bool canPlay = !m_pendingScorePath.empty() || currentSequencerMode == 6;
                if (ImGui::Button("▶ PLAY", ImVec2(80, 30)) && canPlay) {
                    for (auto& n : activeFallingNotes) n.isReleased = true;
                    GameEngine::instance().startGame(); BuildFallingNotes();
                }
            } else {
                if (isPaused) { 
                    if (ImGui::Button("▶ RESUME", ImVec2(80, 30))) GameEngine::instance().resumeGame(); 
                } 
                else { 
                    if (ImGui::Button("⏸ PAUSE", ImVec2(80, 30))) {
                        for (auto& n : activeFallingNotes) n.isReleased = true; // Graceful exit!
                        GameEngine::instance().pauseGame(); 
                    }
                }
            }
            ImGui::SameLine();
            if (ImGui::Button("⏪ RESTART", ImVec2(80, 30)) && !m_pendingScorePath.empty()) {
                for (auto& n : activeFallingNotes) n.isReleased = true;
                GameEngine::instance().stopGame(); GameEngine::instance().startGame();
            }

            // DJ Mode: capture-stream toggle
            if (currentSequencerMode == 6) {
                ImGui::SameLine(0, 16);
                auto* djh = GameEngine::instance().getDJHandler();
                if (djh) {
                    const char* capLabel = djh->m_captureAllStreams
                        ? "MIX: System" : "MIX: Per-Stream";
                    if (ImGui::Button(capLabel, ImVec2(120, 30)))
                        djh->m_captureAllStreams = !djh->m_captureAllStreams;
                }
            }
        }

        // --- RIGHT SIDE: Transpose & Speed Groups (Stacked vertically) ---
        if (!m_pendingScorePath.empty() || currentSequencerMode == 0) {
            ImGui::SetCursorPos(ImVec2(ImGui::GetWindowWidth() - 550, 5));
            ImGui::BeginGroup();
                ImGui::Text("Transpose: %d", g_absoluteTranspose);
                ImGui::SetNextItemWidth(100);
                ImGui::InputInt("##TransBox", &g_absoluteTranspose, 1, 12);
                if (ImGui::Button("SHIFT", ImVec2(100, 22))) {
                    GameEngine::instance().transposeScore(g_absoluteTranspose - g_currentlyAppliedTranspose);
                    g_currentlyAppliedTranspose = g_absoluteTranspose; BuildFallingNotes();
                }
            ImGui::EndGroup();

            ImGui::SameLine(0, 10);
            ImGui::BeginGroup();
                ImGui::Text("Speed: %.2fx", g_absoluteTempo);
                if (ImGui::Button("-", ImVec2(25, 22))) { g_absoluteTempo -= 0.25f; if (g_absoluteTempo < 0.25f) g_absoluteTempo = 0.25f; }
                ImGui::SameLine(); if (ImGui::Button("+", ImVec2(25, 22))) g_absoluteTempo += 0.25f;
                if (ImGui::Button("TEMPO", ImVec2(58, 22))) {
                    GameEngine::instance().applyTempo(g_currentlyAppliedTempo, g_absoluteTempo);
                    g_currentlyAppliedTempo = g_absoluteTempo; BuildFallingNotes();
                }
            ImGui::EndGroup();
        }

        // --- FAR RIGHT: Record & Settings (Anchored) ---
        ImGui::SetCursorPos(ImVec2(ImGui::GetWindowWidth() - 320, 25));
        if (GameEngine::instance().isRecording()) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.8f, 0.1f, 0.1f, 1.0f));
            if (ImGui::Button("🔴 STOP", ImVec2(140, 35))) GameEngine::instance().stopRecording();
            ImGui::PopStyleColor();
        } else {
            if (ImGui::Button("⚫ RECORD", ImVec2(140, 35))) GameEngine::instance().startRecording();
        }

        ImGui::SameLine();
        if (ImGui::Button("⚙ SETTINGS", ImVec2(140, 35))) { openSettings = true; }

        ImGui::EndChild();
        ImGui::PopStyleColor();

        static bool stagedMute = isEngineMuted;
        if (openSettings) {
            stagedMute = isEngineMuted; // Sync the staging variable when opening
            ImGui::OpenPopup("Engine Configuration Dashboard");
        }

        ImDrawList* draw_list = ImGui::GetWindowDrawList();
        ImVec2 p_min = ImGui::GetCursorScreenPos();
        ImVec2 p_max = ImVec2(io.DisplaySize.x, io.DisplaySize.y);
        draw_list->AddRectFilled(p_min, p_max, IM_COL32(0, 0, 0, 255)); 

        float pianoHeight = 160.0f;
        float pianoY = p_max.y - pianoHeight;

        if (ImGui::IsWindowHovered() && ImGui::IsMouseDragging(ImGuiMouseButton_Right)) scrollOffsetX += io.MouseDelta.x;
        scrollOffsetX += io.MouseWheel * 50.0f;
        float maxScroll = -((totalWhiteKeys * 45.0f) - io.DisplaySize.x);
        if (maxScroll > 0) maxScroll = 0;
        if (scrollOffsetX > 0) scrollOffsetX = 0;
        if (scrollOffsetX < maxScroll) scrollOffsetX = maxScroll;

        for (const auto& n : activeFallingNotes) {
            float nx = p_min.x + n.x + scrollOffsetX;
            float ny_bottom = pianoY - n.y;
            float ny_top = ny_bottom - n.length;
            draw_list->AddRectFilled(ImVec2(nx, ny_top), ImVec2(nx + 38.0f, ny_bottom), n.color, 4.0f);
            draw_list->AddRect(ImVec2(nx, ny_top), ImVec2(nx + 38.0f, ny_bottom), IM_COL32(255,255,255,255), 4.0f, 0, 1.0f);
        }
        
        
        // --- LOOK-AHEAD PIANO ROLL RENDERER (Falling Notes) ---
        // --- LOOK-AHEAD PIANO ROLL RENDERER (Falling Notes) ---
        if (currentSequencerMode >= 3 && GameEngine::instance().isGamePlaying() && !g_fastFallingNotes.empty()) { 
            
            static size_t windowStartIdx = 0;
            static double lastPlayheadTime = 0.0;

            double currentPlayhead = GameEngine::instance().getPlayheadTime();
            float pixelsPerSecond = 200.0f; 

            if (currentPlayhead < lastPlayheadTime) windowStartIdx = 0;
            lastPlayheadTime = currentPlayhead;

            while (windowStartIdx < g_fastFallingNotes.size()) {
                if ((g_fastFallingNotes[windowStartIdx].startTimeSec - currentPlayhead) < -g_fastFallingNotes[windowStartIdx].durationSec) {
                    windowStartIdx++; 
                } else {
                    break; 
                }
            }

            for (size_t i = windowStartIdx; i < g_fastFallingNotes.size(); ++i) {
                const auto& ev = g_fastFallingNotes[i];
                double timeUntilHit = ev.startTimeSec - currentPlayhead;
                
                if (timeUntilHit > 5.0) break; 

                if (currentSequencerMode == 4 && ev.hand == NoteHand::RIGHT) continue; 
                if (currentSequencerMode == 5 && ev.hand == NoteHand::LEFT) continue;

                // ABSOLUTE ZERO STRING MATCHING HERE. Pure floating point math!
                float nx = p_min.x + ev.startX + scrollOffsetX;
                float ny_bottom = pianoY - (timeUntilHit * pixelsPerSecond);
                float ny_top = ny_bottom - (ev.durationSec * pixelsPerSecond);
                
                draw_list->AddRectFilled(ImVec2(nx, ny_top), ImVec2(nx + 38.0f, ny_bottom), ev.color, 4.0f);
                draw_list->AddRect(ImVec2(nx, ny_top), ImVec2(nx + 38.0f, ny_bottom), IM_COL32(255,255,255,255), 4.0f, 0, 1.0f);
            }
        }
        
        std::string hoveredNote = "";
        ImVec2 mousePos = ImGui::GetMousePos();

        float pedalW = 70.0f, pedalH = 30.0f;
        float pStartX = p_max.x - (pedalW * 3) - 30.0f;
        float pY = pianoY - pedalH - 20.0f;

        auto DrawPedal = [&](const char* label, const char* noteID, bool& isActive, float xOff) {
            ImVec2 p1(pStartX + xOff, pY); ImVec2 p2(p1.x + pedalW - 5, p1.y + pedalH);
            if (g_inputModeName == "None" && mousePos.x >= p1.x && mousePos.x <= p2.x && mousePos.y >= p1.y && mousePos.y <= p2.y) {
                if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) GameEngine::instance().noteOn(noteID);
                else if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) GameEngine::instance().noteOff(noteID);
            }
            ImU32 col = isActive ? IM_COL32(255, 200, 0, 255) : IM_COL32(100, 100, 100, 255);
            draw_list->AddRectFilled(p1, p2, col, 4.0f);
            draw_list->AddRect(p1, p2, IM_COL32(200,200,200,255), 4.0f, 0, 1.0f);
            draw_list->AddText(ImVec2(p1.x + 8, p1.y + 7), isActive ? IM_COL32(0,0,0,255) : IM_COL32(255,255,255,255), label);
        };

        DrawPedal("SOFT", "soft", softActive, 0);
        DrawPedal("SOST", "sostenuto", sostenutoActive, pedalW);
        DrawPedal("SUST", "sustain", sustainActive, pedalW * 2);

        for (auto& key : pianoKeys) {
            if (!key.isBlack) {
                float kx = p_min.x + key.x + scrollOffsetX;
                ImVec2 kMin(kx, pianoY); ImVec2 kMax(kx + 45.0f, p_max.y);
                if (mousePos.x >= kMin.x && mousePos.x <= kMax.x && mousePos.y >= kMin.y && mousePos.y <= kMax.y) {
                    hoveredNote = key.noteName;
                }
                ImU32 c = key.isPressed ? IM_COL32(200, 200, 200, 255) : IM_COL32(240, 240, 240, 255);
                draw_list->AddRectFilled(kMin, kMax, c, 4.0f);
                draw_list->AddRect(kMin, kMax, IM_COL32(51, 51, 51, 255), 4.0f, 0, 1.0f);
                draw_list->AddText(ImVec2(kx + 10, p_max.y - 25), IM_COL32(102, 102, 102, 255), key.noteName.substr(5).c_str());
                
                if (g_inputModeName == "NativeKeyboardHook" && !key.bindKey.empty()) {
                    draw_list->AddRectFilled(ImVec2(kx+10, p_max.y-60), ImVec2(kx+34, p_max.y-36), IM_COL32(204,204,204,255), 4.0f);
                    draw_list->AddText(ImVec2(kx + 14, p_max.y - 55), IM_COL32(0, 0, 0, 255), key.bindKey.c_str());
                }
            }
        }
        
        for (auto& key : pianoKeys) {
            if (key.isBlack) {
                float kx = p_min.x + key.x + scrollOffsetX;
                ImVec2 kMin(kx, pianoY); ImVec2 kMax(kx + 30.0f, pianoY + 100.0f);
                if (mousePos.x >= kMin.x && mousePos.x <= kMax.x && mousePos.y >= kMin.y && mousePos.y <= kMax.y) {
                    hoveredNote = key.noteName;
                }
                ImU32 c = key.isPressed ? IM_COL32(50, 50, 50, 255) : IM_COL32(26, 26, 26, 255);
                draw_list->AddRectFilled(kMin, kMax, c, 3.0f);
                draw_list->AddRect(kMin, kMax, IM_COL32(0, 0, 0, 255), 3.0f, 0, 1.0f);
                
                if (g_inputModeName == "NativeKeyboardHook" && !key.bindKey.empty()) {
                    draw_list->AddRectFilled(ImVec2(kx+4, pianoY+65), ImVec2(kx+26, pianoY+87), IM_COL32(51,51,51,255), 4.0f);
                    draw_list->AddText(ImVec2(kx + 8, pianoY + 70), IM_COL32(255, 255, 255, 255), key.bindKey.c_str());
                }
            }
        }

        if (g_inputModeName == "None") {
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !hoveredNote.empty()) {
                GameEngine::instance().noteOn(hoveredNote);
                lastClickedNote = hoveredNote;
            } else if (ImGui::IsMouseReleased(ImGuiMouseButton_Left) && !lastClickedNote.empty()) {
                GameEngine::instance().noteOff(lastClickedNote);
                lastClickedNote = "";
            }
        }
        

        // --- SETTINGS MODAL ---
        ImGui::SetNextWindowSize(ImVec2(800, 800), ImGuiCond_FirstUseEver);
        if (ImGui::BeginPopupModal("Engine Configuration Dashboard", NULL, ImGuiWindowFlags_NoResize)) {
            
            // --- NEW: Section 0 (Mute Engine) ---
            ImGui::TextColored(ImVec4(0.0f, 0.8f, 0.82f, 1.0f), "0. Engine State");
            if (ImGui::Button(stagedMute ? "🔈 UNMUTE ENGINE (Pending Apply)" : "🔇 MUTE ENGINE (Pending Apply)", ImVec2(280, 40))) {
                stagedMute = !stagedMute; // Just toggle the temporary variable!
            }
            ImGui::Spacing(); ImGui::Separator(); ImGui::Spacing();

            ImGui::TextColored(ImVec4(0.0f, 0.8f, 0.82f, 1.0f), "1. Architecture Selection");
            ImGui::Combo("Select Driver", &s_activeApiIdx, apiCStrs.data(), apiCStrs.size());
            ImGui::Combo("Select Synthesis", &s_activeMusicIdx, musicCStrs.data(), musicCStrs.size()); 
            
            ImGui::Spacing();
            ImGui::TextColored(ImVec4(1.0f, 0.66f, 0.0f, 1.0f), "2. Driver & Synthesis Parameters");
            ImGui::Separator(); 
            
            static int lastApiIdx = -1;
            static std::map<std::string, std::array<char, 512>> apiParamBuffers;
            if (s_activeApiIdx != lastApiIdx) {
                apiParamBuffers.clear();
                std::string selApi = apiNames[s_activeApiIdx];
                if (globalApiConfig["AUDIO_DRIVERS"].contains(selApi)) {
                    for (auto& el : globalApiConfig["AUDIO_DRIVERS"][selApi]["params"].items()) {
                        std::string val = el.value().is_string() ? el.value().get<std::string>() : el.value().dump();
                        strncpy_s(apiParamBuffers[el.key()].data(), 512, val.c_str(), _TRUNCATE);
                    }
                }
                lastApiIdx = s_activeApiIdx;
            }

            ImGui::Text("Audio Driver Overrides (%s):", apiNames[s_activeApiIdx].c_str());
            ImGui::PushItemWidth(300);
            for (auto& kv : apiParamBuffers) ImGui::InputText(kv.first.c_str(), kv.second.data(), 512);
            ImGui::PopItemWidth();

            ImGui::Spacing();

            static int lastMusicIdx = -1;
            static std::map<std::string, std::array<char, 512>> musicParamBuffers;
            if (s_activeMusicIdx != lastMusicIdx) {
                musicParamBuffers.clear();
                std::string selMus = musicNames[s_activeMusicIdx];
                if (globalApiConfig["MUSIC_ENGINES"].contains(selMus)) {
                    for (auto& el : globalApiConfig["MUSIC_ENGINES"][selMus]["params"].items()) {
                        std::string val = el.value().is_string() ? el.value().get<std::string>() : el.value().dump();
                        strncpy_s(musicParamBuffers[el.key()].data(), 512, val.c_str(), _TRUNCATE);
                    }
                }
                lastMusicIdx = s_activeMusicIdx;
            }

            ImGui::Text("Music Engine Overrides (%s):", musicNames[s_activeMusicIdx].c_str());
            ImGui::PushItemWidth(300);
            for (auto& kv : musicParamBuffers) ImGui::InputText(kv.first.c_str(), kv.second.data(), 512);
            ImGui::PopItemWidth();

            // --- Sound Effect Section (post-render insert; default None) ---
            ImGui::Spacing(); ImGui::Separator();
            ImGui::TextColored(ImVec4(1.0f, 0.66f, 0.0f, 1.0f), "2b. Sound Effect (post-render)");
            static const char* sfxNames[] = { "None", "Amp", "Water" };
            static int s_sfxIdx = 0;
            ImGui::Combo("Sound Effect", &s_sfxIdx, sfxNames, IM_ARRAYSIZE(sfxNames));
            // Drive the engine's "sound_effects" param each frame from the selection.
            // None -> empty (old pipeline unchanged). Others open their OWN window
            // (open_ui) to tweak every setting live. Effects are source-agnostic —
            // they process the final buffer, so Water works on piano/EMA/guitar alike.
            if (s_sfxIdx == 1) {
                const char* ampJson =
                    "[{\"type\":\"amp\",\"open_ui\":\"1\",\"amp_model\":\"crunch\",\"drive\":\"2.0\","
                    "\"bass\":\"5\",\"mid\":\"6\",\"treble\":\"6\",\"master\":\"5\",\"presence\":\"5\","
                    "\"resonance\":\"5\",\"cabinet_type\":\"4x12\",\"output_volume\":\"0.7\"}]";
                strncpy_s(musicParamBuffers["sound_effects"].data(), 512, ampJson, _TRUNCATE);
                ImGui::TextDisabled("Amp opens its own window to change all its settings.");
            } else if (s_sfxIdx == 2) {
                const char* waterJson =
                    "[{\"type\":\"water\",\"open_ui\":\"1\",\"mix\":\"0.7\",\"murk\":\"850\","
                    "\"resonance\":\"1.6\",\"sway\":\"0.55\",\"sway_rate\":\"0.28\","
                    "\"wobble\":\"0.30\",\"wobble_rate\":\"1.2\",\"bubbles\":\"0.4\","
                    "\"bubble_rate\":\"3\",\"bubble_tone\":\"0.5\",\"flow\":\"0.25\","
                    "\"flow_rate\":\"0.5\",\"space\":\"0.3\",\"drive\":\"0.25\"}]";
                strncpy_s(musicParamBuffers["sound_effects"].data(), 512, waterJson, _TRUNCATE);
                ImGui::TextDisabled("Water opens its own window (14 levers; great on piano).");
            } else {
                musicParamBuffers["sound_effects"][0] = '\0';
            }

            // --- Input Mode Section ---
            ImGui::Spacing();
            ImGui::Separator();
            ImGui::TextColored(ImVec4(1.0f, 1.0f, 0.0f, 1.0f), "3. Input Mode");
            ImGui::Spacing();

            // Dropdown
            if (ImGui::Combo("Mode", &s_activeInputIdx, inputCStrs.data(), (int)inputCStrs.size())) {
                // Reset overrides for the new mode (will be reloaded from JSON defaults or kept empty)
                g_inputOverrides.clear();
            }

            // Display parameters for selected mode
            std::string selInput = inputNames[s_activeInputIdx];
            if (selInput == "NativeKeyboard") {
                // Load defaults from JSON once if not yet populated
                if (g_inputOverrides.empty() && globalApiConfig["INPUT_MODES"].contains("NativeKeyboard")) {
                    auto& params = globalApiConfig["INPUT_MODES"]["NativeKeyboard"]["params"];
                    for (auto& el : params.items()) {
                        std::string val = el.value().is_string() ? el.value().get<std::string>() : el.value().dump();
                        g_inputOverrides[el.key()] = val;
                    }
                }
                // Populate UI map (s_kbMapUI) from g_inputOverrides
                s_kbMapUI.clear();
                for (auto& [key, note] : g_inputOverrides) {
                    std::array<char, 16> buf = {0};
                    strncpy_s(buf.data(), buf.size(), key.c_str(), _TRUNCATE);
                    s_kbMapUI[note] = buf;   // note -> key buffer
                }
                ImGui::Text("Assignments (Target -> Key):");
                ImGui::BeginChild("BindingsChild", ImVec2(0, 200), true);
                ImGui::Columns(4, "BindCols", false);
                for (const auto& target : allMappableTargets) {
                    ImGui::AlignTextToFramePadding();
                    std::string shortName = (target.find("note_") == 0) ? target.substr(5) : target;
                    ImGui::Text("%s", shortName.c_str());
                    ImGui::SameLine();
                    ImGui::PushID(target.c_str());
                    ImGui::SetNextItemWidth(45);
                    ImGui::InputText("##bind", s_kbMapUI[target].data(), 16, ImGuiInputTextFlags_CharsUppercase);
                    ImGui::PopID();
                    ImGui::NextColumn();
                }
                ImGui::Columns(1);
                ImGui::EndChild();
                // (The binding editor that follows will automatically use s_kbMapUI)
            }
            else if (selInput == "MIDI") {
                if (g_inputOverrides.empty()) g_inputOverrides["port"] = "0"; // default
                ImGui::Text("MIDI Port:");
                static int selectedPort = g_inputOverrides.count("port") ? std::stoi(g_inputOverrides["port"]) : 0;
                static std::vector<std::string> midiPorts;
                static std::vector<const char*> midiPortCStrs;
                if (ImGui::Button("Refresh Ports")) {
                    midiPorts = GameEngine::getAvailableMidiPorts();  // static method
                    midiPortCStrs.clear();
                    for (auto& p : midiPorts) midiPortCStrs.push_back(p.c_str());
                }
                ImGui::SameLine();
                if (ImGui::Combo("##midiport", &selectedPort, midiPortCStrs.data(), (int)midiPortCStrs.size())) {
                    if (selectedPort >= 0)
                        g_inputOverrides["port"] = std::to_string(selectedPort);
                }
                // Also show other MIDI params (from JSON) if any (like "port")
                // Already handled by generic params display? We can skip text input for "port".
                // For now, the port combo is enough.
            }
            else {
                // None or other modes – show nothing or generic text fields if params exist
                // Use the standard param editing for any remaining parameters
                static std::map<std::string, std::array<char, 128>> inputParamBuffers;
                // load from g_inputOverrides
                inputParamBuffers.clear();
                for (auto& [k,v] : g_inputOverrides) {
                    strncpy_s(inputParamBuffers[k].data(), 128, v.c_str(), _TRUNCATE);
                }
                // but it's simpler to just leave empty.
            }
            
            
            
            // 3. Disable Apply if there are errors!
            
            if (ImGui::Button("APPLY & RESTART ENGINE", ImVec2(-FLT_MIN, 50))) {
                // 1. Build input overrides from UI
                if (selInput == "NativeKeyboard") {
                    g_inputOverrides.clear();
                    for (const auto& kv : s_kbMapUI) {
                        std::string key = kv.second.data();
                        key.erase(std::remove_if(key.begin(), key.end(), [](unsigned char c){ return std::isspace(c); }), key.end());
                        if (!key.empty() && key != "--")
                            g_inputOverrides[key] = kv.first; // key -> note
                    }
                } else if (selInput == "MIDI") {
                    // g_inputOverrides already contains "port" from the combo
                } // else None – g_inputOverrides stays empty

                // 2. Audio/music overrides
                g_userApiOverrides.clear();
                for (auto& kv : apiParamBuffers) g_userApiOverrides[kv.first] = std::string(kv.second.data());
                g_userMusicOverrides.clear();
                for (auto& kv : musicParamBuffers) g_userMusicOverrides[kv.first] = std::string(kv.second.data());

                // 3. Restart engine (reads s_activeInputIdx and g_inputOverrides)
                GameEngine::instance().shutdown();
                BootEngine();

                // 4. Restore mute
                isEngineMuted = stagedMute;
                GameEngine::instance().setDeepMute(isEngineMuted);

                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup(); // <----- ADD THIS EXACT LINE HERE!
        }
        
    
        
    
        // ============================================================================
        // 4. TRACK SELECTION MODAL (RESTORED - This loads the notes into the engine!)
        // ============================================================================
        // ============================================================================
        // 4. TRACK SELECTION MODAL (Properly placed outside of settings!)
        // ============================================================================
        if (m_showTrackModal) ImGui::OpenPopup("Select MIDI Tracks");
        if (ImGui::BeginPopupModal("Select MIDI Tracks", &m_showTrackModal, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::Text("Select the tracks you want to play/visualize:");
            ImGui::Separator();
            ImGui::BeginChild("TrackList", ImVec2(400, 300), true);
            for (int i = 0; i < (int)m_availableTracks.size(); i++) {
                bool selected = m_trackSelections[i];
                if (ImGui::Checkbox(m_availableTracks[i].second.c_str(), &selected)) {
                    m_trackSelections[i] = selected;
                }
            }
            ImGui::EndChild();
            ImGui::Separator();
            
            if (ImGui::Button("CANCEL", ImVec2(120, 0))) { 
                m_showTrackModal = false; 
                m_pendingScorePath = "";
                ImGui::CloseCurrentPopup(); 
            }
            ImGui::SameLine();
            if (ImGui::Button("LOAD SELECTED", ImVec2(120, 0))) {
                std::vector<int> selectedIds;
                for (int i = 0; i < (int)m_trackSelections.size(); i++) {
                    if (m_trackSelections[i]) selectedIds.push_back(m_availableTracks[i].first);
                }
                
                // Load MIDI/MXL Data!
                GameEngine::instance().loadScoreFromTracks(m_pendingScorePath, selectedIds);
                BuildFallingNotes(); 
                
                m_showTrackModal = false;
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        
        // END THE MAIN UI WINDOW
        ImGui::End();

        ImGui::Render();
        int display_w, display_h;
        glfwGetFramebufferSize(window, &display_w, &display_h);
        glViewport(0, 0, display_w, display_h);
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        glfwSwapBuffers(window);
    }

    GameEngine::instance().shutdown();
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();

    return 0;
}