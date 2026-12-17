// Footswitch.h -- a plain on/off foot switch on a 3.5 mm jack (sound card
// Line In) read as HELD / RELEASED, for the RPM pedal's gas.
//
// What the switch does to the input (measured on the Realtek Line In):
//   released : the input floats and picks up mains hum (~ -50 dBFS at 50/60 Hz);
//   pressed  : the switch shorts the tip to ground: the hum is gone (~ -90 dBFS);
//   the edges: a click. Pressing makes a sharp step DOWN (to -1 within 1 ms),
//              releasing a sharp step UP. After a press the input drifts back
//              slowly (the card's input capacitor) -- slow, so never mistaken
//              for an edge.
// So: an edge sets the state at once (no waiting), and the hum, once the
// click has died away (~0.6 s), confirms it and corrects any missed edge.
//
// Nothing has to be set up: while someone wants it (the RPM pedal is on the
// board), a background thread opens the Line In (or, failing that, the first
// capture device), learns the hum while the switch rests, and reports
// present() when a switch is plugged in (hum there) and held().
// The audio thread only reads atomics.
#pragma once

namespace footswitch {
void want(bool on);    // counted (true = +1, false = -1); the first call starts the watcher thread
void prepare();        // start the watcher thread now (it opens nothing until someone wants it): so a later want() from the audio
                       // thread costs only an atomic add. LEPP_NO_AUDIO_IN=1 in the environment: no input is ever opened (tests)
bool present();        // a switch was found on an input
bool held();           // the switch is down (gas)
const char* deviceName();   // where it was found ("" = none)
// Tests: the hum now / at rest (20 ms RMS of the 40..75 Hz band), the last edge seen, edges so far.
void debug(float& humNow, float& humIdle, float& lastEdge, int& edges);
} // namespace footswitch
