# content_pedals3.py -- the third layer of the pedal pages (2026-12-11): practical "how to use it" notes for the knobs whose one-line
# description was thin, and "Starting points" for the pedals that had none. Every value below is inside the knob's real range
# (pedals.json, from LeppPedalsBuiltin.cpp); every claim about what a knob does is from the pedal's own code comments.
# Used by build_manual.py: a note here is shown only where content_pedals2.py has none; recipes only where it has none.

Y = {}

def y(name, more=None, rec=None):
    Y[name] = dict(more=more or {}, rec=rec or [])

y("OVERDRIVE", more={
  "DRIVE": "How hard the clipping stage is pushed. Low settings keep the note clear and only round the peaks; past the middle it sustains. In front of a crunchy amp, keep DRIVE low and BOOST high: the pedal then tightens and pushes the amp instead of distorting by itself."})

y("FUZZ", more={
  "LEVEL": "The output volume. Fuzz is far louder than a clean guitar at the same pick strength, so match it by ear: switch the pedal on and off and set LEVEL so the jump is what you want.",
  "CLIP": "How hard the Classic type's two clipping stages are driven (1 soft, 8 square). It has the most effect on the Classic type; Sustain and Germanium follow their own circuits."})

y("OCTAVE", more={
  "-1": "The octave below (a flip-flop divider, as in analog octavers). Play single notes above the 5th fret for clean tracking; chords make it stutter, as the real circuits do.",
  "-2": "Two octaves below: a deep sub. Use it quietly under -1; on its own it sounds like a synth bass.",
  "+1": "The octave above, made by rectifying the signal (the Octavia trick). It is strongest on the neck pickup, above the 12th fret, with the tone rolled back.",
  "DRY": "Your own note. Turn it down for a pure octave voice, up to keep the guitar in front."})

y("MOD", more={
  "TYPE": "Tremolo, Chorus, Flanger, Phaser or Vibrato. Every other knob means something in every type (see How it works below), so a setting you like can be tried on the next type too.",
  "RATE": "The LFO speed in Hz. Slow (0.3-1 Hz) for chorus and phaser washes, 4-7 Hz for classic tremolo, fast for vibrato or a rotary-like flutter."})

y("DELAY", more={
  "TIME": "The time between repeats, 10 ms (slapback doubling) to 2 s (ambient). For a dotted-eighth rhythm, 0.75 x the beat (at 120 BPM: 375 ms).",
  "MIX": "How loud the repeats are against your playing. 0.2-0.3 sits behind a lead; 0.5 is equal level.",
  "TONE": "A low-pass on the repeats (Hz). Lower = darker, older-sounding repeats that stay out of the way of the next note.",
  "TAPS": "How many reading heads, 1 to 4, spread over TIME: more taps make a rhythmic multi-head pattern instead of one echo."})

y("REVERB", more={
  "TYPE": "Spring (the amp tank's drip and boing), Hall (big, smooth), Plate (bright, dense, the studio classic), Room (short and natural).",
  "DECAY": "The tail's length in seconds. Room 0.5-1, spring 1.5-2.5, hall and plate 2-5.",
  "MIX": "Reverb level against the dry sound. On a full band mix, less than you think: 0.15-0.3.",
  "TONE": "Darker to brighter tail. Darken it when the reverb starts to hiss or crowd the cymbals."})

y("GATE", more={"REL": "How fast the gate closes once you stop (ms). Short for tight metal stops; longer so sustained notes die naturally instead of being chopped."},
  rec=[("High-gain chug", "THRESH -50, REL 40, HYST dB 6, ATTACK 0.5"), ("Gentle hiss control", "THRESH -65, REL 200, HYST dB 6, ATTACK 2")])

y("BOOST", more={"dB": "Pure gain, 0 to 20 dB, smoothed so it never clicks. Before the amp it adds drive; after it (or in the loop) it is a solo volume lift."},
  rec=[("Solo lift after the amp", "dB 4-6"), ("Push a crunch amp", "dB 10-14, placed before the amp")])

y("TUNER", rec=[("Silent tuning", "OUTPUT Mute, CAL 0"), ("Tune to a piano at 442 Hz", "CAL about +8 cents")])

y("VOLUME", more={"LEVEL": "The volume, with a real pot's taper: half way is about -12 dB, not -6, so the lower half of the travel is where swells happen."},
  rec=[("Before the amp", "a gain control: less level = cleaner amp"), ("After the amp", "a master volume that keeps the tone")])

y("PITCH", more={"MIX": "1 = only the shifted voice (a whammy), lower values blend the dry note back in for harmonies or detune."})

y("HARMONY", more={
  "MIX": "The level of the added voice against your note.",
  "WINDOW": "The shifter's window in ms: longer is smoother on low notes, shorter reacts faster and suits high, quick lines.",
  "PAN": "Where the added voice sits: -1 left, 0 centre, +1 right. Pan it away from centre for a two-guitar sound."})

y("ENV FILTER", more={
  "SENS": "How much your picking moves the filter. Set it so soft notes barely open it and hard notes open it fully.",
  "RANGE": "How far the filter travels from LOW Hz upward.",
  "PEAK": "The resonance: higher = the vocal, quacky peak; very high whistles.",
  "DECAY": "How fast the filter closes after the attack (ms). Short = quack, long = a slow 'yow'.",
  "LOW Hz": "Where the filter rests when you do not pick: the bottom of the sweep."})

y("VIBE", more={
  "RATE": "The throb speed. 1-3 Hz is the slow Hendrix swirl.",
  "DEPTH": "How far the four stages sweep.",
  "MIX": "0.5 = chorus (the classic Uni-Vibe setting), 1 = vibrato (pitch wobble only).",
  "SHAPE": "The lamp's throb: higher = a more lopsided, pulsing sweep."})

y("ROTARY", more={
  "SPEED": "Slow (chorale) or Fast (tremolo). Switching while you play is the classic move: the horn and the heavier drum speed up at different rates.",
  "DRIVE": "The rotary amp's own grit.",
  "MIX": "Rotary sound against the dry guitar.",
  "RAMP s": "How long the horn takes to change speed; the drum takes five times longer, as a real cabinet's heavy rotor does.",
  "HORN Hz": "The fast horn speed; the slow speed is 12 % of it (the motors are geared together)."})

y("RING MOD", more={"MIX": "The ring-modulated sound against the dry. Below 0.5 it is a metallic edge; at 1 it is pure bells and robots."},
  rec=[("Robot voice", "FREQ 30, MIX 1"), ("Metallic bells", "FREQ 600-1200, MIX 0.7")])

y("CRUSHER", more={
  "BITS": "Bits kept: 16 is clean, 8 is gritty, 4 and under is harsh noise.",
  "DOWN": "Hold every sample this many times: lower sample rate, more aliasing whistle.",
  "MIX": "Crushed against dry. Low mixes add grit without losing the note."},
  rec=[("Lo-fi texture", "BITS 10, DOWN 4, MIX 0.5"), ("Broken console", "BITS 5, DOWN 12, MIX 1")])

y("TAPE ECHO", more={
  "TIME": "40 ms to 1.5 s: the head spacing of a tape machine.",
  "RPT": "Feedback. Up to 0.95: near the top it runs away into tape-saturated oscillation, as a real Echoplex does.",
  "WOW": "The tape's slow pitch wobble.",
  "MIX": "Echo level.",
  "TONE": "A low-pass on the repeats (Hz).",
  "SAT": "How hard the tape is driven: the magnetic saturation that rounds and compresses the repeats."})

y("SHIMMER", more={
  "DECAY": "The tail's length. High values are near-endless.",
  "MIX": "The shimmer reverb against the dry.",
  "TONE": "A low-pass on the tail (Hz)."})

y("ACOUSTIC", more={
  "ROOM": "Two tiny reflections inside the guitar's body.",
  "BODY": "The wooden box's low air resonance (around 105 Hz).",
  "TOP": "The string 'air': the bright top end of a flat-top.",
  "LEVEL": "Output level; the pedal itself keeps your level."},
  rec=[("Strummed rhythm", "SCOOP dB 6, BODY 0.6, TOP 0.6, ROOM 0.3"), ("Fingerpicked", "SCOOP dB 4, BODY 0.4, TOP 0.4, ROOM 0.5")])

y("TALK BOX", more={
  "SPEED": "How fast the mouth moves between shapes (ms).",
  "VOWEL": "The mouth shape at rest: A, E, I, O, U across the travel.",
  "MOUTH": "How sharp the formants are: higher = a clearer vowel.",
  "LEVEL": "Output level."},
  rec=[("Talking lead", "VOWEL 0.2, TALK 0.8, MOUTH 0.7, SPEED 40"), ("Slow 'wow'", "VOWEL 0.6, TALK 0.5, SPEED 150")])

y("SINH-Z", more={
  "A": "The drive: how big z is. Small is nearly clean; big is bright and buzzy.",
  "MIX": "Processed against dry.",
  "LEVEL": "Output; the pedal already matches your input loudness."},
  rec=[("Bright single-note lead", "MODE z, SERIES odd sinh, A 2, HARM 4, TAME 1"), ("Bell-like chords", "MODE z, SERIES even cosh, A 1.5, HARM 3, TAME 1, MIX 0.6")])

y("DOPPLER", more={
  "LEN": "Capture modes: how much you grab, 50 ms to 2 s.",
  "FAR": "Where the trip starts and ends, in metres.",
  "SPEED": "How fast the source moves (m/s). Faster = a bigger pitch swoop.",
  "NEAR": "How close it passes you (m). Closer = louder and a sharper pitch drop as it passes.",
  "MIX": "How much of the trip you hear."},
  rec=[("Passing car", "MODE Follow by, FAR 100, SPEED 30, NEAR 3, MIX 1"), ("A phrase that flies past", "MODE Capture by, LEN 800, SPEED 20, NEAR 2")])

y("FREQ SHIFT", more={
  "MODE": "Up, Down, or Both (up on the left, down on the right: wide and strange).",
  "MIX": "Shifted against dry.",
  "LEVEL": "Output level."})

y("T-ZERO FLANGE", more={
  "RATE": "The sweep speed, 0.05 to 10 Hz. Slow (0.1-0.3) is the classic jet.",
  "DEPTH": "The swing of the delay, 0.1 to 4 ms.",
  "FEEDBACK": "-0.95 to 0.95. Negative sharpens the notches into the metallic jet; positive is softer and more resonant.",
  "WIDTH": "The right side's sweep behind the left: 0 mono, 1 opposite.",
  "SHAPE": "Sine or Triangle sweep.",
  "BLEND": "The copy's level.",
  "LEVEL": "Output level. Note the dry sound is delayed by a few ms (needed for the through-zero trick)."},
  rec=[("Tape jet", "RATE 0.15, DEPTH 2, MANUAL 0, FEEDBACK -0.5, POLARITY Inverted"), ("Subtle widener", "RATE 0.3, DEPTH 0.5, FEEDBACK 0, WIDTH 1, BLEND 0.5")])

y("LADDER", more={
  "CUTOFF": "Where the filter cuts, 0 to 10.",
  "DRIVE": "How hard the transistor ladder is pushed: grit and growl.",
  "MODE": "LP 24 (the classic synth low-pass), LP 12 (gentler), BP (band-pass), HP 24 (high-pass).",
  "MIX": "Filtered against dry.",
  "LEVEL": "Output level."},
  rec=[("Synth bass", "MODE LP 24, CUTOFF 3, RESONANCE 0.6, DRIVE 4"), ("Squelch", "MODE BP, CUTOFF 5, RESONANCE 0.85, DRIVE 2")])

y("ROOM", more={
  "WIDTH m": "The room's width (3 to 40 m).",
  "DEPTH m": "The room's depth (3 to 40 m).",
  "HEIGHT m": "The ceiling (2.5 to 15 m).",
  "MIX": "The room against the dry sound.",
  "LEVEL": "Output level."},
  rec=[("Small studio", "WIDTH m 5, DEPTH m 6, HEIGHT m 3, ABSORB 0.6, MIX 0.3"), ("Church", "WIDTH m 20, DEPTH m 40, HEIGHT m 15, ABSORB 0.1, MIX 0.4")])

y("AUTO-PAN", more={
  "RATE": "The pan speed (Hz).",
  "DEPTH": "How far it swings: 0 still, 1 fully left to right.",
  "SHAPE": "Sine (smooth), Triangle (even), Square (hard jumps).",
  "LEVEL": "Output level; the pan law keeps the loudness steady."},
  rec=[("Slow drift", "RATE 0.2, DEPTH 0.6, SHAPE Sine"), ("Ping-pong", "RATE 4, DEPTH 1, SHAPE Square")])

y("LOOPER", more={
  "MODE": "Stop (rewinds), Rec (records; leaving Rec sets the loop length), Play, Dub (plays and records on top). Up to 12 s, mono.",
  "LEVEL": "The loop's level against your live playing."},
  rec=[("Build a loop", "Rec, play the part, switch to Play on the downbeat; Dub to add layers, FEEDBACK 0.9 to let old layers fade")])

y("BBD DELAY", more={
  "TIME ms": "5 to 410 ms; the CHIP sets which part of that range sounds natural. Longer = darker (the clock slows).",
  "REPEATS": "Feedback. High values saturate softly as an analog loop does.",
  "MIX": "Echo level.",
  "TONE": "A low-pass in the loop (Hz).",
  "MOD": "The clock's slow wobble: the chorus-like shimmer of a real analog delay.",
  "LEVEL": "Output level."})

y("OPTO COMP", more={
  "PEAK RED.": "How much it compresses (the threshold, -4 dB per step).",
  "GAIN": "Make-up gain, 1.5 dB per step.",
  "MODE": "Compress (ratio 3) or Limit (ratio 10).",
  "MIX": "Parallel compression: below 1 the uncompressed attack comes back."},
  rec=[("Smooth clean leveling", "PEAK RED. 5, GAIN 4, MODE Compress, MIX 1"), ("Parallel punch", "PEAK RED. 8, GAIN 6, MODE Limit, MIX 0.5")])

y("PHASE", more={
  "SPEED": "The sweep speed (Hz). 0.3-0.8 is the classic slow swirl.",
  "DEPTH": "How much of the sweep is used, from the bright end."})

y("CHORUS", more={
  "RATE": "LFO speed. 0.3-1 Hz for lush chorus.",
  "DEPTH": "How far the delay swings (it never reaches zero).",
  "DELAY": "The centre delay, 5 to 30 ms. Short is chorus-like, longer becomes doubling.",
  "VOICES": "1 to 4 copies, their sweeps evenly spaced.",
  "WIDTH": "0 mono, 1 the two sides in opposite motion (the Dimension D / Juno width).",
  "SHAPE": "Sine, or Triangle (an even pitch change, as BBD hardware sweeps).",
  "TONE": "A low-pass on the copies; at the top it is open.",
  "MIX": "Copies against the dry sound."})

y("DIST", more={
  "GAIN": "How hard the op-amp stage drives the diodes (22 dB at 0 to 41 dB at 10).",
  "MID": "A mid boost or cut after the clipper (dB). Scoop for rhythm, boost for leads.",
  "MID Hz": "Where the MID band sits.",
  "HI CUT": "Takes the fizz off the top (Hz).",
  "LEVEL": "Output level."})

y("FOLD", more={
  "STAGES": "Fold the folded signal again, 1 to 4 times.",
  "SHAPE": "Sine fold (blooming, Bessel-shaped odd harmonics) or Triangle fold (a sharper Serge-style reflect).",
  "MIX": "Folded against dry.",
  "LEVEL": "Output; the pedal matches your loudness first."},
  rec=[("Blooming lead", "FOLD 3, STAGES 1, SHAPE Sine, MIX 1"), ("West-coast synth", "FOLD 8, STAGES 2, SYMM 0.3, SHAPE Triangle")])

y("HARMONIC", more={
  "H2": "The 2nd harmonic (an octave up): warm, tube-like.",
  "H3": "The 3rd (an octave and a fifth): hollow, reedy.",
  "H4": "The 4th (two octaves): bright.",
  "H5": "The 5th: nasal, buzzy.",
  "LEVEL": "Output level."},
  rec=[("Tube warmth", "H2 0.3, H3 0.1"), ("Hollow reed", "H3 0.5, H5 0.2")])

y("Z-PLANE", more={
  "MAP": "z^p (pitch maths: 2 = an octave up, 1.5 = a fifth), sin z (odd harmonics, vocal), Moebius (a geometric series of harmonics; near R 1 it screams).",
  "P": "The power for z^p.",
  "R": "The ratio for Moebius.",
  "A": "The size of z for sin z.",
  "MIX": "Processed against dry."},
  rec=[("Clean octave up", "MAP z^p, P 2, MIX 0.5"), ("Screaming lead", "MAP Moebius, R 0.8, MIX 0.8")])

y("LORENZ", more={
  "TARGET": "What the chaos moves: Filter (a resonant low-pass 200 Hz-4 kHz), Pitch, Volume or Pan.",
  "SPEED": "How fast the system runs; 1 is the textbook speed.",
  "CHAOS": "rho 14 calm, 24.7 chaos begins, 50 wild.",
  "DEPTH": "How far it moves the target."},
  rec=[("Wandering filter", "TARGET Filter, SPEED 0.5, CHAOS 0.5, DEPTH 0.6"), ("Unstable tape", "TARGET Pitch, SPEED 0.3, CHAOS 0.4, DEPTH 0.15")])

y("GLITCH", more={
  "MODE": "Stutter (the last quarter-slice repeated), Reverse, Tape stop.",
  "SIZE": "Slice length in ms.",
  "CHANCE": "How often a slice is replaced. The pattern is the same every run.",
  "MIX": "Glitched against dry."},
  rec=[("Stutter fills", "MODE Stutter, SIZE 120, CHANCE 0.3"), ("Dying tape", "MODE Tape stop, SIZE 400, CHANCE 0.2")])

y("GRAIN", more={
  "SIZE": "Grain length in ms: short is buzzy, long is smooth.",
  "DENS": "Grains started per second.",
  "SPREAD": "How far back in time, and how far in pitch (up to 12 semitones), the grains are scattered.",
  "MIX": "The cloud against dry."},
  rec=[("Pad cloud", "SIZE 120, DENS 25, SPREAD 0.3, MIX 0.5"), ("Frozen chord", "play a chord, then FREEZE Freeze, MIX 0.7")])

y("SPECTRA", more={
  "FREEZE": "Hold the spectrum: a frozen chord becomes an endless, still pad.",
  "SMEAR": "Averages the sound over time: glassy and smooth.",
  "BLUR": "Random phases: the pad turns into wind.",
  "MIX": "The pad's level, added to what you play."},
  rec=[("Endless pad", "strum, FREEZE Freeze, SMEAR 0.3, BLUR 0.1, MIX 0.5"), ("Wind", "FREEZE Freeze, BLUR 0.8, MIX 0.4")])

y("STRING", more={
  "MODE": "String (plucked string), Bar (a marimba-like bar), Bell (a church bell's partials).",
  "PITCH": "The resonator's note (MIDI: 40 = E2, 52 = E3, 64 = E4). Set it to the song's key note.",
  "DECAY": "Ring time in seconds.",
  "MIX": "The resonator against dry."},
  rec=[("Sympathetic drone", "MODE String, PITCH = the song's key note, DECAY 4, MIX 0.3"), ("Bell halo", "MODE Bell, DECAY 3, MATRL 0.2, MIX 0.4")])

y("CORRUPT", more={
  "BITS": "Bits kept before flipping (4 to 16).",
  "MIX": "Corrupted against dry."},
  rec=[("Digital crackle", "BITS 12, CHANCE 0.2, WHICH 0.4"), ("Broken file", "BITS 8, CHANCE 0.6, WHICH 0.9")])

y("HARM-TREM", more={
  "RATE": "The throb speed (Hz).",
  "DEPTH": "How far the lows and highs swing against each other; 0 is the plain guitar.",
  "XOVER": "Where the lows and highs are split (Hz).",
  "SHAPE": "Sine (soft swirl) to choppy (lamp-like)."},
  rec=[("Brownface", "RATE 4.5, DEPTH 0.6, XOVER 700, SHAPE 0"), ("Slow swirl", "RATE 1.5, DEPTH 0.8, XOVER 500")])

y("SWELL", more={
  "SENS": "How easily a new note is detected: higher catches softer picks.",
  "RISE": "The fade-in time (ms). 300-600 is a violin swell."})

y("REVERSE", more={
  "TIME": "The slice length (ms): how long a phrase is before it comes back backwards.",
  "RPT": "Feedback (the echo of an echo plays forwards again).",
  "MIX": "The reversed sound's level."},
  rec=[("Backwards solo", "TIME 500, RPT 0.3, MIX 0.5"), ("Swelling pads", "TIME 900, RPT 0.5, MIX 0.4")])

y("DROP", more={
  "SEMI": "The shift in semitones: -2 is drop-D-ish from standard, -12 an octave down. Chords stay chords.",
  "MIX": "1 = only the shifted sound (a virtual retune).",
  "TIGHT": "Resets the phases on pick attacks so transients stay sharp. About 43 ms latency: fine for rhythm."})

y("UNDERTONE", more={"LEVEL": "The undertones' level, 0 to 2."},
  rec=[("Octave sub", "ADD Octave, LEVEL 0.7, ENVELOPE 0, TONE 1500"), ("Organ-like bloom", "ADD + 1/4, LEVEL 0.6, ENVELOPE 0.5, TONE 800")])

y("BELLS", more={
  "RING": "The octave-ringer level: every note an octave up with clangy sum tones.",
  "BELL": "Struck bells at your note's pitch, on each pick.",
  "TYPE": "Handbell, Church bell, or Celesta.",
  "DECAY s": "How long the bells ring.",
  "BRIGHT": "Darker to brighter bells."},
  rec=[("Christmas chime", "RING 0.3, BELL 0.6, TYPE Handbell, DECAY s 2.5"), ("Cathedral", "RING 0.1, BELL 0.8, TYPE Church, DECAY s 6")])

y("SLEIGH", more={
  "SHAKE": "How hard the bells are shaken.",
  "BPM": "The trot tempo (in Trot and Both modes).",
  "BELLS": "The bells' tone, darker to brighter.",
  "LEVEL": "Level."},
  rec=[("Follows your picking", "MODE Picking, SHAKE 0.6"), ("Sleigh ride", "MODE Trot, BPM = the song's tempo, SHAKE 0.6")])

y("CROONER", more={
  "MODE": "Parallel: the same bright intervals on every note (never dark). In key: the intervals of KEY's major scale (truer, sometimes darker).",
  "KEY": "The song's key for In key mode, or Any.",
  "MIX": "The added voices' level.",
  "WARMTH": "Darkens the voices."},
  rec=[("Christmas-record sheen", "COLOR 6+9, MODE Parallel, MIX 0.4, WARMTH 0.3"), ("In key", "COLOR Triads, MODE In key, KEY = the song's key, MIX 0.4")])

y("SNOWFALL", more={
  "STEP ms": "Time per step of the walking line.",
  "MIX": "The walking voice's level.",
  "LINE": "Down (root, maj7, b7, 6: the line cliche) or Up (5, #5, 6, #5)."},
  rec=[("Line cliche", "LINE 1 7 b7 6, VOICE Down, STEP ms 600, MIX 0.5")])

y("FROST", more={
  "DECAY": "Tail length.",
  "SPARKLE": "How many sparkles (2 to 16 grains a second, two octaves up).",
  "CHILL": "How bright the ice is.",
  "MIX": "Reverb level.",
  "SPARK VOL": "The sparkles' own level."},
  rec=[("Icy pad", "DECAY 0.85, SPARKLE 0.5, CHILL 0.6, MIX 0.45")])

y("ENGINE", more={
  "CYL": "Cylinders: 4 buzzy, 6 smooth, 8 the V8 burble, 12 the exotic howl.",
  "IDLE": "How rough the idle is.",
  "TRACK": "How closely the revs follow your pitch (higher notes = higher revs).",
  "THROTTLE": "The load: more throttle is louder and harder.",
  "EXHAUST": "The exhaust's resonance.",
  "INTAKE": "Intake roar.",
  "BACKFIRE": "Pops when the revs drop.",
  "CHOP": "A lumpy race-cam idle.",
  "MIX": "Engine against your guitar."},
  rec=[("Muscle car", "CYL 8, IDLE 0.5, CHOP 0.5, EXHAUST 0.8, BACKFIRE 0.5"), ("Turbo four", "CYL 4, TURBO 0.7, BOV FLUTTER, EXHAUST 0.5")])

y("RPM", more={
  "VOLUME": "The volume it hands the linked pedals.",
  "TOP": "The speed multiplier at full revs (x1 to x4).",
  "ENGINE": "Link the ENGINE pedal (its revs follow RPM instead of your guitar).",
  "DRUMS": "Link DRUMS: their tempo follows the revs.",
  "RAIN": "Link the rain: more drops and more frequent thunder at high revs.",
  "THROTTLE": "The gas. Hold it (or a foot switch on the sound card's Line In) and the revs climb; let go and they fall back to idle."},
  rec=[("Accelerating groove", "DRUMS ON, TOP 2, hold THROTTLE on the build-up")])

y("TRÄNEN REGEN", more={
  "DENSITY": "How many drops: from a few to ten times real rain, with everyday rain in the middle.",
  "SPEED": "How fast the drops fall (0.5 to 1.3 x their natural speed).",
  "WIND": "Gusts that move the rain around you.",
  "WIDTH": "How wide the rain is in stereo."})

# DRUMS: its knobs are many and repeat per drum; their notes are written by the builder from these
DRUM_NOTES = {
  "BPM": "The tempo (20 to 300).", "GRID": "Steps per bar (1 to 16).", "LEVEL": "The kit's level.",
  "ACCENTS": "How many of the metronome's clicks are accented.", "ACCENT PAT": "Which steps are accented (a pattern number).",
  "CLICK LVL": "The metronome's level.", "STEPS/BEAT": "A step is a beat, an 8th, a triplet or a 16th (1 to 4).",
  "REVS": "With the engine kit: the tempo rides like an engine, taking off and falling back.",
  "ROOM": "Room sound around the kit.", "PUNCH": "Transient punch.",
  "BARS": "The written song's length in bars; 0 loops the HITS/PATTERN groove.", "EXHAUST": "Which drum pops as an exhaust when the revs fall (engine kit).",
  "DECAY": "This drum's ring length.", "TONE": "This drum: darker or brighter.", "SNAP": "This drum's attack click (and the snare wires' snap).",
}
DRUM_REC = [("Practice metronome", "click on, BPM = your tempo, GRID 4, STEPS/BEAT 1, kit LEVEL down"),
            ("Straight 16ths", "BPM 120, GRID 16, STEPS/BEAT 4, ROOM 0.3, then shape each drum with DECAY, TONE and SNAP")]
