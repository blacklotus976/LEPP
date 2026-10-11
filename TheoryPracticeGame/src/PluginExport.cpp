// PluginExport.cpp — announces this DLL as a LEPP component.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "lepp_plugin.h"
#include "TheoryPracticeGame.h"

LEPP_PLUGIN_EXPORTS(
    LEPP_GAME("Theory Practice", TheoryPracticeGame))