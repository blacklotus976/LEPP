// StudioApp.h -- LEPP Studio: the raylib edition of LEPP Control.
// Same engine, same C API only (lepp_sdk.h), different face:
//   FLOW     every engine group as a lane: input -> engine -> effects -> mix,
//            all flowing into the sound card; add/remove groups and effects.
//   STUDIO   record (count-in, click, every stream into RAM), the loops
//            timeline (drag / loop / mute / gain), takes, STORE to WAV.
//   LIBRARY  VST3 plugins and component DLLs, settings, how it all works.
#pragma once
#include <map>
#include <set>
#include <string>
#include <vector>
#include "lepp_sdk.h"
#include "raylib.h"

class StudioApp {
public:
    StudioApp();
    ~StudioApp();
    void frame();                 // one UI frame (between BeginDrawing/EndDrawing)
    void afterFrame();            // destroys what a swap retired (outside the frame)
    // Self-test (LEPP_STUDIO_SHOTS): switch page / set up a small demo session.
    void showPage(int page) { m_page = (Page)page; }
    void demoSetup();

private:
    LeppRuntime* m_rt = nullptr;
    enum class Page { Flow, Studio, Library, Memory } m_page = Page::Flow;
    bool m_booted = false;

    // what each slot shows (updated only when the runtime accepted it)
    std::string m_api = "WASAPI_Exclusive", m_engine = "LEPPEW", m_input = "None", m_layer = "None", m_game = "None";

    // effects the app added, per group (0 = main)
    struct Fx { int id = 0; std::string name; };
    std::map<int, std::vector<Fx>> m_fx;
    std::map<int, std::map<int, std::vector<Fx>>> m_chFx;   // per group, per channel
    std::map<int, bool> m_showChannels;
    std::map<int, std::vector<bool>> m_channelMuted;
    std::string m_newEngine = "SoundFontEngine", m_newInput = "None";

    // studio
    std::set<std::pair<int, int>> m_selected;
    std::pair<int, int> m_listening{0, -1};
    int  m_countInBars = 1;
    bool m_everyGroup = true;
    int  m_overdubMode = 0;          // 0 alone, 1 over the loops, 2 WITH the loops
    int  m_format = 3;               // LeppSampleFormat (32-bit float)
    float m_pxPerSec = 70.0f;
    bool m_snap = false;
    bool m_wasRecording = false;
    double m_clipUntil = 0;
    bool m_playWhileRec = true;      // the loops play while recording
    std::string m_cardChoice = "Off";
    std::set<int> m_clipTicks;       // clips ticked for merge / export
    int m_selClip = 0;               // a range dragged on one clip, in clip frames
    long long m_selA = 0, m_selB = 0;
    bool m_selDragging = false;
    int m_toolSelect = 0;            // 0 move clips, 1 select a range
    int m_fxClip = -1;               // whose effects are open (0 = the card, -1 = none)
    bool m_exportOpen = false, m_exportTicked = false, m_exportWaiting = false;
    int m_exportRate = 0, m_exportFormat = 5;   // 5 = MP3
    int  m_dragClip = 0;
    long long m_dragStart = 0;
    float m_dragAccum = 0;
    std::vector<float> m_pkMin, m_pkMax;

    struct StoreRow { int take = 0, track = 0; long long offset = 0; std::string name, folder; };
    std::vector<StoreRow> m_storeRows;
    bool m_storeOpen = false, m_storeTogether = false;
    std::string m_storeFolder, m_storeMixName;

    // ── helpers ──────────────────────────────────────────────────────────
    std::string lastError() const;
    void fail(const std::string& fallback = "");
    std::vector<std::string> engineOptions() const;
    std::vector<std::string> effectOptions() const;
    std::vector<std::string> inputOptions() const;
    std::string groupName(int id) const;
    int groupIndex(int id) const;            // 0 main, 1.. extra groups in order

    void setEngine(const std::string& name);
    void setInput(const std::string& name);
    void addEffect(int group, const std::string& name);
    void registerSavedPlugins();

    // ── pages ────────────────────────────────────────────────────────────
    void drawSidebar(Rectangle r);
    void drawHeader(Rectangle r, const char* title, const char* subtitle);
    void drawFlow(Rectangle r);
    float drawLane(int groupId, float x, float y, float w, Vector2& outAnchor);
    int fxRows(int groupId, float fxWidth) const;
    float laneHeight(int groupId, float laneWidth) const;
    void drawAddLane(float x, float y, float w);
    void drawConsole(Rectangle r, const std::vector<int>& groupIds);
    void drawStudio(Rectangle r);
    void drawTransport(Rectangle r);
    void drawTimeline(Rectangle r);
    void drawTakes(Rectangle r);
    void drawInputStrip(Rectangle r);
    void drawFxModal();
    void drawExportModal();
    void addSlotEffect(int clip, const std::string& name);
    void drawWave(int take, int track, long long start, long long frames, Rectangle r, Color c);
    void openStore();
    void drawStoreModal();
    // ── The take editor (a track in RAM, edited in a popup) ──
    struct TakeEditor {
        bool open = false, askDone = false, askDiscard = false, changed = false;
        int take = 0, track = 0, rate = 48000;
        std::string name;
        std::vector<float> buf;                       // interleaved stereo, the edited audio
        std::vector<std::vector<float>> undo;         // earlier versions (a few)
        std::vector<float> pkMin, pkMax;              // 256-frame peaks of buf (redone after each edit)
        long long selA = 0, selB = 0;                 // selection, frames
        long long viewA = 0, viewB = 0;               // the visible part, frames
        bool dragging = false;
        int audition = 0;                             // a temporary take being played (deleted after)
    } m_ed;
    bool m_followInput = true;       // record at the incoming sound's own rate (the Rack box: "follow input")
    int  m_followTried = 0;          // the last rate we asked for (never retried in a loop)
    int  m_storeRate = 0;            // STORE: 0 = as recorded, else convert to this
    void followInputRate();
    bool m_barView = false;          // time view (seconds) / bar view (bars + the metronome clicks), clips and the take editor
    bool m_moveClips = false;        // the Move button: on = drag clips, off = click sets the playback cursor
    long long m_cursor = 0;          // where Play starts (timeline frame)
    int m_realizeClip = 0;           // the looping clip being realized (0 = no question showing)
    long long m_realizeEnd = 0;      // until where (timeline frame)
    void drawRealizeModal();
    void realizeLoop(int clipId, long long endFrame);
    int m_mergeAsk = 0;   // 1 = merging ticked clips, 2 = merging ticked RAM tracks: the question is showing
    void openEditor(int take, int track);
    void mergeRamTracks(bool replaceFirst);
    void drawEditorModal();
    void edPeaks();
    void edPush();
    void edStopAudition();
    void drawLibrary(Rectangle r);
    void drawMemory(Rectangle r);
};
