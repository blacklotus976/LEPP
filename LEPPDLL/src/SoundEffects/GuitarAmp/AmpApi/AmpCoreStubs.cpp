// AmpCoreStubs.cpp -- what the amp core DLLs need to link the amp alone (no engine, no screens of lepp.dll).
#include "ComponentLifetime.h"
int lepp_screen_frame_try_begin(void) { return 0; }   // no screen ever draws in this test
void lepp_screen_frame_end(void) {}
#define DR_WAV_IMPLEMENTATION
#include "dr_wav.h"
