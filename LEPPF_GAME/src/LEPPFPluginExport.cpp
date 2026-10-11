// LEPPFPluginExport.cpp -- makes leppf_game.dll a LEPP component DLL.
//
// LEPPF (the QML piano visualizer) is built OUTSIDE the engine and LEPP
// Control, against lepp.dll's public headers only, and announced through
// lepp_plugin.h. Any LEPP host (LEPP Control's GAME row -> "Browse DLL...",
// or lepp_register_plugin() + lepp_set_game() from any language) loads it
// on demand and wires it through the IGame hooks: note sink, active engine,
// GraphicsInfo cache and the per-frame tick().
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "lepp_plugin.h"
#include "LEPPFGame.h"

LEPP_PLUGIN_EXPORTS(
    LEPP_GAME("QML Piano Visualizer (LEPPF)", LEPPFGame))
