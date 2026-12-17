# -*- coding: utf-8 -*-
# Additions to content_pedals.P, per pedal:
#   insp    = the classic pedals and gear it takes its idea from (names identify the inspiration only)
#   use     = where it goes on the board and why
#   rec     = starting recipes: (name, settings)
#   more    = the analytic second layer for a knob, by label
X = {}
def x(name, insp="", use="", rec=(), more=None): X[name] = dict(insp=insp, use=use, rec=list(rec), more=more or {})

x("COMP", "Studio VCA compressors and the classic orange and blue compressor pedals of country and funk.",
  "First on the board, before drives: it evens out the picking so the drive reacts the same way to every note. After the amp it acts like a mix-bus compressor.",
  [("Country squash", "THRESH 0.6, RATIO 6, ATK 2, REL 150, MIX 1, AUTO On"), ("Invisible sustain", "THRESH 0.7, RATIO 3, ATK 20, REL 200, MIX 0.5, AUTO On"), ("Funk clean", "THRESH 0.65, RATIO 4, ATK 30 (the pick pops through), REL 60")],
  {"THRESH": "The knob runs from -60 dB (0) to 0 dB (1); 0.77 is about -14 dB. Only the part of the signal above it is turned down.", "RATIO": "Above the threshold, every RATIO dB in gives 1 dB out.", "ATK": "In milliseconds (1 to 50).", "REL": "In milliseconds (10 to 400).", "KNEE dB": "With a soft knee the ratio rises gradually across the knee's width, which sounds more natural on guitar."})
x("WAH", "The Cry Baby and Vox wah pedals, and auto-wahs.",
  "Before the drive for the classic vocal, rock sound. After the drive it is more extreme and synth-like.",
  [("Classic sweep", "MODE LFO, RATE 0.5, DEPTH 0.8, TOP 2000"), ("Funk auto-wah", "MODE Pick, DEPTH 0.7, TOP 1500")],
  {"TOP": "The upper end of the sweep. The real circuit's inductor sets the resonance; TOP moves the range the 'foot' covers."})
x("OVERDRIVE", "The Ibanez Tube Screamer (Mid-hump), the Marshall Bluesbreaker pedal (Blues), Boss DS-1 style hard clipping (Distort), the Dallas Rangemaster treble booster (Treble), the Klon Centaur (Klon) and the ProCo RAT (RAT).",
  "Before the amp. In front of a high-gain amp, use it as a boost (DRIVE low, BOOST high): it tightens the low end and adds mid focus.",
  [("Metal tightener", "TYPE Mid-hump, DRIVE 0, BOOST 8"), ("Blues breakup", "TYPE Blues, DRIVE 5, BOOST 5, amp set just clean"), ("Treble boost", "TYPE Treble, DRIVE 6, into a cranked AC30-type amp")],
  {"TYPE": "Each type is a separate circuit model, not an EQ preset: they clip differently and react differently to your guitar's volume knob."})
x("FUZZ", "The Electro-Harmonix Big Muff (Sustain) and the Dallas Arbiter Fuzz Face (Germanium).",
  "First in the chain, straight after the guitar, especially the germanium type: a real Fuzz Face reacts to the guitar's pickup impedance and cleans up with your volume knob.",
  [("Wall of fuzz", "TYPE Sustain, SUSTAIN 8, TONE 5, LEVEL 1"), ("60s fuzz", "TYPE Germanium, SUSTAIN 10, into a clean amp; roll the guitar volume back to clean up")],
  {"TYPE": "Sustain and Germanium are the real circuits (transistors, resistors, capacitors) solved every sample with the nodal DK method, so they respond to level and dynamics like the originals."})
x("OCTAVE", "The Boss OC-2 octave divider and the Octavia-style octave up.",
  "Before the drive. Play single notes high on the neck for clean tracking.",
  [("Synth bass", "-1 1, -2 0.5, DRY 0.3, SUB TONE 600"), ("Octave fuzz", "+1 0.8, DRY 0.5, followed by the FUZZ pedal")], {})
x("MOD", "The classic Boss and MXR modulation boxes and the tremolo circuits of 60s Fender amps.",
  "After the drive (before it for a more 'swirly drive' effect). Tremolo works best after the amp, as in the amp's own effects loop.",
  [("Tremolo", "TYPE Tremolo, RATE 5, DEPTH 0.6, STAGES 6"), ("80s chorus", "TYPE Chorus, RATE 0.8, DEPTH 0.5, SPRD 0.7"), ("Jet flanger", "TYPE Flanger, RATE 0.2, DEPTH 0.8, FDBK 0.7")], {})
x("DELAY", "Clean digital delays (the Boss DD series) with an analog-style darkening of the repeats.",
  "After the amp (or the drive): repeats of a distorted sound stay clear.",
  [("Slapback", "TIME 100, RPT 0, MIX 0.4"), ("Lead echo", "TIME 400, RPT 0.35, MIX 0.3, TONE 4000")], {})
x("REVERB", "The spring tanks of Fender amps, the EMT 140 plate, and digital halls and rooms.",
  "Last, or just before the cabinet's room. Spring in front of the amp gives the surf sound.",
  [("Surf", "TYPE Spring, DECAY 3, MIX 0.5, placed before the amp"), ("Ambient lead", "TYPE Hall, DECAY 4, PRE 40, MIX 0.3")], {})
x("GATE", "The ISP Decimator and Boss NS-2 noise gates.",
  "Right after the guitar (or after the drive, to clean the drive's hiss). For metal, set it just above the noise you hear with the strings muted.", [], {})
x("BOOST", "Clean boosts like the MXR Micro Amp and the EP Booster.", "Before the amp to push it, after the amp for a solo level boost.", [], {})
x("TUNER", "Strobe and chromatic tuners.", "Anywhere; first is usual.", [], {})
x("VOLUME", "Expression volume pedals.", "Before the amp for volume swells that also clean up the drive; after the amp for pure volume.", [], {})
x("PITCH", "The DigiTech Whammy.", "Before the drive.", [("Dive bomb", "MIX 1; sweep SHIFT from 0 to -12 with a host automation or expression controller"), ("Octave-up lead", "SHIFT 12, MIX 0.5")], {})
x("HARMONY", "Pitch-shifter harmony pedals and early harmonisers.", "Before or after the drive; after is cleaner.", [("Fifths", "STEP 7, MIX 0.5"), ("Twin leads", "STEP 4 (or 3), MIX 0.5, PAN 0.7")], {})
x("ENV FILTER", "The Mu-Tron III and Electro-Harmonix Q-Tron envelope filters.", "Before the drive, after a compressor.", [("Funk", "SENS 6, RANGE 6, PEAK 7, DECAY 100, LOW Hz 200")], {})
x("VIBE", "The Shin-ei Uni-Vibe.", "Before the drive.", [("Slow throb", "RATE 1.5, DEPTH 0.7, MIX 0.5 (chorus)")], {})
x("ROTARY", "The Leslie 122 rotary speaker.", "After the drive, or alone with a little DRIVE.", [("Organ fast", "SPEED 1, RAMP 1.5, DRIVE 0.3, MIX 1")], {})
x("RING MOD", "The Moog MF-102 and Maestro ring modulators.", "Anywhere; after the drive is cleaner and more bell-like.", [], {})
x("CRUSHER", "Bit-crusher and sample-rate-reduction pedals.", "After the drive.", [], {})
x("TAPE ECHO", "The Roland RE-201 Space Echo and Echoplex tape machines.", "After the amp (or as a dirty boost: SAT up, MIX low, in front of the amp).",
  [("Space echo", "TIME 300, RPT 0.5, WOW 0.3, SAT 0.4, TONE 4000"), ("Runaway", "RPT 0.95, then slowly turn TIME")], {})
x("SHIMMER", "The Strymon BigSky / Eventide shimmer reverbs.", "Last.", [("Heaven", "DECAY 0.8, OCT UP 0.6, MIX 0.4, SHIFT 12, TONE 8000")], {})
x("ACOUSTIC", "The Boss AC-2 / AC-3 acoustic simulators.", "First, with the amp clean or the amp off.", [], {})
x("TALK BOX", "The Heil talk box.", "After the drive: the vowels sound clearer on a distorted sound.", [], {})
x("SINH-Z", "An original LEPP pedal: a distortion defined by a mathematical series.", "Before or after the amp; after the amp it gives precisely controlled harmonics on a clean sound.", [], {})
x("DOPPLER", "An original LEPP pedal.", "After the amp.", [], {})
x("FREQ SHIFT", "The Bode frequency shifter (Moog modular).", "After the drive.", [("Barber-pole phase", "SHIFT 0.1 (about 1 Hz), MIX 0.5")], {})
x("T-ZERO FLANGE", "Tape flanging (two tape machines) and through-zero flanger pedals.", "After the drive.", [], {})
x("LADDER", "The Moog transistor ladder filter.", "After the drive for a synth growl.", [], {})
x("ROOM", "Small rooms and studios, built as a geometric model.", "Last.", [], {})
x("AUTO-PAN", "Stereo auto-pan units.", "Last.", [], {})
x("LOOPER", "Loop pedals like the Boss RC series.", "Last, so the loop includes everything.", [], {})
x("BBD DELAY", "The Electro-Harmonix Memory Man and Boss DM-2 analog delays.", "After the drive.", [("Warm analog echo", "CHIP 4096, TIME 350, REPEATS 0.5, MOD 0.4, MIX 0.35")], {})
x("OPTO COMP", "The Teletronix LA-2A leveling amplifier.", "First (for sustain), or last (as a gentle leveler).", [], {})
x("PHASE", "The MXR Phase 90.", "Before the drive for the 70s rock swirl; after it is more pronounced.", [("70s swirl", "SPEED 0.5, DEPTH 0.7, MIX 0.5, before the amp")], {})
x("CHORUS", "The Roland Dimension D, Juno-60 chorus and Boss CE-1.", "After the drive.", [("Wide ensemble", "VOICES 2, WIDTH 1, DEPTH 0.3, RATE 0.5, DELAY 12, MIX 0.5")], {})
x("DIST", "Op-amp and diode distortions: the ProCo RAT and Boss DS-1 clippers, with a Tube Screamer-style tightening stage in front.", "Before a clean or lightly driven amp.", [("Tight metal", "GAIN 7, TIGHT 720, MID +3, MID Hz 800, HI CUT 6000")], {})
x("FOLD", "Serge and Buchla wavefolders from modular synths.", "After the drive, or alone on a clean sound.", [], {})
x("HARMONIC", "Harmonic exciters and the Chebyshev waveshapers of digital synthesis.", "After the amp.", [], {})
x("Z-PLANE", "An original LEPP pedal.", "After the amp.", [], {})
x("LORENZ", "An original LEPP pedal: a chaotic LFO.", "After the amp.", [], {})
x("GLITCH", "Stutter and glitch pedals (Red Panda Tensor, Chase Bliss).", "Last.", [], {})
x("GRAIN", "Granular processors (the Mutable Instruments Clouds style).", "Last.", [], {})
x("SPECTRA", "Spectral freeze pedals (the Electro-Harmonix Freeze).", "After the amp.", [], {})
x("STRING", "Karplus-Strong string synthesis and modal resonators.", "After the amp.", [], {})
x("CORRUPT", "An original LEPP pedal: digital bit errors.", "Last.", [], {})
x("HARM-TREM", "The harmonic tremolo of early-60s brownface Fender amps.", "After the drive.", [], {})
x("SWELL", "The Boss SG-1 Slow Gear.", "First.", [("Violin", "SENS 0.5, RISE 300, CURVE 1, then a long reverb")], {})
x("REVERSE", "Reverse delays (Boss RV / DD-series reverse mode).", "After the amp.", [], {})
x("DROP", "Polyphonic drop-tune pedals (the DigiTech Drop).", "First, before everything.", [("Drop to D from E", "SEMI -2, MIX 1, TIGHT on")], {})
x("UNDERTONE", "An original LEPP pedal.", "Before the amp.", [], {})
x("BELLS", "The Green Ringer octave pedal and holiday bell pedals.", "After the amp.", [], {})
x("SLEIGH", "Sleigh bells (PhISEM physical model).", "Anywhere: it adds its own sound.", [], {})
x("CROONER", "The lush harmonies of 1950s Christmas records.", "After the amp.", [], {})
x("SNOWFALL", "The line cliché of jazz and Christmas standards.", "After the amp.", [], {})
x("FROST", "Shimmer reverbs.", "Last.", [], {})
x("DRUMS", "Drum machines and practice metronomes.", "Anywhere: it plays after the amp and is never distorted.", [], {})
x("ENGINE", "An original LEPP pedal.", "Anywhere.", [], {})
x("RPM", "An original LEPP control pedal.", "Anywhere. It makes no sound by itself.", [], {})
x("TRÄNEN REGEN", "An original LEPP pedal: physically modelled rain and thunder.", "Anywhere: it only adds sound; the guitar passes untouched.", [("Night rain", "SURFACE water, DENSITY 0.4, DISTANCE 0.3, PERIOD 0.2 (distant thunder)")], {})
