# -*- coding: utf-8 -*-
# The manual's words for every pedal: what it is (intro), how it works inside (dsp), and one line per knob (knobs, by label).
# build_manual.py joins this with pedals.json (ranges and options straight from LeppPedalsBuiltin.cpp).
P = {}

P["COMP"] = dict(
 intro="A studio-style feed-forward compressor: it evens out picking, adds sustain, and with MIX it does New-York parallel compression.",
 dsp="The level is measured in decibels and compared with a static curve (threshold, ratio and a soft knee of width KNEE: Giannoulis, Massberg & Reiss, JAES 2012). The gain reduction is smoothed by a branching attack/release detector, so attack and release act independently. AUTO derives the make-up gain from the curve itself, so turning RATIO or THRESH does not change the loudness.",
 knobs={"COMP":"On / off.","THRESH":"The level above which the compressor starts working. Lower = more of your playing is compressed.",
  "RATIO":"How strongly it compresses above the threshold: 2 = gentle, 4 = obvious, 10 and up = limiting.",
  "ATK":"How fast it grabs a note. Slow attack lets the pick click through (punch); fast attack flattens it.",
  "REL":"How fast it lets go. Short = pumping and lively; long = smooth and even.",
  "MIX":"Blend of the compressed and the dry signal: below 1 is parallel compression (keeps the attack, adds sustain).",
  "MAKEUP":"Gain after compression, to bring the level back up.","AUTO":"Automatic make-up gain computed from the curve (On), or manual (Off).",
  "KNEE dB":"Width of the soft knee: 0 = a hard corner, larger = the compression fades in gradually around the threshold."})

P["WAH"] = dict(
 intro="The classic Cry Baby wah, swept by an LFO or by how hard you pick (auto-wah).",
 dsp="The circuit is the Cry Baby's inductor-based resonant band-pass, solved as Holters & Zoelzer (DAFx 2011) model it: the pot position moves the resonance from about 400 Hz to 2 kHz, with the Q the real inductor and transistor stage give. In Pick mode an envelope follower of the picking drives the pot.",
 knobs={"WAH":"On / off.","DEPTH":"How far the pedal sweeps (how far the virtual foot travels).","RATE":"LFO speed (LFO mode) or how fast the envelope follows (Pick mode).",
  "MODE":"LFO: a steady sweep. Pick: harder playing opens the wah (envelope wah).","TOP":"How high the sweep goes: lower for a darker, vocal wah."})

P["OVERDRIVE"] = dict(
 intro="Six classic drive circuits in one pedal: the green mid-hump screamer, the transparent blues breaker, a distortion, a treble booster, the Klon-style transparent overdrive and the RAT. Put it in front of a high-gain amp to tighten the low end.",
 dsp="Each TYPE is its own circuit. The Tube Screamer type is the op-amp gain stage with diodes in its feedback loop (soft clipping), with the 720 Hz high-pass in the gain leg that gives the mid hump and the tight bass. Only the clipper runs at 176.4 kHz (oversampled inside); the rest runs at 88.2 kHz. Clippers use first-order antiderivative anti-aliasing (ADAA). Klon and RAT are their whole schematics solved sample by sample at 176.4 kHz: the Klon with its ganged gain pot, the germanium diode clipper and the clean path summed back in; the RAT with its slow LM308 op-amp (its slew limit is part of the sound) and the silicon diodes to ground.",
 knobs={"TYPE":"Off (the bypass), Mid-hump (Tube Screamer), Blues (Blues Breaker), Distort (hard clip), Treble (treble booster), Klon (transparent overdrive: DRIVE is its GAIN), RAT (DRIVE is its DISTORTION).",
  "BOOST":"Output level into the amp. As a metal boost: BOOST high, DRIVE low.","DRIVE":"How much the pedal itself distorts.",
  "ASYM":"Makes the clipping lopsided: adds even harmonics, a warmer, more tube-like edge (not on Klon or RAT).",
  "TONE STAGE":"Mid-hump only. None: as before. Circuit: the Tube Screamer's own tone stage after the clipper, set by TONE.",
  "TONE":"The tone knob of the Klon (an audio-taper pot, as on the real one: the brightening sits in the top third), the RAT (its FILTER, turned the usual way: up = brighter) and the Tube Screamer tone stage.",
  "KLON DIODES":"Klon only. Germanium: the original's 1N34A pair (soft, early clipping). Silicon: the common 1N914 mod (clips later: louder and harder at high DRIVE)."})

P["FUZZ"] = dict(
 intro="Three fuzzes: a modern two-stage fuzz, the sustaining Big Muff, and the germanium Fuzz Face.",
 dsp="Classic is two tanh stages with ADAA. Sustain and Germanium are the actual schematics (Big Muff: four transistor stages and the tone network; Fuzz Face: two germanium transistors with positive-ground supply) solved sample-by-sample with the nodal DK method: the linear parts are eliminated once into small matrices, and each sample solves only for the transistor junctions with Newton's method (2 to 3 steps). Because it is the real circuit, the Fuzz Face cleans up when you roll back your guitar's volume.",
 knobs={"FUZZ":"On / off.","TYPE":"Classic (two-stage), Sustain (Big Muff), Germanium (Fuzz Face).","SUSTAIN":"The fuzz amount (the gain into the transistors).",
  "TONE":"Big Muff style tone: low = thick, middle = the scooped mids, high = bright.","LEVEL":"Output level.","BASS CUT":"Removes the low end before the fuzz (keeps it from farting out in front of a high-gain amp). On Sustain and Germanium only with BASS CUT ON set to All types.","BASS CUT ON":"Classic: BASS CUT works on Classic only (as before). All types: Sustain and Germanium get it too, after the circuit, for the leaner Big Muff versions.",
  "CLIP":"How hard the clipping is.","ASYM":"Lopsided clipping, the 'gated, sputtery' fuzz sound when high."})

P["OCTAVE"] = dict(
 intro="An analog-style octave pedal: one and two octaves down, and an octave up.",
 dsp="The octaves down come from flip-flop frequency dividers (a square wave at half and a quarter of the note's frequency, shaped by the note's envelope), the way the Boss OC-2 does it. The octave up is a full-wave rectifier (|x| doubles every frequency). The whole pedal is oversampled so the square waves do not alias. Best on single notes.",
 knobs={"OCTAVE":"On / off.","-1":"Level of the octave below.","-2":"Level of two octaves below.","+1":"Level of the octave above.","DRY":"Level of your normal signal.",
  "TRACK":"How the divider tracks the note: higher is steadier on clean notes, lower reacts faster.","SUB TONE":"Brightness of the sub octaves (lower = a smooth sub bass)."})

P["MOD"] = dict(
 intro="Five classic modulation effects in one box: tremolo, chorus, flanger, phaser, and vibrato. Every knob means something in every type.",
 dsp="Chorus, flanger and vibrato are modulated delay lines (a moving delay changes pitch by 1 - d(delay)/dt: the Doppler effect). The phaser is a chain of swept first-order all-pass filters whose notches appear where the phases add to 180 degrees. The tremolo is an amplitude LFO; with VOICES 2..4 it becomes a harmonic tremolo, the sound split into bands pulsing out of step.",
 knobs={"MOD":"On / off.","TYPE":"Tremolo, Chorus, Flanger, Phaser, Vibrato.","RATE":"LFO speed.","DEPTH":"How deep the modulation is (phaser: 0.5 is the classic full sweep).",
  "FDBK":"Feedback / regeneration (flanger metal, phaser sharpness). Tremolo: the playing speeds the LFO up.","MIX":"Dry/wet. On Vibrato below half gives chorus-vibrato, like a Uni-Vibe.",
  "STAGES":"Tremolo: 6 is classic, fewer = harder chop, more = slow optical swell. Chorus/flanger: the bucket-brigade's brightness.","SPRD":"Stereo spread: the right side's LFO (or delay) shifted from the left.",
  "VOICE":"Number of voices (chorus ensemble) / bands (harmonic tremolo) / stereo offset (phaser).","SHAPE":"LFO shape: 0 is a pure sine; turning it up adds odd harmonics, so the sweep spends longer at its ends (rounder to squarer)."})

P["DELAY"] = dict(
 intro="A clean digital delay with up to four taps; the repeats get gently darker each time, like a good analog-voiced digital delay.",
 dsp="A long delay line read by a gliding read head: when TIME moves, the head slides to the new place instead of jumping (no clicks; a pitch swoop like a tape when you turn it). The feedback path has a one-pole low-pass, so each repeat is darker than the last.",
 knobs={"DELAY":"On / off.","TIME":"Delay time.","RPT":"Repeats (feedback). Near the top it repeats almost forever.","MIX":"Level of the repeats.","TONE":"How dark the repeats are.","TAPS":"1..4 taps: rhythmic multi-tap patterns."})

P["REVERB"] = dict(
 intro="Four reverbs: a spring tank, hall, room and plate.",
 dsp="SPRING is a physical model: a spring is a dispersive waveguide (Abel, Berners, Costello & Smith 2006; Valimaki, Parker & Abel 2010): a delay loop with long chains of all-pass filters that delay low frequencies more than highs, which makes the 'boing' chirp. HALL and ROOM are feedback delay networks (FDN): several delay lines mixed by an energy-preserving matrix, with frequency-dependent decay. PLATE is Dattorro's figure-of-eight plate (JAES 1997).",
 knobs={"REVERB":"On / off.","TYPE":"Spring, Hall, Plate or Room.","DECAY":"How long the tail lasts.","PRE":"Pre-delay: a gap before the reverb starts (keeps the notes clear).","MIX":"Reverb level.","TONE":"Brightness of the tail."})

P["GATE"] = dict(
 intro="A noise gate with hysteresis: it opens above the threshold and only closes again well below it, so it never chatters on a decaying note.",
 dsp="A peak detector against two thresholds (open at THRESH, close HYST dB lower), with an attack ramp and a release fade. Use it in front of the amp for metal: it kills hiss between chugs without cutting note tails.",
 knobs={"GATE":"On / off.","THRESH":"Opening level. Raise until the noise stops when you mute the strings.","REL":"How fast it closes.","HYST dB":"How far below the threshold it closes (the anti-chatter gap).","ATTACK":"How fast it opens (very short for tight palm mutes)."})

P["BOOST"] = dict(intro="A clean boost: just level, smoothed so it never clicks.", dsp="A gain in dB with a parameter smoother. In front of the amp it pushes the preamp harder; after it, it is a solo volume boost.",
 knobs={"BOOST":"On / off.","dB":"How much louder (or quieter)."})

P["TUNER"] = dict(intro="A precise chromatic tuner from about 40 Hz (low B, tuned down) to 1500 Hz.",
 dsp="YIN pitch detection, fed properly: a 40 Hz high-pass, a 4th-order anti-alias low-pass, then decimation to about 24 kHz so no overtone folds into the analysis. YIN's normalised difference function finds the period; an octave check rejects a strong 2nd harmonic; the last three readings are medianed. Then the fundamental's own peak is refined, as a strobe tuner does. Tested over 288 cases at 44.1 to 192 kHz: never a wrong note, mean error under 1 cent.",
 knobs={"TUNER":"On / off.","OUTPUT":"Mute (silent while tuning, the default) or Thru (you hear yourself while tuning).","CAL":"Moves the reference A away from 440 Hz, in cents (-50 to +50). Leave it at 0 unless you tune to a piano or a band tuned elsewhere."})

P["VOLUME"] = dict(intro="An expression volume pedal.", dsp="A smoothed gain; map it to an expression controller in your host for swells.", knobs={"VOLUME":"On / off.","LEVEL":"The volume."})

P["PITCH"] = dict(intro="A whammy-style pitch shifter: the whole signal moved by up to an octave up or down.",
 dsp="A time-domain pitch shifter: two crossfaded read heads move through a short buffer faster or slower than real time. Low latency, best on single notes; for chords use DROP.",
 knobs={"PITCH":"On / off.","SHIFT":"How far in semitones (sweep it for whammy dives).","MIX":"Shifted against dry.","WINDOW":"Buffer length: short = less delay but more warble; long = smoother but later."})

P["HARMONY"] = dict(intro="Adds a second voice a fixed interval away, beside your playing.", dsp="The same time-domain shifter as PITCH, mixed with the dry signal and panned.",
 knobs={"HARMONY":"On / off.","STEP":"The interval in semitones (e.g. 7 = a fifth, 4 = a major third).","MIX":"Harmony level.","WINDOW":"Shifter window (see PITCH).","PAN":"Where the harmony sits in stereo."})

P["ENV FILTER"] = dict(intro="Envelope filter (auto-wah, 'Mu-Tron' style): picking harder opens a resonant filter.",
 dsp="A zero-delay-feedback state-variable filter (Zavalishin): stable at any cutoff and Q and exact under fast modulation. The cutoff follows the playing's envelope exponentially (equal octaves per step), from LOW to LOW + RANGE x 450 Hz.",
 knobs={"ENV FILTER":"On / off.","SENS":"How strongly your picking moves the filter.","RANGE":"How far it sweeps.","PEAK":"Resonance: the quack.","DECAY":"How fast it closes after the attack.","LOW Hz":"Where the sweep starts."})

P["VIBE"] = dict(intro="A Uni-Vibe: the throbbing, watery phase-vibrato of the late 60s.", dsp="Four phase stages, each swept slightly differently (as the original's photocells were), by a lopsided lamp-like LFO.",
 knobs={"VIBE":"On / off.","RATE":"Speed.","DEPTH":"Intensity.","MIX":"Chorus (half) or vibrato (full wet).","SHAPE":"How lopsided the lamp's pulse is."})

P["ROTARY"] = dict(intro="A rotary speaker cabinet: a spinning horn for the highs and a drum for the lows, slow or fast.",
 dsp="A crossover splits the sound; each rotor is a Doppler delay plus amplitude and directivity modulation as it turns toward and away from the virtual microphones. The rotors accelerate and brake with their own inertia (RAMP), like real motors. Slow speed is 12% of HORN, as a real Leslie's two motors are geared together.",
 knobs={"ROTARY":"On / off.","SPEED":"Slow (chorale) or fast (tremolo).","DRIVE":"The tube amp inside the cabinet, overdriven.","MIX":"Rotary against dry.","RAMP s":"How long the rotors take to change speed.","HORN Hz":"Fast speed of the horn."})

P["RING MOD"] = dict(intro="A ring modulator: metallic, bell-like, inharmonic tones.", dsp="The signal is multiplied by a sine: every frequency f becomes f + F and f - F. The level is normalised (a carrier a + b sin has power a^2 + b^2/2).",
 knobs={"RING MOD":"On / off.","FREQ":"Carrier frequency: low = a tremolo-like warble, high = clangy bells.","MIX":"Ring-modulated against dry."})

P["CRUSHER"] = dict(intro="A bit crusher: fewer bits and a lower sample rate, for lo-fi and 8-bit sounds.", dsp="Quantisation to BITS bits plus a sample-and-hold rate reduction (deliberate aliasing).",
 knobs={"CRUSHER":"On / off.","BITS":"Bit depth: fewer = grittier.","DOWN":"Rate reduction: more = more aliasing.","MIX":"Crushed against dry."})

P["TAPE ECHO"] = dict(intro="A physical model of a tape echo: tape saturation, wow and flutter, and darker repeats from head loss.",
 dsp="Chowdhury's tape model (DAFx-19). The record head makes a field from the current; the tape's magnetisation follows the Jiles-Atherton hysteresis equations (ferric-oxide constants), with 55 kHz AC bias, integrated at a high rate. The play head adds the spacing / thickness / gap losses as a 101-tap FIR (which TONE moves). The play head's output feeds back to the record head. That is why it saturates and compresses like real tape, not like a clipper.",
 knobs={"TAPE ECHO":"On / off.","TIME":"Echo time (the tape speed).","RPT":"Repeats.","WOW":"Wow and flutter: the tape's speed wobble.","MIX":"Echo level.","TONE":"Head spacing loss: lower = darker repeats.","SAT":"Input drive into the tape (saturation)."})

P["SHIMMER"] = dict(intro="A shimmer reverb: the tail is fed back an octave up, so it climbs into a heavenly pad.",
 dsp="A Hadamard-mixed delay network with a pitch shifter in its feedback path. Because a shifter cannot move DC or rumble anywhere, the shifted feedback goes through a 90 Hz high-pass, and the loop's input meets a soft ceiling x/(1+|x|): it can sustain forever but never blow up.",
 knobs={"SHIMMER":"On / off.","DECAY":"Tail length.","OCT UP":"How much of the tail is shifted up (the shimmer).","MIX":"Reverb level.","TONE":"Brightness of the tail.","SHIFT":"The interval of the shift in semitones (+12 the classic octave; +7 a fifth; negative = a darker 'unshimmer')."})

P["ACOUSTIC"] = dict(intro="Makes an electric guitar sound like an acoustic flat-top.",
 dsp="Pure EQ plus two very short reflections: the wooden body's low resonance raised, the pickup's thick low mids cut, the string 'air' boosted, and two taps as the inside of the box. No distortion; the level is kept equal (measured on strummed chords).",
 knobs={"ACOUSTIC":"On / off.","SCOOP dB":"How much of the pickup's low-mid 'electric' thickness is removed.","ROOM":"The small body reflections.","BODY":"The body resonance (boom).","TOP":"String air and sparkle.","LEVEL":"Output level."})

P["TALK BOX"] = dict(intro="A talk box: the guitar 'speaks' vowels through a virtual mouth.",
 dsp="A bank of three formant band-passes (the vowel's resonances) that moves between A, E, I, O and U; the output is brought back to the input's level.",
 knobs={"TALK BOX":"On / off.","SPEED":"How fast the mouth moves between vowels.","VOWEL":"The mouth shape.","TALK":"Your picking opens the mouth (harder = further along the vowels).","MOUTH":"How sharp the formants are.","LEVEL":"Output level."})

P["SINH-Z"] = dict(intro="A mathematical distortion: the guitar turned into a spinning complex number z and passed through sinh, cosh or exp. Harmonics in exact amounts set by the series.",
 dsp="sinh z = z + z^3/3! + z^5/5! + ... Each term spins 3, 5, 7 times faster, so it adds odd harmonics of size A^n/n!. In z mode the guitar is first made analytic (a Hilbert phase splitter: a note A cos t becomes A e^(it)), so all new partials land above the notes and no difference tones are ever created. cosh gives only even harmonics, e^z all of them. Runs 4x oversampled; the output is level-matched to the input.",
 knobs={"SINH-Z":"On / off.","MODE":"x: sinh of the plain signal (sharper peaks, new notes up and down on chords). z: of the complex signal (new notes only above).","SERIES":"sinh (odd harmonics), cosh-1 (even), e^z-1 (all).","A":"The drive: the size of z.","HARM":"How many terms of the series are kept (1 = clean, 8 = up to the 15th harmonic).","TAME":"Squeezes |z| by tanh first: no explosion and less beating on chords.","MIX":"Wet/dry.","LEVEL":"Output level."})

P["DOPPLER"] = dict(intro="Your sound becomes a car driving past you: it arrives from afar, swoops past, and leaves.",
 dsp="Distance sets the delay (d/343 s: approaching shortens it, raising the pitch, leaving lowers it), the level (1/r), the air absorption (darker far away), and the stereo side. The pedal's footswitch starts and ends a trip.",
 knobs={"DOPPLER":"On (start a trip) / off (end it).","MODE":"Capture fly-by, Follow fly-by, Capture hold, Follow hold: whether it grabs a phrase or moves your live playing, and whether it passes or stays near.","LEN":"How much is captured (ms).","FAR":"Where the trip starts and ends (m).","SPEED":"Speed in m/s: faster = a bigger pitch swoop.","NEAR":"How close it passes (m).","MIX":"Level of the trip."})

P["FREQ SHIFT"] = dict(intro="A frequency shifter (Bode): every frequency moves by the same number of hertz. Small shifts give endless barber-pole phasing, big ones are metallic.",
 dsp="A 90-degree splitter makes the analytic signal z = x + iH{x}; multiplying by e^(i d t) adds d Hz to every frequency, and the real part is the result. Up and down are complex conjugates (MODE Both puts one on each side). The shift is 1000 Hz x knob^3, so the middle of the knob is the fine region.",
 knobs={"FREQ SHIFT":"On / off.","SHIFT":"Shift amount (0.1 = 1 Hz, 0.5 = 125 Hz, 1 = 1 kHz; negative = down).","FEEDBACK":"Sends the shifted sound round again: a spiral of tones.","MODE":"Up, Down, Both (stereo).","MIX":"Wet/dry.","LEVEL":"Output level."})

P["T-ZERO FLANGE"] = dict(intro="A through-zero flanger: the tape-flanging 'jet' where the comb filter vanishes and comes back inverted.",
 dsp="Both paths are delayed (dry by D, copy by D + tau), so the relative delay tau can cross zero, as when two tape machines are flanged. Delay lines are read with 3rd-order Lagrange interpolation (Dattorro 1997). Note: the dry sound is also delayed by D (about 2.5 ms).",
 knobs={"T-ZERO FLANGE":"On / off.","RATE":"LFO speed.","DEPTH":"How far the delay swings (ms).","MANUAL":"Centre of the sweep (0 = sweeps symmetrically through zero).","FEEDBACK":"Resonance; negative is the metallic jet.","WIDTH":"Stereo LFO offset.","SHAPE":"Sine or triangle.","POLARITY":"In-phase or inverted (the deep 'whoosh' null at zero).","BLEND":"Level of the delayed copy.","LEVEL":"Output level."})

P["LADDER"] = dict(intro="The Moog transistor-ladder filter: a resonant 24 dB low-pass that self-oscillates and growls when driven.",
 dsp="Four one-pole stages with tanh nonlinearities and global feedback for resonance, run 2x oversampled. The band-pass and high-pass are mixes of the stage outputs in the ladder's own proportions. As on the real filter, more resonance thins the bass.",
 knobs={"LADDER":"On / off.","CUTOFF":"Filter frequency.","RESONANCE":"Peak at the cutoff; near the top it whistles.","DRIVE":"Input level into the transistors (grit).","MODE":"LP 24, LP 12, BP, HP 24.","MIX":"Wet/dry.","LEVEL":"Output level."})

P["ROOM"] = dict(intro="An empty rectangular room you set in metres, and the sound bouncing in it.",
 dsp="Allen & Berkley image sources: every wall is a mirror, every echo the sound from a mirrored copy of the source. All copies up to 3 bounces (62) get their delay r/c, level r0/r, a reflection coefficient depending on the angle they hit each wall, and their direction to two ears 17.5 cm apart (the interaural delay comes from the geometry).",
 knobs={"ROOM":"On / off.","WIDTH m":"Room width.","DEPTH m":"Room depth.","HEIGHT m":"Ceiling height.","ABSORB":"How absorbent the walls are (0 = hard and ringing, 1 = dead).","MIX":"Room level.","LEVEL":"Output level."})

P["AUTO-PAN"] = dict(intro="Moves the sound left and right.", dsp="An equal-power pan law (sqrt2 cos t, sqrt2 sin t), so the loudness never dips in the middle.",
 knobs={"AUTO-PAN":"On / off.","RATE":"Speed.","DEPTH":"How far it pans.","SHAPE":"Sine to square.","LEVEL":"Output level."})

P["LOOPER"] = dict(intro="A 12-second mono looper.", dsp="Record, play and overdub with 3 ms fades at the seam so loops never click. Overdubbing keeps the old layer at FEEDBACK.",
 knobs={"LOOPER":"On / off.","MODE":"Stop (rewind), Rec, Play, Dub.","FEEDBACK":"How much of the old layer remains when overdubbing.","LEVEL":"Loop level."})

P["BBD DELAY"] = dict(intro="An analog bucket-brigade delay: dark, warm, wobbling repeats.",
 dsp="Raffel & Smith (DAFx-10). A BBD of N stages at clock f delays by N/(2f); the anti-alias filters before and after the chip follow the clock, so longer delays are darker, and every repeat passes them again. The loop saturates softly; MOD wobbles the clock.",
 knobs={"BBD DELAY":"On / off.","CHIP":"1024, 2048 or 4096 stages: the time ranges about 5-100 ms, 10-205 ms and 20-410 ms. A bigger chip at the same time runs a slower clock: darker repeats.","TIME ms":"Delay time.","REPEATS":"Feedback.","MIX":"Echo level.","TONE":"Loop low-pass.","MOD":"Clock wobble (chorus on the repeats).","LEVEL":"Output level."})

P["OPTO COMP"] = dict(intro="An optical leveling compressor in the manner of the LA-2A: smooth, musical, program-dependent.",
 dsp="A light panel lights a photocell, and the cell IS the gain element. Two states: a fast one (10 ms attack, 60 ms to half release) and a slow one that builds while the light stays on and lets go over seconds, so short peaks release fast and long loud passages release slowly.",
 knobs={"OPTO COMP":"On / off.","PEAK RED.":"Peak reduction: how much it compresses.","GAIN":"Make-up gain.","MODE":"Compress (ratio 3) or Limit (ratio 10).","MIX":"Parallel compression."})

P["PHASE"] = dict(intro="A dedicated four-stage phaser in the manner of the MXR Phase 90.",
 dsp="Four first-order all-pass stages mixed 1:1 with the dry signal, swept by a triangle LFO through JFETs used as voltage-controlled resistors (Eichas, Fink, Holters & Zoelzer, DAFx-14), so the sweep has the real pedal's non-exponential shape. Two notches at 0.414 and 2.41 times the stage corner.",
 knobs={"PHASE":"On / off.","SPEED":"Sweep speed.","DEPTH":"How much of the sweep is used.","MIX":"Wet/dry (0.5 = the pedal's full-depth notches)."})

P["CHORUS"] = dict(intro="A stereo ensemble chorus: one player becomes several.",
 dsp="One delay line with a tap per voice per side, each swung by its own LFO and read with 3rd-order Lagrange interpolation; voices summed at 1/sqrt(V); a 2-pole TONE low-pass; equal-power dry/wet. WIDTH 1 is the Dimension D / Juno trick: one side's delay grows as the other's shrinks.",
 knobs={"CHORUS":"On / off.","RATE":"LFO speed.","DEPTH":"Delay swing.","DELAY":"Centre delay (5-30 ms).","VOICES":"1-4 copies.","WIDTH":"Stereo offset of the LFOs.","SHAPE":"LFO shape.","MODE":"Hi-Fi (clean, full-bandwidth delay) or BBD (the darker, bucket-brigade voicing of analog chorus pedals).","TONE":"Brightness of the chorus.","MIX":"Wet/dry.","ANGLE":"SPACE: 0 leaves the copies where the dry sound is. Above 0 they spread round you on an arc, up to 90 degrees each side, never behind.","DIST":"SPACE: how far away the copies are, 1 m to 10 m. Each ear gets its own delay and level from the geometry.","LEVEL":"Output level."})

P["DIST"] = dict(intro="A high-gain metal distortion pedal built stage by stage from circuit equations.",
 dsp="(1) The op-amp gain stage H(s) = 1 + Zf/Zg: the lows pass at unity, everything above 1/(2 pi Rg Cg) is boosted 22-41 dB. That is the tightening: the low string's bass is not amplified into the clipper. (2) Anti-parallel diodes to ground behind 1 k (RAT / DS-1), solved exactly from Shockley's law into a table with ADAA. (3) A mid EQ and a high cut after.",
 knobs={"DIST":"On / off.","GAIN":"Distortion amount.","TIGHT":"The gain stage's corner in Hz (60 to 1500; 720 is the Tube Screamer's). Higher = less bass into the clipper: tighter chugs.","MID":"Mid boost/cut.","MID Hz":"Mid frequency.","HI CUT":"Removes fizz.","DIODE":"The clipping diodes: Silicon (harder, more compressed) or Germanium (lower threshold, softer knee, looser).","LEVEL":"Output level."})

P["FOLD"] = dict(intro="A wavefolder: instead of clipping, loud peaks are folded back down, again and again.",
 dsp="Sine fold y = sin(pi/2 a x): for a note this is sin(z cos t), whose harmonics are Bessel functions J_(2k+1)(z), so harmonics bloom and die as you play harder. Triangle fold is the Serge-style straight-line reflection. Each stage uses first-order ADAA, and the whole pedal is oversampled.",
 knobs={"FOLD":"On / off.","FOLD ":"Fold amount (drive).","SYMM":"A DC offset before folding: adds even harmonics.","STAGES":"1-4 folders in series.","SHAPE":"Sine or triangle fold.","MIX":"Wet/dry.","LEVEL":"Output level."},
 dup={"FOLD":["On / off.","Fold amount (drive): how many times the peaks fold back."]})

P["HARMONIC"] = dict(intro="A harmonic EQ: add exactly the 2nd, 3rd, 4th and 5th harmonic you want.",
 dsp="Chebyshev polynomials have T_n(cos t) = cos(n t): a full-size sine through a sum of them comes out with exactly those harmonics. The input is divided by its own RMS first and multiplied back after, so the harmonics stay the same at any playing level.",
 knobs={"HARMONIC":"On / off.","H2":"2nd harmonic (octave: warm).","H3":"3rd (octave + fifth: tube-like edge).","H4":"4th (two octaves).","H5":"5th (two octaves + a major third: buzzy).","LEVEL":"Output level."})

P["Z-PLANE"] = dict(intro="Maps the guitar through functions of a complex variable: z^p, sin z, and a Moebius series.",
 dsp="The guitar becomes z = A e^(it) (the analytic signal). z^p multiplies every frequency by p (p = 2: a clean octave up). sin z adds odd harmonics of alternating sign (hollower than sinh). 1/(1 - r z) - 1 = sum r^n z^n gives a geometric series of harmonics. The phase is unwrapped sample to sample, so there is no branch cut and no click.",
 knobs={"Z-PLANE":"On / off.","MAP":"z^p, sin z, or Moebius.","P":"The power p in z^p.","R":"Moebius ratio (and input gain).","A":"Size of z for sin z.","MIX":"Wet/dry."})

P["LORENZ"] = dict(intro="A chaotic LFO: the Lorenz attractor moves a filter, pitch, volume or pan, and never repeats.",
 dsp="x' = s(y - x), y' = x(rho - z) - y, z' = xy - bz, integrated live with 4th-order Runge-Kutta at a 1 kHz control rate; the x coordinate drives the target.",
 knobs={"LORENZ":"On / off.","TARGET":"Filter cutoff, pitch, volume, or pan.","SPEED":"How fast time runs in the system.","CHAOS":"rho: 14 calm, 24.7 chaos begins, 50 wild.","DEPTH":"How far it moves the target."})

P["GLITCH"] = dict(intro="Stutter, reverse and tape-stop glitches at random moments.",
 dsp="A ring buffer records constantly; on each slice of SIZE ms, with probability CHANCE, it replaces your playing by a stutter, a reverse, or a tape stop, spliced with 3 ms fades. Fixed seed: the same pattern every run.",
 knobs={"GLITCH":"On / off.","MODE":"Stutter, Reverse, Tape stop.","SIZE":"Slice length.","CHANCE":"How often a slice glitches.","MIX":"Wet/dry."})

P["GRAIN"] = dict(intro="Granular cloud: your playing cut into tiny grains scattered in time, pitch and space.",
 dsp="The last 1.5 s are cut into Hann-windowed grains; each starts at a random past point, a random pitch (SPREAD up to +/-12 semitones) and pan. Up to 48 grains, normalised by sqrt(grain count).",
 knobs={"GRAIN":"On / off.","SIZE":"Grain length.","DENS":"Grains per second.","SPREAD":"Randomness of time and pitch.","FREEZE":"Stops recording: the cloud plays the frozen moment.","MIX":"Wet/dry."})

P["SPECTRA"] = dict(intro="Spectral freeze and smear: hold a chord as an endless still pad.",
 dsp="An STFT (40 ms frames, quarter hop). FREEZE holds every frequency's magnitude and keeps each turning at its own measured frequency (the phase vocoder of Flanagan & Golden, Dolson, Laroche & Dolson). SMEAR averages magnitudes over time; BLUR randomises the phases (wind).",
 knobs={"SPECTRA":"On / off.","FREEZE":"Hold the spectrum.","SMEAR":"Glassy averaging over time.","BLUR":"Random phase: turns the pad into wind.","MIX":"Pad level."})

P["STRING"] = dict(intro="A resonator: your playing excites a virtual string, bar or bell tuned to a note.",
 dsp="String: Karplus-Strong with an all-pass tuning filter (Jaffe & Smith); the loop gain gives exactly the decay T60. Bar: the free-bar partials 1 : 2.756 : 5.404 ... Bell: church-bell partials (hum, prime, tierce, quint, nominal).",
 knobs={"STRING":"On / off.","MODE":"String, Bar, Bell.","PITCH":"The note (MIDI number; 52 = E3).","DECAY":"Ring time (T60 in seconds).","MATRL":"Material: bright steel / glass to dark nylon / wood.","MIX":"Wet/dry."})

P["CORRUPT"] = dict(intro="Digital corruption: random bit flips.", dsp="The signal becomes 16-bit integers (rounded to BITS bits); at random moments one bit is flipped (XOR). Low bits = small noisy clicks; the top bit = violent jumps.",
 knobs={"CORRUPT":"On / off.","BITS":"Bits kept.","CHANCE":"How often (flips per second = 4000 x CHANCE^2).","WHICH":"Which bit: low (subtle) to the sign bit (violent).","MIX":"Wet/dry."})

P["HARM-TREM"] = dict(intro="The brownface harmonic tremolo: lows and highs throb in opposite phase.",
 dsp="A 4th-order Linkwitz-Riley crossover (its outputs sum flat), the two bands modulated in anti-phase; DEPTH 0 is exactly the plain guitar.",
 knobs={"HARM-TREM":"On / off.","RATE":"Speed.","DEPTH":"Intensity.","XOVER":"Crossover frequency.","SHAPE":"Sine to choppy."})

P["SWELL"] = dict(intro="An automatic volume swell: takes the pick attack off every note, like a violin.",
 dsp="A fast (2 ms) envelope jumping above a slow (40 ms) one marks a new note; the sound is delayed 5 ms so the gain is already zero when the attack arrives, then fades in over RISE ms.",
 knobs={"SWELL":"On / off.","SENS":"How easily a new note is detected.","RISE":"Fade-in time.","CURVE":"Linear or ear-like (slow start, quick finish)."})

P["REVERSE"] = dict(intro="A reverse delay: every phrase comes back backwards.", dsp="Two read heads run backwards through the last TIME ms, half a slice apart, each under a Hann window that sums to exactly 1.",
 knobs={"REVERSE":"On / off.","TIME":"Slice length.","RPT":"Feedback.","MIX":"Reversed level."})

P["DROP"] = dict(intro="A polyphonic pitch shifter: drop-tune whole chords (or raise them), cleanly.",
 dsp="A phase-locked vocoder (Laroche & Dolson 1999): each frame's peaks are found and every region around a peak is moved as a whole, with its inner phases locked to the peak, so every partial of every note lands on the new pitch. TIGHT resets phases on pick attacks. Latency: about 43 ms (one frame). For single notes the faster PITCH pedal is better.",
 knobs={"DROP":"On / off.","SEMI":"Shift in semitones (-12 = an octave down).","MIX":"Shifted against dry (1 = drop tuning).","TIGHT":"Phase reset on attacks: sharper transients."})

P["UNDERTONE"] = dict(intro="Adds natural undertones beneath the notes: an octave down, a twelfth down, two octaves down.",
 dsp="The signal is split into bands by complex resonators whose output IS each band's analytic signal A e^(i phi). The undertone N of a band is A cos(phi/N), with phi followed continuously, so undertones follow bends and vibrato. Vectorised 8 bands at a time (AVX).",
 knobs={"UNDERTONE":"On / off.","ADD":"Which undertones: Octave (f/2), then + 1/3 (adds f/3, a twelfth down), + 1/4 (adds two octaves down), + 1/5 (adds f/5).","LEVEL":"Undertone level.","ENVELOPE":"0: they breathe exactly with the strings; up: they bloom slower and ring longer.","TONE":"A low-pass on the undertones (Hz): lower is a smoother, rounder sub."})

P["BELLS"] = dict(intro="Christmas bells from your guitar: an octave ring and real struck bells on every pick.",
 dsp="RING: the analytic signal squared (z^2/|z|), every note an octave up (the clangy ringer). BELL: on each pick, modal resonators at handbell, church-bell or celesta partials, at the note's pitch.",
 knobs={"BELLS":"On / off.","RING":"Octave-ringer level.","BELL":"Struck-bell level.","TYPE":"Handbell, church bell, celesta.","DECAY s":"Ring time.","BRIGHT":"Brightness."})

P["SLEIGH"] = dict(intro="Sleigh bells, shaken by your picking or trotting on their own.", dsp="PhISEM (Cook 1997): 32 little bells colliding at random, each collision a noise burst through five jittered resonances.",
 knobs={"SLEIGH":"On / off.","MODE":"By your picking, trotting by itself, or both.","SHAKE":"How hard they are shaken.","BPM":"Trot tempo.","BELLS":"The bells' tone: darker to brighter.","LEVEL":"Level."})

P["CROONER"] = dict(intro="Adds the lush 6th, 7th and 9th colours of old Christmas records above every note.", dsp="Pitch-shifted voices at the chosen intervals, in parallel or diatonic to KEY.",
 knobs={"CROONER":"On / off.","COLOR":"Which intervals (6, 7, 9, combinations, triads).","MODE":"Parallel (always bright) or In key.","KEY":"The key for In key mode (C to B), or Any.","MIX":"Voices level.","WARMTH":"Darkens the voices."})

P["SNOWFALL"] = dict(intro="Hold a note and a hidden voice walks the line-cliché (root, maj7, b7, 6) beneath or above it.", dsp="A pitch detector waits for a steady note, then a shifted voice steps down (or up) one step every STEP ms.",
 knobs={"SNOWFALL":"On / off.","STEP ms":"Time per step.","MIX":"Voice level.","VOICE":"Where the walking voice sits: below your note, in unison, or above it.","LINE":"Down (root-maj7-b7-6) or up (5-#5-6-#5)."})

P["FROST"] = dict(intro="An icy shimmer reverb with sparkles: grains two octaves up falling into the tail like snow.", dsp="The shimmer network, bright and long, plus random high-passed grains two octaves up.",
 knobs={"FROST":"On / off.","DECAY":"Tail length.","SPARKLE":"How many sparkles.","CHILL":"How bright the ice is.","MIX":"Reverb level.","SPARK VOL":"Sparkle level."})

P["DRUMS"] = dict(intro="A drum kit and metronome that play in time, after the amp (never distorted). Eight drum slots, each with its own pattern.",
 dsp="Modal drums: a round head is a set of decaying resonators at the Bessel-mode ratios, plus the shell. Velocity changes the sound (harder = brighter, sharper, pitch drop after the hit); WHERE it is hit weights the modes by the head's shape J_m(alpha_mn r) (centre vs rim); snare wires buzz with the head's motion; hats and cymbals are inharmonic partial banks with a shared choke. Every hit varies slightly so it never sounds like a machine.",
 knobs={"DRUMS":"On / off.","BPM":"Tempo.","GRID":"Steps per bar.","LEVEL":"Kit level.","CLICK":"Metronome on/off.","ACCENTS":"Metronome accent count.","ACCENT PAT":"Which steps are accented.","CLICK LVL":"Metronome level.","STEPS/BEAT":"Subdivision.","REVS":"Engine-kit revs (with the RPM pedal).","ROOM":"Room around the kit.","PUNCH":"Transient punch.","BARS":"Song length in bars (0 = loop the pattern).","EXHAUST":"Engine-kit exhaust voice.",
  "DRUM 1..8: KIND, NOTE, HITS, PATTERN, LEVEL":"Each slot: KIND (which drum; 0 = empty), NOTE (its tuning), HITS (how many hits per bar), PATTERN (which rhythm of that many hits), LEVEL.",
  **{f"DECAY {i}":f"Drum {i}: ring length." for i in range(1,9)}, **{f"TONE {i}":f"Drum {i}: darker / brighter." for i in range(1,9)}, **{f"SNAP {i}":f"Drum {i}: attack click / snare-wire snap." for i in range(1,9)}})

P["ENGINE"] = dict(intro="Your guitar plays a combustion engine: its pitch becomes the revs.",
 dsp="A firing-pulse engine model: cylinders fire at the guitar's pitch (or the RPM pedal's revs), through exhaust and intake resonances, with backfires, turbo spool and blow-off valve.",
 knobs={"ENGINE":"On / off.","CYL":"Number of cylinders.","IDLE":"Idle roughness.","TRACK":"How closely the revs follow your pitch.","THROTTLE":"Load.","EXHAUST":"Exhaust resonance.","INTAKE":"Intake noise.","BACKFIRE":"Pops on lift-off.","CHOP":"Lumpy-cam chop.","MIX":"Wet/dry.","CAM":"Cam profile.","TURBO":"Turbo whine and spool.","SHIFT":"Gear shifts.","TONE":"Brightness.","WIDTH":"Stereo width.","LEVEL":"Level.","BOV":"Blow-off: Smooth or Flutter.","SURGE RATE":"Flutter: how fast the 'tu' pulses start.","SURGE LEN":"Flutter: how long it keeps going.","STU":"The first long blow-back.","BREATH":"Air pitch: dark whoosh to bright hiss.","RPM LINK":"Follow the RPM pedal instead of the guitar.","RPM IN":"The speed the RPM pedal is sending (x0.25 to x4). While RPM LINK is on, the RPM pedal sets it for you; you normally leave it alone."})

P["RPM"] = dict(intro="A throttle for the pedals that play themselves: hold it and the drums speed up, the engine revs, the rain grows.",
 dsp="Held, x climbs toward 1 like a pressed gas pedal (dx/dt = (1 - x)/0.55 s); released, it falls faster the higher it is (dx/dt = -x (0.7 + 3.5x)). The linked pedals get the multiplier 1 + (TOP - 1) x. Alone it makes no sound.",
 knobs={"RPM":"On / off.","VOLUME":"Level of the linked pedals.","TOP":"The multiplier at full throttle (1-4).","ENGINE":"Link the engine.","DRUMS":"Link the drums' tempo.","RAIN":"Link the rain.","THROTTLE":"The gas (a footswitch: held = gas)."})

P["TRÄNEN REGEN"] = dict(intro="Rain and thunder that play on their own and only add to your guitar (the guitar passes untouched).",
 dsp="Every drop is a physical event, no noise: a smooth pressure pulse (Miklavcic, Zita & Arvidsson 2004), and on water a ringing bubble f0 = 3.26 kHz mm / r with a rising pitch (van den Doel 2005). Wet surfaces add a film hit, a crown of secondary droplets and run-off babble; the surface's own resonances colour it. Each drop has a place around you, so each ear gets its own delay and level. Rendered at 88.2 kHz or more and decimated with a linear-phase half-band FIR so nothing aliases. Thunder: a lightning channel with strokes and branches, heard at its distance.",
 knobs={"TRÄNEN REGEN":"On / off.","SURFACE":"Water, leaves/ground, window, tin roof (a smooth morph).","DENSITY":"How many drops.","STRENGTH":"Drop size: drizzle (0.5 mm/h) to downpour (100 mm/h).","SPEED":"Fall speed.","DISTANCE":"Near and bright to far and dull.","CLOSEST":"How near the nearest drops land (0.2 to 20 m).","WIND":"Wind.","WIDTH":"Stereo width.","PERIOD":"Thunder: 0 = none, then from every 10 minutes to every 3 seconds.","RAIN":"Volume of the rain alone (0 = silent, 1 = normal, 2 = double).","THUNDER":"Volume of the thunder alone.","ALL":"Overall loudness of the whole pedal: rain and thunder together. Your guitar is not affected."},
 dup={"STRENGTH":["Drop size: drizzle (0.5 mm/h) to downpour (100 mm/h).","Thunder: how big a strike (taller channel, more strokes, louder)."],
      "DISTANCE":["Rain: near and bright to far and dull.","Thunder: 0.3 km (crack and claps) to 12 km (a dull rumble)."]})
