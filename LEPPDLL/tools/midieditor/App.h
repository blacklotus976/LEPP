// App.h -- what the parts of the editor window share.
#pragma once
#include "Doc.h"
#include "Player.h"
#include "Ui.h"
#include "MidiEdShared.h"
#include <atomic>
#include <mutex>
#include <set>
#include <string>
#include <vector>

struct App {
    med::Doc doc;
    uint64_t version = 1;            // every change of the song
    uint64_t compiledVersion = 0;
    bool dirty = false;
    double lastEditTime = 0.0, lastAutosave = 0.0;

    std::vector<med::Doc> undo, redo;

    med::Player player;
    medlink::Shared* link = nullptr;
    std::mutex linkMutex;

    // Selection of what we work on
    int activeLayer = 0;             // new notes go here
    int targetLane = 1;              // the lane the last click landed in

    // View
    enum class Main { Timeline, Cube } mainView = Main::Timeline;
    bool showPaper = false, showAnalysis = false, showChannels = true;
    bool ghostOthers = true, follow = true, showChords = true;
    bool linkScroll = true;          // paper and timeline show the same place
    double linkBeat = 0.0;           // the beat at the top of whichever scrolled last
    double paperCursorBeat = -1.0;   // where the paper will write, shown on the timeline
    bool askBeforePlay = true;
    bool cubePickOnly = false;       // the cube inside the merge editor: picking changes nothing else
    std::set<int> mergeLayers;       // channels with overlaps, marked in the cube
    std::string graphImagePath;      // saved at the end of this frame, from graphRect
    Rectangle graphRect{};
    bool filterOn = false;           // the time filter: 3D, timeline, selecting and export work inside it
    double filterA = 0.0, filterB = 0.0;
    int sideTab = 0;                 // 0 channels, 1 versions
    std::string lastPdf;             // the paper exported last
    bool closePending = false, closeFromHost = false, closeFinal = false, discard = false;
    int linkFrom = 0;                // 0 nothing new, 1 the timeline moved, 2 the paper moved
    double gridBeats = 0.0;          // 0 = gridless
    bool gridTriplet = false, snapScale = false, pencil = false;
    std::set<int> foldedBranches;    // a branch shown as its playing variant only

    std::vector<med::RouteInfo> routes;
    int routeSeen = -1;
    std::string status;
    double statusUntil = 0.0;
    double lastFrameMs = 0.0;

    std::vector<med::Note> clipboard;

    // Modal screens
    enum class Modal { None, Export, AddMidi, Program, Route, Scales, BarSettings, Rename, ConfirmClose, PlayChoice, Palette, MergeEditor, AmpEdit } modal = Modal::None;
    int modalLayer = -1, modalBar = -1, modalLane = -1;
    std::string modalPath, modalText;
    bool quit = false, wantShotLater = false;

    // Test hooks
    std::string shotPath;
    int shotFrame = -1;
};
extern App G;

// ── Song changes ─────────────────────────────────────────────────────────────
void snapshot();                     // call BEFORE a change: makes it undoable
void changed();                      // call AFTER a change
void doUndo();
void doRedo();
void say(const std::string& text, double seconds = 4.0);

void loadMidi(const std::string& path);
void newDoc();
void resetViewForSong();             // timeline view follows a new song
void syncRoutes();                   // presets and routes -> the engines
void sendNote(int group, int channel, int pitch, float vel);
void previewNote(int layer, int pitch, bool on);
void setChannelVolumeFor(int layer);
void sendCmd(int kind, int a, int b, int c, float f, const char* text);
med::Lane& targetLaneRef();
int  ensureActiveLayer();

// ── The parts ────────────────────────────────────────────────────────────────
void drawTimeline(Rectangle area);
void timelineFocusBeat(double beat);
double timelineCursorBeat();
double timelineTopBeat();
void timelineInvalidate();           // the song's shape changed
void drawCube(Rectangle area);
void pianoStrip(float x, float y, float w, float h, int lo, int hi, const bool* used);   // the keys, with the notes in use marked
void drawChannels(Rectangle area);
void drawVersions(Rectangle area);
void drawPaper(Rectangle area);
void exportPaperPdf();               // asks where
bool writePaperPdf(const std::string& path, std::string& err);
void setPaperDump(std::string* out);   // tests: what the PDF prints, as text
void drawAnalysis(Rectangle area);
void drawModals();
void openRoutePicker(int layer);
void openProgramPicker(int layer);
std::vector<ui::Item> chordMenu(med::Lane* lane, int noteId);
std::vector<ui::Item> layerMenu(int layer);
tonal::Scale currentScaleAt(double beat);
void applyLayerLive();
void selectionAction(const std::string& what);   // pitch+1, time-, longer, quantize...
std::vector<ui::Item> selectionMenu();
void requestPlay();                  // asks which variants first, if any lie ahead
