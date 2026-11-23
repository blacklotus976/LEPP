// FxUiGuide.inl -- the amp's built-in manual: a GUIDE button on the amp screen opens it. Included by FxUiMain.cpp (the text(), pillButton(),
// rgb(), gMouse, g and gNoInput helpers are defined there). Sections on the left, the text of the chosen one on the right, wheel to scroll.
// Edit the text below; one paragraph per line, "* " starts a bullet, "# " a small heading.

struct GuideSection { const char* title; const char* body; };
static const GuideSection kGuide[] = {
{ "START HERE",
"# How the sound travels\n"
"Guitar -> the pedals that sit BEFORE the amp (left to right, row by row) -> the AMP (preamp, tone, power) -> the pedals AFTER the amp (its effects loop) -> the cabinet and microphones -> OUT.\n"
"The dark tile with the word AMP shows where the amp sits in the row. Pedals before it shape what goes into the amp (drive, wah, compressor); pedals after it are time effects (delay, reverb).\n"
"# Moving things\n"
"* Footswitch (the round chrome button under a pedal): turns it on or off. A red lamp means on. Turning a pedal off or on fades, it never clicks.\n"
"* Knobs: drag up or down. The mouse wheel also turns them. Hold SHIFT for fine steps. Right-click puts a knob back to its default.\n"
"* Drag a pedal by its body (not a knob) to change the order of the chain. The order is saved with presets.\n"
"* SPACE taps the tempo of the delay.\n"
"# Settings and presets\n"
"* SETTINGS opens the presets: type a name, STORE CURRENT. Every knob and the pedal order are stored. LOAD and DELETE are on each row. IMPORT / EXPORT move a sound to another computer.\n"
"* FREEZE locks every knob and the pedal order exactly as they are (the footswitches and the tuner still work). It is remembered after a restart. Press it again to unlock.\n"
"# Meters\n"
"The two meters on the left of the faceplate show the level going IN and OUT. Aim for IN peaking around -12 to -6 dB. Set that with the gain knob of your interface first; the digital gain only comes after the card."
},
{ "THE AMP: SWITCHES",
"# The four switches, from the outside in\n"
"* AMP ON: the whole amp. Off, the sound passes the amp untouched (the pedals and the cabinet still work). Switching fades, it never clicks.\n"
"* AMP STAGE: the amp's own gain, tone and power sections as one block. Off, those three are skipped together.\n"
"* PREAMP: the tube gain stages (GAIN, STAGES, BIAS, TIGHT). Off, the amp does not disappear: a CLEAN preamp (+13 dB, no clipping until it is pushed hard) takes its place, so the tone stack, the power amp and the level stay as they were.\n"
"* TONE: the tone stack (BASS, MIDDLE, TREBLE, SCOOP, CUT). Off, the stack is skipped.\n"
"* POWER: the power amp's drive, sag and clipping. Off, those are skipped; PRESENCE and RESONANCE still work.\n"
"* BRIGHT: a treble bleed across the gain control. It is strongest at low gain and fades as the gain goes up (like a real bright cap).\n"
"# Conditions: what needs what\n"
"* AMP ON must be on for anything inside the amp to be heard. AMP STAGE must be on for PREAMP, TONE and POWER to do anything: they are inside it.\n"
"* PREAMP, TONE and POWER are independent of each other: any combination works, six models, 1 to 5 stages. All of them off with AMP STAGE on is a clean path through the amp.\n"
"* GAIN and STAGES only matter while PREAMP is on. BASS, MIDDLE, TREBLE, SCOOP and CUT only while TONE is on. MASTER, SAG, NFB and WATTS only while POWER is on.\n"
"* The cabinet is a separate switch (CABINET, on its own panel). The amp with the cabinet off is the raw amp: very bright and fizzy, as it would be without a speaker.\n"
"* If nothing comes out: check AMP ON, the VOLUME knob of the cabinet panel, a TUNER set to MUTE, and the GATE knob (a high gate threshold closes on quiet notes).\n"
"All 1536 combinations of these switches (six models, 1 to 4 stages) are tested automatically for silence, noise and runaway level."
},
{ "THE AMP: KNOBS",
"# Preamp\n"
"* GAIN: how hard the guitar hits the first tube stage.\n"
"* STAGES: how many gain stages are chained (1 to 5). More stages: more saturation and compression, more sustain.\n"
"* TUBE: Soft clip is the tuned default. Triode is a real 12AX7 stage (the Koren model with its plate load and grid current, Koren 2003): lopsided, with a hard grid side and a long cutoff side. It is hotter, so lower GAIN with it.\n"
"* BIAS: how lopsided the tubes are. More bias adds even harmonics (warmth, a rounder, more 'tube' sound).\n"
"* GATE: a noise gate in front of the gain, working with the preamp off too. The knob is a threshold in dB: -78 dB + 58 dB x knob (0 = off, 0.2 = -66 dB, the hiss of an ordinary interface; 0.5 = -49 dB; 1 = -20 dB). It opens above the threshold and closes only 6 dB under it, after the GATE HOLD time (40 ms by default), so a decaying note does not chatter. Closed, it is silent (-120 dB): at 0.25 the hiss of a high-gain amp goes from -9 to -92 dBFS.\n"
"* GATE REL: how long the gate takes to close, in milliseconds per 60 dB.\n"
"* GATE HOLD: how long the gate stays open after the signal falls under half the threshold, 0 to 200 ms (40 by default). Short (5 to 10 ms) = a tight chug; long = no chatter on a decaying note.\n"
"* TIGHT: the high-pass in front of the first gain stage, 30 Hz to 300 Hz (the Tube-Screamer-in-front trick of metal). Higher is tighter: the chug stops dead instead of ringing on. The later stages follow it at 90 %. Each voicing starts at its own value.\n"
"# Tone stack\n"
"* STACK: Interacting is the real passive network of a classic American, British or chime-style amp (Yeh and Smith 2006): the three knobs change each other, and at noon the middle is scooped as on a real amp. Which amp: the amp model sets it (American = a tweed-era combo, British = a high-gain stack, Modern = a scooped high-gain amp; a clean twin, a chime-style amp and a small combo are in the settings file as tone_model). Shelves is the old independent set of three filters.\n"
"* BASS, MIDDLE, TREBLE: 5 is the middle of the pot. All three are linear pots, as in the paper.\n"
"* SCOOP: cuts the middle (in dB) for the 'scooped' metal sound. CUT: a treble roll-off, like the Vox 'cut' knob.\n"
"# Power amp\n"
"* MASTER: the power amp's drive. High settings push the power tubes into overdrive.\n"
"* SAG: how much the power supply sags under a loud note (a softer, spongier feel).\n"
"* NFB: negative feedback. High is tight and clean; low is loose, with more harmonics.\n"
"* WATTS: the power rating. A lower wattage breaks up earlier.\n"
"* PRESENCE: the treble of the power amp's feedback. RESONANCE: the bass of it (a speaker-like thump).\n"
"* TUBES: 6L6 (clear, scooped, American), EL34 (mid-rich, British), KT88 (big, tight, clean headroom), 6V6 (small, early breakup, sweet).\n"
"# Models\n"
"The header shows the voicing: clean, crunch, lead, hi_gain, bass or acoustic. Each is a different set of gain structure and tone-stack frequencies. Pick it in the presets or the settings file (amp_model)."
},
{ "CABINET AND MICS",
"# The speaker\n"
"* CABINET: the speaker model on or off. ENCLOSURE: 1x12, 2x12, 4x12, open back, 8x10 bass. SPEAKER: Own, Vintage 25, Modern 60, British 75, Alnico blue, Jazz 12, Bass 10: each has its own low resonance, break-up and top roll-off.\n"
"# The microphones (the physics is modelled: proximity effect, off-axis loss, the comb of two cones, the back wall)\n"
"* MIC: Dynamic (57-style), Dyn large, Ribbon, Condenser. POSITION: cap (bright) to cone edge (dark). DISTANCE (cm): close gives more bass (proximity effect); far gives more room.\n"
"* ANGLE: turned away from straight on, the highs fall away. ROOM: how much of the room (a back-wall echo) is heard. WIDTH: the stereo spread.\n"
"* MIC 2: Off, Blend (the second mic mixed into the first), or Stereo (one mic each side). TYPE 2, DIST 2, ANGLE 2, LEVEL 2: the second mic's own settings.\n"
"# The rest\n"
"* LOW CUT and HIGH CUT: clean-up filters after the speaker. VOLUME: the output level of the whole device.\n"
"* FX ORDER: Pre-Cab puts the effects loop pedals into the speaker; Post-Cab puts them after it (a clean, studio-style delay or reverb)."
},
{ "EVERY PEDAL, ONE BY ONE", "" },
{ "TUNER, GATE, COMP, VOLUME, BOOST",
"# TUNER\nShows the note and how many cents sharp or flat. OUTPUT: Thru (you hear yourself) or Mute (silent while tuning). CAL: moves A4 away from 440 Hz.\n"
"# GATE\nA noise gate. THRESH: the level under which it closes. REL: how slowly it closes. HYST dB: the gap between opening and closing (stops chatter). ATTACK: how fast it opens.\n"
"# COMP\nA compressor. THRESH and RATIO set how much loud notes are squeezed. ATK and REL are its speed. MIX blends it with the dry sound (parallel compression). MAKEUP raises the level after.\n"
"# VOLUME\nA plain volume pedal for the whole chain position it sits in.\n"
"# BOOST\nA clean level boost in dB: push the amp harder, or lift a solo."
},
{ "WAH, ENV FILTER, TALK BOX",
"# WAH\nThe Crybaby circuit: a resonant peak that sweeps from 413 Hz (heel, sharp) to 2.2 kHz (toe, broad). MODE LFO sweeps on its own (RATE, DEPTH); MODE Pick sweeps with how hard you play (an auto-wah). The sharpness is not a knob: it is the circuit's, and it changes along the pedal's travel. WAH min and TOP choose the part of the travel the sweep uses (the frequency of the peak, up to 2.2 kHz). It has no dry path, like the pedal.\n"
"# ENV FILTER\nA filter opened by your playing (SENS), over a RANGE, with a sharpness (PEAK), closing again over DECAY, starting from LOW Hz.\n"
"# TALK BOX\nMakes the guitar say vowels. VOWEL picks it (A, E, I, O, U), TALK lets your playing move it, MOUTH is how open, SPEED how fast it moves, LEVEL the output."
},
{ "OVERDRIVE, FUZZ, OCTAVE",
"# OVERDRIVE\nTYPE: Off, Mid-hump (mid-focused, smooth), Blues (open, a touch asymmetric), Distort (hard clip), Treble (a germanium treble booster: the circuit; DRIVE is its volume pot). DRIVE is the amount, BOOST the output level. ASYM bends the clipping off-centre: even harmonics, a rounder, more amp-like edge. Runs oversampled and antialiased.\n"
"# FUZZ\nTYPE: Classic (two hard stages and a tone tilt), Sustain (a four-transistor sustain fuzz, from its schematic) or Germanium (a two-transistor germanium fuzz, from its schematic). SUSTAIN: the gain (Face: the fuzz pot). TONE: dark to bright. LEVEL: output. BASS CUT: keeps the low end from turning to mud. CLIP: how hard the second stage clips. ASYM: the same off-centre bias as the overdrive.\n"
"# DIST (metal distortion)\nA high-gain distortion built like the real thing, stage by stage. GAIN: the op-amp gain stage of a mid-hump overdrive (22 dB with the knob at 0, 41 dB at 10). TIGHT: the corner of that stage in Hz (60 to 1500; the mid-hump overdrive has 720): the low string is boosted far less than the top, so it does not turn to mush in the clipper. Raise it for a tighter, more articulate chug, lower it for a bigger, looser low end. DIODE: silicon (clips at 0.69 V, hard and bright) or germanium (0.37 V, softer, sooner). MID and MID Hz: one peaking band after the clipper, -12 to +12 dB, 300 Hz to 2 kHz: scoop it (-4 to -6 at 800 Hz) for rhythm, push it for leads. HI CUT: a 2-pole low-pass that takes the fizz off the top, 2 to 12 kHz. LEVEL: the output.\n"
"# CHORUS\nOne player becomes several: the same voice, a few milliseconds late, every copy a little different in time (so a little out of tune and out of step with the others), and each at its own angle in the stereo picture. The ear hears an ensemble: thicker, wider, shimmering. RATE: how fast the delays move, 0.05 to 10 Hz. DEPTH: how far (the delay swings by half of DEPTH x DELAY). DELAY: the middle delay, 5 to 30 ms. VOICES: 1 to 4 copies, their movements spread evenly round the circle. WIDTH: how far behind the right side moves compared with the left, 0 = both alike (mono) to 1 = opposite, so one side lengthens while the other shortens: that is the Dimension D / Juno width. SHAPE: Sine, or Triangle (a steady pitch change on each half). MODE: Hi-Fi (clean) or BBD (extra low-pass in front of the delay, like the filters round a bucket-brigade chip). TONE: a low-pass on the copies, 2 to 16 kHz, open at the top. MIX and LEVEL as usual. Stereo: put it AFTER the amp (the default), a mono pedal after it would fold the two sides together.\n"
"# FREQ SHIFT (frequency shifter)\nEvery frequency moves by the same number of Hz (not by a ratio like a pitch shifter), so a note's harmonics stop being harmonic: 100 Hz up turns a 220 Hz note with its 440 and 660 into 320, 540 and 760. A few Hz gives the endless rising or falling phase (barber-pole); large shifts are metallic and bell-like. SHIFT: -1 to +1, the shift in Hz = 1000 x the knob cubed, so the middle of the travel is the fine region (0.1 = 1 Hz, 0.5 = 125 Hz, 1 = 1 kHz). FEEDBACK: the shifted sound goes round again, each pass moving it by another step: a spiral of tones, each FEEDBACK times the last. MODE: Up, Down, or Both (up on the left, down on the right). MIX is a straight cross-fade: at SHIFT 0 the pedal is exactly the input.\n"
"# T-ZERO FLANGE (through-zero flanger)\nA flanger adds a copy a few milliseconds late: the two cancel at certain frequencies (a comb) and the comb sweeps. On tape the copy could also come EARLIER than the original, so the delay passed through zero and the comb opened and came back inverted: the jet sound. Here both paths are delayed so that can happen. THE DRY SOUND IS DELAYED BY DEPTH + |MANUAL| + 0.5 ms (2.5 ms at the defaults). RATE: 0.05 to 10 Hz. DEPTH: how far the copy swings either side of MANUAL, 0.1 to 4 ms. MANUAL: the middle of the sweep, -4 to +4 ms (0 = it sweeps through zero symmetrically). FEEDBACK: -0.95 to 0.95 (negative sharpens the notches: metallic). WIDTH: how far behind the right side is, 0 to 1. SHAPE: Sine or Triangle. POLARITY: In-phase (a peak at zero delay) or Inverted (a deep null at zero delay: the classic whoosh). BLEND: the copy's level.\n"
"# AUTO-PAN\nThe sound sweeps from side to side. RATE, DEPTH (0 = nothing, 1 = hard left to hard right), SHAPE (sine, triangle, soft square). Constant loudness at every angle.\n"
"# LOOPER\nPress MODE to Rec, play a phrase, switch to Play: it repeats. Dub layers more on top (FEEDBACK is how much of the old layers stays). Stop rewinds. 12 seconds.\n"
"# BBD DELAY\nAn analog delay: every repeat darker. CHIP sets the range of TIME, REPEATS the number of echoes, TONE how dark, MOD a slow wobble.\n"
"# OPTO COMP\nA smooth leveling compressor. PEAK RED. is how much, GAIN the make-up, MODE Compress or Limit. It lets go slowly after a long loud passage.\n"
"# PHASE\nA four-stage phase shifter. SPEED, DEPTH, MIX (0.5 is the pedal).\n"
"# ROOM\nAn empty room, and the sound bouncing in it. WIDTH, DEPTH and HEIGHT are the room in metres; ABSORB is how soft its walls are (0 = bare concrete, 1 = padded). The echoes come from where they would really come from (floor, ceiling, walls, corners), later and quieter the farther they travelled, darker the more walls they hit. MIX 1 is the real level. A bigger room has later echoes and a longer tail; a small, soft one is a booth.\n"
"# LADDER (resonant filter)\nFour one-pole filters in a row with the output fed back to the input: a 24 dB per octave low-pass that rings at the cutoff when the resonance is high, and sings by itself above 0.95. CUTOFF: 0 to 10 on an exponential scale, 20 Hz at 0 to 12 kHz at 10 (about 6.1 is 1 kHz). RESONANCE: 0 to 1. DRIVE: 0 to 10, a pre-gain of 1 to 10 into a saturating stage (it warms and compresses the resonance). MODE: LP 24, LP 12, BP, HP 24. As on the real circuit, more resonance takes the low end out of the passband.\n"
"# HOW TO CHUG\nA chug is a palm-muted low note that starts hard and stops dead, played in a tight rhythm. It needs five things:\n"
"* A TIGHT low end BEFORE the gain: the DIST pedal with TIGHT at 500 to 900 Hz, or a mid-hump overdrive in front with DRIVE low. Without it the low E fundamental is boosted as much as the rest, and it blooms into mud.\n"
"* High gain with compression: GAIN 5 to 7 on the DIST and 4 stages in the amp. The palm-muted note decays 12 dB in 70 ms; at high gain it comes out flat, a square chunk of sound.\n"
"* A gate that cuts it at the end: NOISE GATE at about 0.35 (-58 dB), GATE HOLD 5 to 10 ms, GATE REL 20 to 40 ms. The default hold (40 ms) is for notes that ring; for chugging it is too long.\n"
"* The mids: scoop a little (MID -4 dB at 800 Hz) and keep the 2 to 4 kHz, which is the pick attack you hear in a chug.\n"
"* Less noise: noise lives between the notes, where the gate closes. A pedal gate (NOISE GATE pedal) in front of the DIST is the cleanest; leave the gain no higher than the note needs.\n"
"# OCTAVE\nAnalog-style octaves for single notes. -1 and -2: one and two octaves down (a divider that follows your pitch). +1: an octave up. DRY: the original. TRACK: the highest frequency it follows; SUB TONE: darkens the sub-octaves."
},
{ "MOD, VIBE, ROTARY, HARM-TREM",
"# MOD\nTYPE: Tremolo, Chorus, Flanger, Phaser, Vibrato. RATE: speed. DEPTH: how far. FDBK: feedback (flanger, phaser). MIX: wet/dry.\n"
"* STAGES (phaser): 2 to 12 all-pass stages in series. Each pair of stages makes one more notch.\n"
"* SPRD (phaser): fans the stages' frequencies apart, so the notches spread.\n"
"* VOICE (chorus, flanger): 1 to 4 voices read from the same delay line, a fraction of a cycle apart: a fuller, wider sound at the same loudness.\n"
"* SHAPE: the sweep from a smooth sine to a squarer, choppier one.\n"
"# VIBE\nA univibe-style phase sweep. RATE, DEPTH, MIX, SHAPE.\n"
"# ROTARY\nA rotary speaker (horn and drum). SPEED: slow or fast; RAMP s: the time the speaker takes to speed up or slow down. DRIVE: the tube preamp of the cabinet. HORN Hz: where the horn takes over. MIX.\n"
"# HARM-TREM\nThe 'brownface' tremolo: the lows and the highs throb in opposite phase, a softer, swirling pulse. RATE, DEPTH, XOVER (the split frequency), SHAPE."
},
{ "DELAY, TAPE, REVERB",
"# DELAY\nTIME in milliseconds (SPACE taps the tempo), RPT the repeats, MIX how loud they are, TONE how dark the repeats get. TAPS: 1 to 4 taps from one delay line, at fractions of the time, each quieter than the next (a multi-head echo).\n"
"# TAPE ECHO\nA tape machine, modelled from its physics: every echo is recorded onto tape (with the machine's bias), played back and fed round again, so each repeat darkens (TONE is how close the head is to the tape) and compresses (DRIVE is how hard the tape is pushed: up to 0.2 is the nominal level, above it the tape saturates). TIME, RPT, WOW (the speed drift), MIX. It uses about 4 % of a core at 48 kHz.\n"
"# REVERB\nTYPE: Spring, Hall, Plate, Room. HALL and ROOM are feedback delay networks designed so that DECAY is the exact time to fall 60 dB at low frequencies and TONE sets how much faster the highs die away (a darker or brighter room). PLATE is Dattorro's tank. SPRING is not yet a real spring. PRE: the gap before it starts, MIX.\n"
"# REVERSE\nEvery phrase comes back backwards. TIME: the slice length. RPT: the echo of the echo. MIX. The reversed sound arrives a slice behind the notes it mirrors, by nature."
},
{ "PITCH PEDALS",
"# PITCH\nSHIFT the pitch by up to an octave; MIX; WINDOW is the length of the grains it works in (shorter = faster, rougher).\n"
"# HARMONY\nA second voice at a chosen STEP (an interval) mixed in, with PAN. For single notes.\n"
"# DROP\nTunes the WHOLE CHORD down or up (SEMI: -12 to +12), keeping every note exact. TIGHT keeps the pick attack sharp. It needs about 43 ms (one analysis frame): for single notes the WHAMMY is quicker. Polyphonic pitch shifting is a patented field: check before selling.\n"
"# RING MOD\nMultiplies the guitar by a tone (FREQ): bell-like, metallic, inharmonic. MIX.\n"
"# SHIMMER\nA reverb whose tail is fed back an octave up (OCT UP is how much). DECAY, MIX, TONE, SHIFT (the interval)."
},
{ "MATH PEDALS",
"# SINH(z)\nThe guitar becomes a spinning number z, passed through a mathematical series: new notes appear ABOVE what you play, chords stay clean underneath.\n"
"* MODE x: the plain signal. z: the complex signal (new notes mostly above; no difference tones).\n"
"* SERIES: sinh z (odd harmonics, the clean one), cosh z (even harmonics), e^z (all of them). A: how big z is. HARM: how many terms are kept. TAME: squeezes the size so chords do not burp. MIX, LEVEL.\n"
"# FOLD\nA wavefolder: over the threshold the wave folds back instead of clipping. FOLD (drive), SYMM (even harmonics), STAGES (1 to 4), SHAPE (Sine or Triangle), MIX, LEVEL. Soft playing is nearly clean; hard playing blooms into bright, ringing overtones.\n"
"# HARMONIC\nA harmonic EQ made of Chebyshev polynomials: H2, H3, H4, H5 are the exact sizes of the 2nd to 5th harmonics relative to the note, at any playing level. 2nd = warmth, 3rd = hollow, 5th = nasal.\n"
"# f(x)\nA formula you choose: e^u, cos(cos u + A u^2), u e^-u^2, tanh(u) cos(B u), atan(u). DRIVE scales the input; A and B are the formula's parameters; MIX.\n"
"# Z-PLANE\nMAP: z^p (P=2 is a clean octave up, P=0.5 a sub-octave, 1.5 a fifth above), sin z (odd, hollow harmonics), Moebius (a geometric series: R is the pole, near 1 it screams). A: the size of z. MIX. Chords: z^p follows the louder note."
},
{ "CHAOS AND TEXTURE",
"# LORENZ\nA modulation that never repeats: a chaotic system is calculated live. TARGET: Filter, Pitch, Volume or Pan. SPEED, CHAOS (low = settles calm, high = wide and nervous), DEPTH.\n"
"# GLITCH\nStutters, backwards bits, or a tape machine dying. MODE: Stutter, Reverse, Tape stop. SIZE: slice length (ms). CHANCE: how often a slice is glitched. MIX.\n"
"# GRAIN\nTurns playing into a cloud of small grains. SIZE: grain length. DENS: grains a second. SPREAD: random pitch (up to a octave either way), place and pan. FREEZE: stops recording; the cloud keeps playing the moment you froze. MIX.\n"
"# SPECTRA\nFREEZE holds one moment of a chord as an endless still pad. SMEAR runs the sound together into glass; BLUR adds wind. MIX. The pad is added to your playing and arrives about 43 ms late.\n"
"# STRING\nThe guitar excites a virtual instrument. MODE: String (a sitar-like drone), Bar (a metal bar), Bell. PITCH is a MIDI note (52 = E3). DECAY: seconds to fall 60 dB. MATRL: bright to dark. MIX.\n"
"# CORRUPT\nDigital failure: random bit flips in 16-bit numbers. BITS: the word length. CHANCE: how often. WHICH: which bit (low = crackle, high = violent jumps). MIX.\n"
"# SWELL\nTakes the pick attack off and fades every note in. SENS: how easily a note is found. RISE ms: the swell time. CURVE: linear to ear-like. It delays the sound by 5 ms."
},
{ "SAMPLE RATE AND TROUBLE",
"# Sample rate\nThe amp follows the output rate. If you change the rate in your interface's panel, change the guitar input and the output to the same rate; until all three match the sound is converted (a little noisy) and then it is clean again. The effects are rebuilt at the new rate with the same settings.\n"
"# The DSP meter\nIn the Studio's small screen, DSP is the audio thread's load. The amp itself costs about 2 %, the cabinet about 0.15 to 0.4 %, a typical pedal 0.03 to 0.4 %. If it jumps by itself, look for pedals switched on in the chain.\n"
"# Nothing is heard\n* AMP ON off? VOLUME of the cabinet panel at 0? TUNER set to MUTE? A pedal's MIX at 0? FREEZE locks knobs but never blocks sound.\n"
"# Sounds too thin, fizzy or harsh\n* Raise the cabinet (CABINET on). Lower TREBLE and PRESENCE. Try a ribbon mic or a larger DISTANCE.\n"
"# Where things are kept\n* The last-used settings: amp_lepp_config.json next to lepp.dll. Presets: %APPDATA%\\LEPP\\amp_presets. Tests never write there.\n"
"# Everything is checked\nEvery knob at its ends, every switch and every pedal, live and at load, is tested automatically; each new pedal's maths is checked against its own formula."
},
};

#include "FxUiGuidePedals.inl"

bool gGuideOpen = std::getenv("LEPP_FXUI_GUIDE") != nullptr;   // tests can open it
int  gGuideSection = std::getenv("LEPP_FXUI_GUIDE") ? std::atoi(std::getenv("LEPP_FXUI_GUIDE")) : 0;
float gGuideScroll = 0.f;

// word-wrapped text of one section; returns the height drawn. A line is drawn only when inside [top, bottom].
float drawGuideBody(const char* body, float x, float y0, float w, float top, float bottom, float scroll, bool draw) {
    float y = y0 - scroll; const float size = 15.f, line = 21.f;
    const char* p = body;
    while (*p) {
        const char* e = std::strchr(p, '\n'); std::string para = e ? std::string(p, e) : std::string(p); p = e ? e + 1 : p + para.size();
        bool heading = false, bullet = false; float ind = 0;
        if (para.rfind("# ", 0) == 0) { heading = true; para = para.substr(2); y += 8.f; }
        else if (para.rfind("* ", 0) == 0) { bullet = true; para = para.substr(2); ind = 18.f; }
        const float sz = heading ? 17.f : size; const Color col = heading ? rgb(120, 200, 255) : rgb(222, 224, 230);
        std::string cur; size_t pos = 0; bool first = true;
        auto flush = [&] {
            if (draw && y >= top && y + line <= bottom) {
                if (bullet && first) text("-", x + 4.f, y, sz, rgb(120, 200, 255), -1);
                text(cur.c_str(), x + ind, y, sz, col, -1);
            }
            y += line; cur.clear(); first = false; };
        while (pos < para.size()) {
            size_t sp = para.find(' ', pos); std::string word = para.substr(pos, sp == std::string::npos ? std::string::npos : sp - pos); pos = sp == std::string::npos ? para.size() : sp + 1;
            const std::string trial = cur.empty() ? word : cur + " " + word;
            if (!cur.empty() && MeasureTextEx(gFont, trial.c_str(), sz, sz * 0.06f).x > w - ind) { flush(); cur = word; } else cur = trial;
        }
        if (!cur.empty()) flush();
        y += heading ? 2.f : 7.f;
    }
    return y - (y0 - scroll);
}


static bool isPedalPage(int i) { return std::strcmp(kGuide[i].title, "EVERY PEDAL, ONE BY ONE") == 0; }
// word-wrapped text with a colour; returns the height used. Drawn only where it is inside [top, bottom].
static float wrapText(const std::string& str, float x, float y, float w, float sz, Color col, float top, float bottom, bool draw) {
    float y0 = y; std::string cur; size_t pos = 0; const float line = sz + 6.f;
    auto flushLine = [&] { if (draw && y >= top && y + line <= bottom) text(cur.c_str(), x, y, sz, col, -1); y += line; cur.clear(); };
    while (pos < str.size()) {
        size_t sp = str.find(' ', pos); std::string word = str.substr(pos, sp == std::string::npos ? std::string::npos : sp - pos); pos = sp == std::string::npos ? str.size() : sp + 1;
        const std::string trial = cur.empty() ? word : cur + " " + word;
        if (!cur.empty() && MeasureTextEx(gFont, trial.c_str(), sz, sz * 0.06f).x > w) { flushLine(); cur = word; } else cur = trial;
    }
    if (!cur.empty()) flushLine();
    return y - y0;
}
// The pedals page: one row each, closed; a click opens it. Returns the whole height (call once with draw = false to measure).
static float drawPedalPages(float x, float y0, float w, float top, float bottom, float scroll, bool draw) {
    float y = y0 - scroll; const int n = (int)(sizeof kPedals / sizeof kPedals[0]);
    if (draw) text("Every pedal, closed to one line. Click a pedal to open it: what it does, how it works, the theory behind it, how it was checked, and every knob.", x, y, 14, rgb(160, 162, 170), -1);
    y += 26.f;
    if (draw) {
        if (pillButton(Rectangle{ x, y, 130, 28 }, "OPEN ALL", false, rgb(120, 200, 255))) for (int i = 0; i < n; ++i) gPedalOpen[i] = true;
        if (pillButton(Rectangle{ x + 140, y, 130, 28 }, "CLOSE ALL", false, rgb(120, 200, 255))) for (int i = 0; i < n; ++i) gPedalOpen[i] = false;
    }
    y += 40.f;
    for (int i = 0; i < n; ++i) {
        const PedalInfo& pi = kPedals[i]; const auto ps = guidePedalParams(pi.key);
        int knobs = 0; for (int k : ps) if (g->params[k].kind != (uint8_t)fxui::Kind::Toggle) ++knobs;
        const Rectangle row{ x, y, w, 34 };
        if (draw && row.y >= top && row.y + row.height <= bottom) {
            const bool hot = CheckCollisionPointRec(gMouse, row) && gMouse.y > top && gMouse.y < bottom;
            DrawRectangleRounded(row, 0.2f, 6, gPedalOpen[i] ? rgb(44, 48, 58) : (hot ? rgb(36, 39, 46) : rgb(28, 30, 36)));
            DrawRectangleRoundedLinesEx(row, 0.2f, 6, 1.f, gPedalOpen[i] ? rgb(120, 200, 255) : rgb(60, 63, 72));
            text(gPedalOpen[i] ? "-" : "+", row.x + 16, row.y + 7, 20, rgb(120, 200, 255));
            text(pi.title, row.x + 38, row.y + 8, 17, rgb(235, 236, 240), -1);
            char kb[48]; std::snprintf(kb, sizeof kb, "%d knob%s + footswitch", knobs, knobs == 1 ? "" : "s"); text(kb, row.x + row.width - 14, row.y + 9, 14, rgb(255, 210, 110), 1);
            if (hot && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) gPedalOpen[i] = !gPedalOpen[i];
        }
        y += 40.f;
        if (!gPedalOpen[i]) continue;
        const float tx = x + 20, tw = w - 40;
        struct Blk { const char* head; const char* txt; Color c; } blks[] = { { "WHAT IT DOES", pi.what, rgb(120, 200, 255) }, { "HOW IT WORKS", pi.how, rgb(120, 200, 255) }, { "THEORY", pi.theory, rgb(120, 200, 255) }, { "HOW IT WAS CHECKED", pi.audit, rgb(140, 220, 160) } };
        for (const auto& b : blks) {
            if (draw && y >= top && y + 20 <= bottom) text(b.head, tx, y, 13, b.c, -1);
            y += 20.f; y += wrapText(b.txt, tx + 8, y, tw - 8, 15, rgb(222, 224, 230), top, bottom, draw) + 6.f;
        }
        if (draw && y >= top && y + 20 <= bottom) text("CONTROLS", tx, y, 13, rgb(255, 210, 110), -1);
        y += 22.f;
        for (int k : ps) {
            const fxui::Param& p = g->params[k];
            if (draw && y >= top && y + 20 <= bottom) {
                text(p.label, tx + 8, y, 15, rgb(255, 236, 190), -1);
                text(rangeText(p).c_str(), tx + 190, y, 14, rgb(170, 175, 186), -1);
            }
            y += 22.f;
            const char* d = p.kind == (uint8_t)fxui::Kind::Toggle ? "The footswitch: the round chrome button under the pedal. A red lamp means on." : knobDesc(p.name);
            if (*d) y += wrapText(d, tx + 24, y, tw - 24, 14, rgb(200, 203, 212), top, bottom, draw);
            y += 6.f;
        }
        y += 10.f;
    }
    return y - (y0 - scroll);
}

void drawGuide(float W, float Hh) {
    static bool once = [] { if (const char* o = std::getenv("LEPP_FXUI_GUIDE_OPEN")) { const int k = std::atoi(o); if (k >= 0 && k < 64) gPedalOpen[k] = true; } return true; }(); (void)once;   // tests open one pedal
    const Rectangle btn{ W - 330 - 128 - 128, 4, 120, 26 };
    const bool was = gNoInput; gNoInput = false;
    if (pillButton(btn, gGuideOpen ? "CLOSE GUIDE" : "GUIDE", gGuideOpen, rgb(255, 210, 110))) { gGuideOpen = !gGuideOpen; gGuideScroll = 0.f; }
    gNoInput = was;
    if (!gGuideOpen) return;
    const Rectangle p{ 70, 40, W - 140, Hh - 80 };
    DrawRectangle(0, 0, (int)W, (int)Hh, rgb(0, 0, 0, 150));
    DrawRectangleRounded(Rectangle{ p.x + 5, p.y + 7, p.width, p.height }, 0.02f, 8, rgb(0, 0, 0, 170));
    DrawRectangleRounded(p, 0.02f, 8, rgb(24, 25, 29));
    DrawRectangleRoundedLinesEx(p, 0.02f, 8, 2.f, rgb(255, 210, 110));
    text("LEPP-AMP GUIDE", p.x + 24, p.y + 16, 24, rgb(255, 210, 110), -1);
    text("What everything does, what needs what, and what to check when something is silent.", p.x + 24, p.y + 48, 14, rgb(160, 162, 170), -1);
    const bool wasNo = gNoInput; gNoInput = false;
    if (pillButton(Rectangle{ p.x + p.width - 130, p.y + 14, 108, 30 }, "CLOSE", false, rgb(230, 90, 80))) gGuideOpen = false;
    const float listW = 270.f, top = p.y + 84, bottom = p.y + p.height - 20;
    const int n = (int)(sizeof kGuide / sizeof kGuide[0]);
    for (int i = 0; i < n; ++i) {
        const Rectangle r{ p.x + 18, top + i * 38.f, listW, 34 };
        const bool on = i == gGuideSection;
        if (pillButton(r, kGuide[i].title, on, rgb(255, 210, 110)) && !on) { gGuideSection = i; gGuideScroll = 0.f; }
    }
    const Rectangle body{ p.x + listW + 44, top, p.width - listW - 70, bottom - top };
    DrawRectangleRounded(body, 0.015f, 6, rgb(16, 17, 20));
    const bool pedalPage = isPedalPage(gGuideSection);
    const float h = pedalPage ? drawPedalPages(body.x + 18, body.y + 12, body.width - 44, body.y, body.y + body.height, 0.f, false) : drawGuideBody(kGuide[gGuideSection].body, body.x + 18, body.y + 12, body.width - 44, body.y, body.y + body.height, 0.f, false);
    const float maxScroll = std::max(0.f, h + 24 - body.height);
    if (CheckCollisionPointRec(gMouse, body)) gGuideScroll -= GetMouseWheelMove() * 60.f;
    if (IsKeyDown(KEY_DOWN)) gGuideScroll += 8.f; if (IsKeyDown(KEY_UP)) gGuideScroll -= 8.f;
    gGuideScroll = std::clamp(gGuideScroll, 0.f, maxScroll);
    if (pedalPage) drawPedalPages(body.x + 18, body.y + 12, body.width - 44, body.y + 4, body.y + body.height - 4, gGuideScroll, true);
    else drawGuideBody(kGuide[gGuideSection].body, body.x + 18, body.y + 12, body.width - 44, body.y + 4, body.y + body.height - 4, gGuideScroll, true);
    if (maxScroll > 0) {   // a scroll bar
        const float th = std::max(40.f, body.height * body.height / (h + 24)), ty = body.y + (body.height - th) * (gGuideScroll / maxScroll);
        DrawRectangleRounded(Rectangle{ body.x + body.width - 12, ty, 6, th }, 0.5f, 4, rgb(120, 200, 255, 160));
    }
    gNoInput = wasNo;
}
