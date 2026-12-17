# -*- coding: utf-8 -*-
# The manual's words for every amp and cabinet control, in two layers:
#   what  = what it does, in plain words, and when to reach for it (shown first, always)
#   more  = the analytic detail: what happens in the circuit, units, typical values (shown under it)
A = {}
def k(key, what, more=""): A[key] = (what, more)

# ── the section switches (levers) ────────────────────────────────────────────────────────────────────────────────────────
k("sec_feel", "Turns on the pick-response controls (BLOCKING, CF COMP, PICK, CLARITY, INPUT dB).",
  "OFF puts them at the plain amp's values and greys them out. Your own settings are kept and come back when you turn it ON again.")
k("sec_noise", "Turns on the real amp's noise: hum, hiss, rectifier buzz and the noise floor.",
  "OFF by default, so the amp is silent between notes. Turn it on for realism in a mix, or to hear whether your gate is set right.")
k("sec_supply", "Turns on the detailed power supply and power-tube controls (PHYSICAL, PWR BIAS, B+ TIME, RECTIFIER, BIAS X, VARIAC …).",
  "OFF gives a plain, stiff supply. SAG on the main panel still works.")
k("sec_output", "Turns on the output transformer, phase inverter and speaker-load controls.",
  "OFF uses standard values for all of them: a well-behaved output stage.")
k("sec_voicing", "Turns on the preamp design controls: how the gain is spread over the stages, where the gain pot and tone stack sit.",
  "OFF uses the selected AMP MODEL's own voicing. The “Inspired by” presets set these values; switching the lever OFF shows you how much they matter.")
k("sec_stages", "Turns on the small parts inside each tube stage (Miller capacitance, cathode caps, treble bleeds, bright cap).",
  "OFF uses standard part values.")
k("sec_guitar", "Turns on the guitar-and-cable model.",
  "OFF: the amp sees an ideal source, as if you played through a buffer pedal or a wireless.")
k("sec_stack", "Turns on the tone stack's part values (PARTS).",
  "OFF: the selected CIRCUIT's stock capacitors and resistor.")
k("sec_cabplus", "Turns on the cabinet's fine controls: mic polarity and alignment, speaker compression and drive, box and panel resonance, IR loading.",
  "OFF: a plain cabinet with the main controls only.")

# ── main switches ──
k("amp_bypass", "Switches the whole amp on or off (the red power lamp is the same switch).",
  "Off removes the head and the cabinet. Every pedal and the drums keep working, so you can use LEPP as a pedalboard in front of another amp.")
k("ampstage_bypass", "Switches the gain, tone and power sections off together, leaving the cabinet.",
  "Useful to hear a pedal through the cabinet alone, or to run a preamp pedal straight into the cab.")
k("preamp_bypass", "Replaces the tube preamp with a clean, linear one.",
  "The tone stack and power amp still work. Use it with a distortion pedal in front, to hear the pedal and not the preamp.")
k("eq_bypass", "Switches the tone stack off: the sound passes flat.",
  "A real passive tone stack always cuts some mids even at noon. With TONE off, you hear what the stack has been doing.")
k("power_bypass", "Switches the power amp off: no power-tube compression, sag or clipping.",
  "The preamp then drives the cabinet directly, like a preamp into a clean solid-state power amp.")
k("bright_bypass", "A bright switch: adds sparkle to clean and low-gain sounds.",
  "Like the bright cap across a real gain pot, it lets treble bypass the pot. The effect fades as GAIN goes up, as on a real amp.")

# ── PREAMP ──
k("amp_family", "Chooses the kind of preamp: Clean, Crunch, Lead, Hi-Gain, Bass or Acoustic.",
  "Each family sets the starting values of the preamp: the number of stages (Clean 1, Crunch 2, Lead 3, Hi-Gain 4, Bass 2, Acoustic 1), how lopsided their clipping is, the default TIGHT, the supply's speed and the preamp compression. The other knobs then shape it from there.")
k("drive", "GAIN: how hard your guitar hits the tubes. Low is clean, the middle is crunch, high is distortion.",
  "The input level into the first triode stage. Distortion builds stage by stage: the later stages clip first, and only at high settings does the first stage clip too. Turning it down also cleans up compression and sustain, just as rolling back your guitar's volume does.")
k("preamp_stages", "How many tube gain stages are in a row: 1 to 5.",
  "Each stage adds gain and its own clipping and filtering. 2 for clean and blues, 3 for classic rock, 4 to 5 for modern high gain. More stages give more sustain and compression, but also more noise and a more 'fizzy' top.")
k("preamp_bias", "Where the tubes rest. Higher makes the clipping more lopsided: fuzzier, more even harmonics.",
  "It shifts each stage's operating point along its curve. A stage biased off-centre clips one half of the wave earlier than the other, which creates the 2nd harmonic and 'tube warmth'. Very high values sound sputtery.")
k("tight", "Cuts low end before the distortion. Raise it for a tight, percussive chug; lower it for a big, loose bottom.",
  "It sets the first coupling capacitor's high-pass. Bass that never reaches the clipping stages cannot turn into low-frequency mush, so a low-tuned palm mute stays defined. That is why a high-pass before the gain is better than cutting bass after it. It is the same idea as the screamer-in-front trick.")
k("noise_gate", "The amp's built-in gate: silences hiss and hum between notes. 0 is off.",
  "Raise it until the noise stops when you mute the strings, and no further, or note tails will be cut. For a separate gate in front of the amp, use the GATE pedal.")
k("gate_release", "How quickly the gate closes after you stop playing (ms).",
  "Short (10 to 50 ms) gives choppy, staccato stops for metal; long (200 ms and up) lets chords ring out naturally.")
k("gate_hold", "How long the gate waits after the signal drops before it starts closing (ms).",
  "A little hold stops the gate fluttering on slowly decaying notes.")
k("tube_model", "The kind of clipping: Triode (a real 12AX7) or Soft clip (smooth and symmetrical).",
  "Triode uses the tube's real curve, computed from Koren's equations with its plate load and grid current. It is lopsided: hard on one side, soft on the other, which gives even harmonics and a rawer edge. Soft clip is a tanh curve: smooth, symmetrical and more modern-sounding.")

# ── TONE STACK ──
k("tone_stack", "The tone stack's type: Interacting (a real amp's passive network) or Shelves (independent EQ bands).",
  "In the Interacting type, BASS, MIDDLE and TREBLE are parts of one circuit and affect each other, as in a real amp. Shelves behave like a mixing desk's EQ: each knob does only its own band.")
k("stack_model", "Which amp's tone circuit to use: Bassman, JCM800, Rectifier, Twin, AC30, Princeton or Deluxe.",
  "Each uses that circuit's published resistor and capacitor values. The Fender types scoop the mids at noon. The Marshall type keeps more mid and has the famous treble/bass interplay. Each type responds differently to the same knob positions, so try the circuit before reaching for the EQ.")
k("bass", "The low end.", "In the interacting stack, BASS does little when TREBLE is low, as on a real amp. Too much bass in front of a high-gain power amp makes palm mutes boom and blur.")
k("mid", "The middle: the body and presence of the guitar in a band.",
  "Cutting it gives the scooped metal sound, which is impressive alone but disappears in a mix. Raising it helps a guitar cut through. In the Fender circuits, MIDDLE also sets the overall level of the stack.")
k("treble", "Brightness and pick attack.", "In the interacting stack, TREBLE also changes how much BASS and MIDDLE do. If your bass knob seems dead, check the treble.")
k("scoop", "Takes out the middle: the classic metal 'V' curve.", "A broad mid cut after the tone stack, independent of the circuit chosen.")
k("cut", "Trims low end after the tone stack.", "Unlike TIGHT, this acts after the distortion: it makes a boomy sound quieter in the lows, not tighter.")
k("bass_taper", "How the BASS knob's effect is spread over its travel.", "Real amps use log-taper pots, so most of the change happens in one part of the rotation. This sets how steep that taper is.")
k("stack_c1", "The tone stack's treble capacitor, relative to stock.", "From 0.25 to 4 times the stock value (1.0 = stock). Larger means more treble passes and the treble control reaches lower.")
k("stack_c2", "The tone stack's bass capacitor, relative to stock.", "Larger means more and deeper bass; the mid scoop also moves down.")
k("stack_c3", "The tone stack's mid capacitor, relative to stock.", "It moves where the mid control acts.")
k("stack_r4", "The slope resistor, relative to stock.", "It sets the overall shape and the depth of the mid scoop. A smaller value gives more mids and less loss through the stack.")

# ── POWER AMP ──
k("master", "How hard the power tubes are driven. Higher gives more power-tube crunch, compression and bloom.",
  "With MASTER low, the preamp does all the distortion and the sound is tight and defined. With it high, the power tubes saturate too, which feels thicker and more alive under the pick. Most vintage amps had no master volume: they were run with the power amp cranked.")
k("sag", "The power supply dipping on loud notes: a softer, spongier, compressed feel.",
  "Raising it adds series resistance to the supply, so B+ falls when the amp draws current and recovers afterwards. At 1 with a tube rectifier, B+ drops about 20 % at full power (about 1.5 to 2 dB less headroom). Keep it low for tight metal; raise it for blues and vintage rock bloom.")
k("neg_feedback", "Negative feedback: higher is tighter, cleaner and flatter; lower is looser, rawer and more aggressive.",
  "Part of the speaker output is fed back to the phase inverter. More feedback reduces distortion, lowers the output impedance (which tightens the speaker's low end) and flattens the speaker's impedance curve. Vox AC30-style amps use no feedback; Fender-style amps use a lot.")
k("power_scale", "WATTS: the size of the amp. Lower behaves like a small amp turned up: it breaks up sooner.",
  "It scales the power amp's headroom. A 15 W amp at the same volume as a 100 W amp is pushed much harder into compression.")
k("presence", "Upper treble bite and clarity from the power amp.",
  "It removes upper frequencies from the feedback loop, so those frequencies get the power amp's full gain. That is why it sounds more 'open' than TREBLE. Where it acts is set by PRES Hz.")
k("resonance", "RESONANCE (DEPTH): low-end thump from the power amp, for bigger palm mutes.",
  "It works like PRESENCE, but for the lows: it removes bass from the feedback loop, so the speaker's resonance bump comes through. Around 5 to 6 gives a modern punch; at the top it booms.")
k("tube_type", "The power tubes: 6L6, EL34, KT88, 6V6 or EL84.",
  "6L6: American, clean and big low end (Fender, Mesa). EL34: British, aggressive mids (Marshall). KT88: huge headroom, very tight lows. 6V6: small and sweet, breaks up early (Deluxe, Princeton). EL84: chimey and compressed (Vox, small Marshalls). Each has its own measured plate-current shape.")
k("aa_mode", "ANTI-ALIAS quality: HQ gives the cleanest top end; Fast uses about half the CPU.",
  "It chooses the oversampling and filtering of the distortion stages. The difference is heard mainly on very high gain with bright settings, as a faint grainy 'fizz'. See the Anti-aliasing chapter.")

# ── PREAMP+ (FEEL, NOISE) ──
k("input_trim", "Matches the amp to your pickups' output (dB).",
  "Hot humbuckers: lower it so the amp responds as designed. Weak single coils: raise it. The rest of the amp is calibrated for an average passive pickup.")
k("bloom", "BLOCKING: hard hits briefly lower the tubes' gain, so a palm mute stops dead and the next starts clean. It keeps a fast chug tight. 0.8 is a real amp.",
  "When a grid is driven positive it conducts and charges the coupling capacitor in front of it. That shifts the stage's bias for a moment, so the gain drops and then recovers with the cap's time constant. A little of this is musical. A lot is the 'farting out' of an overdriven amp: notes choking and fizzing after the attack.")
k("cf_comp", "A gentle squeeze from the preamp, like a real amp's touch.", "A cathode-follower style compression between the preamp and the tone stack.")
k("pick", "How much the pick's attack comes through: up is sharper, down is softer.", "It shapes the transient before the gain stages.")
k("clarity", "Keeps chords clear at high gain.", "It reduces the intermodulation 'mud' when several strings distort together.")
k("hum", "Mains hum from the power supply (needs NOISE on).", "50 or 60 Hz with its harmonics, as in a real amp.")
k("mains", "The hum's frequency: 60 Hz (Americas) or 50 Hz (Europe and most of the world).", "")
k("hiss", "Tube hiss (needs NOISE on).", "The thermal and shot noise of the input stages, amplified by the gain like the real thing.")
k("hiss_color", "The hiss's colour, from dark to bright: brown, pink (a real tube, the default), white, blue, violet.", "The noise's spectral slope.")

# ── SUPPLY ──
k("power_model", "Classic (a simpler power amp) or Physical (the full circuit model). Physical sounds more real and uses a little more CPU.",
  "Physical models the phase inverter, grid coupling caps, tube laws, screen supply, output transformer, speaker load and feedback (see the Power amp chapter).")
k("power_bias", "The power tubes' bias: hot is warmer with earlier breakup; cold is cleaner, with crossover grit at low levels.",
  "In a class AB push-pull stage each tube handles half the wave. A cold bias leaves a gap where neither conducts, so quiet notes get a slight 'crossover' distortion.")
k("bplus_time", "How fast the supply recovers after a loud note (ms).",
  "The filter capacitor's time constant. Short gives a quick, bouncy feel; long gives a slow, breathing compression that follows the phrasing.")
k("rectifier", "Silicon (tight and fast) or Tube (sag and bloom).", "A tube rectifier (GZ34, 5U4) has internal resistance, so the voltage drops under load.")
k("power_mode", "How the power section runs: AB Fixed, AB Cathode or A Cathode.",
  "AB Fixed: big, tight high-power amps (Marshall, Mesa). AB Cathode: self-biased, a little softer (many small amps). A Cathode: class A, one tube always conducting: chimey and compressed (AC30-style).")
k("bias_x", "BIAS X: how much the power tubes' bias shifts when pushed hard: the 'farting out' of a cranked amp.",
  "Grid current charges the power-grid coupling capacitors on hard hits, temporarily moving the bias colder and opening a crossover gap. 0 = none.")
k("ripple", "Supply ripple under the notes, like an old amp.", "The 100 or 120 Hz ripple of the rectified supply, scaled by the load current, modulating the power stage.")
k("buzz", "Rectifier buzz (needs NOISE on).", "")
k("variac", "The mains voltage: below 1 gives the 'brown', saggy sound of a lowered-voltage amp.",
  "It scales all supply voltages. Lower voltage means less headroom, earlier and softer clipping and more sag: the trick behind famous 70s and 80s rock tones.")
k("triode", "Runs the power tubes in triode mode: less power, smoother.", "Like the half-power switch on many amps: more even harmonics, less of the pentode's edge.")

# ── OUTPUT ──
k("damping", "How tightly the amp controls the speaker. More gives tighter, drier lows.", "The damping factor: the ratio of the speaker's impedance to the amp's output impedance. Low damping lets the speaker's resonance ring.")
k("pwr_hard", "How hard the power tubes clip: higher is a harder edge.", "The knee of the power stage's saturation.")
k("pi_balance", "Imbalance in the phase inverter: adds even harmonics and a rawer edge.", "A real long-tail pair is never perfectly balanced. The mismatch lets even harmonics through the push-pull stage, which would otherwise cancel them.")
k("xfmr_drive", "Output transformer saturation: thicker, compressed lows when pushed.", "The core saturates on large low-frequency currents (below about 100 Hz), so it adds harmonics and compression mainly in the bass.")
k("xfmr_low", "Where the output transformer loses the deepest lows (Hz).", "Set by the primary inductance.")
k("xfmr_high", "Where the output transformer rolls off the top (Hz).", "Set by the leakage inductance and winding capacitance.")
k("xfmr_q", "The transformer's resonance at its top roll-off.", "Higher gives a small peak before the roll-off.")
k("pi_hz", "The phase inverter's upper bandwidth (Hz).", "")
k("pres_hz", "Where PRESENCE acts (Hz).", "Lower gives a broader, more 'upper-mid' presence; higher is pure sizzle.")
k("pres_post", "Extra presence after the power amp (dB).", "A plain EQ boost, outside the feedback loop.")
k("res_post", "Extra low punch after the power amp (dB).", "A plain EQ boost, outside the feedback loop.")
k("spk_load", "How much the speaker's impedance curve shapes the power amp.",
  "A tube power amp has a high output impedance, so its output follows the speaker's impedance: a bump at the speaker's resonance (bass) and a rise at high frequencies (treble). This is a large part of what makes a tube amp into a real cabinet sound different from an amp into a load box.")
k("spk_imp", "Speaker impedance against the amp's output (mismatch).", "Like plugging a 16 Ω cab into an 8 Ω output: it changes power, damping and distortion.")
k("noise_floor", "The amp's background noise floor (needs NOISE on).", "")

# ── VOICING ──
k("stage_voice", "VOICED: uses the detailed preamp with real stage parts.", "The “Inspired by” presets switch it on.")
k("gain_pos", "Where the GAIN pot sits in the chain of stages.", "Early (0) means the pot controls how hard the first stage is hit; later positions keep the first stage clean and push the later ones.")
k("in_gain", "The first stage's gain.", "")
k("stage_gain", "The gain of the later stages.", "")
k("stage_invert", "The stages flip the signal, as real tubes do.", "Each triode stage inverts. Since its clipping is lopsided, the order of inversions decides which half of the wave each stage clips: this changes the harmonic balance.")
k("gain_split", "How the total gain is shared between the stages.", "Front-loaded gives a raw, open distortion; spread out gives a smoother, more compressed one.")
k("clean_headroom", "How loud the clean stage gets before it breaks up.", "")
k("post_gain", "Gain after the tone stack.", "")
k("stack_pos", "Where the tone stack sits between the stages.", "Before the last stages (as in a Marshall) the tone controls change what distorts. After them (as in many modern amps) they shape a finished distortion.")

# ── STAGES ──
k("last_bias", "The last stage's resting point: its clipping shape.", "")
k("miller_hz", "The top-end roll-off of each tube stage (Hz).", "A triode's grid-to-plate capacitance is multiplied by the stage's gain (the Miller effect), which forms a low-pass with the source resistance. It is one reason a tube distortion is smoother than a transistor one.")
k("last_miller_hz", "The last stage's top-end roll-off (Hz).", "")
k("cath_hz", "Where the cathode bypass capacitor boosts (Hz): low is fatter, high is tighter.", "A bypass capacitor across the cathode resistor raises the gain above its corner frequency. Small caps boost only the treble: a tight, bright stage.")
k("cath_db", "How much the cathode cap boosts (dB).", "")
k("bleed_hz", "A treble bleed between stages (Hz).", "")
k("bleed_db", "How much treble bleeds through (dB).", "")
k("pot_bright_hz", "The gain pot's bright cap (Hz).", "")
k("pot_lp_hz", "The gain pot's top-end loss (Hz).", "")

# ── GUITAR ──
k("cable_pf", "Your cable's capacitance: more pF means a longer, darker cable. 0 = off.", "A typical cable is about 100 pF per metre. The cable's capacitance and the pickup's inductance form a resonance (see the Guitar & cable chapter).")
k("pickup_h", "The pickup's inductance (henries): single coils are low, humbuckers high.", "Typical values: Strat single coil about 2 to 3 H, PAF humbucker about 4 to 5 H, hot humbucker 7 H and up.")
k("load_k", "The amp's input load on the pickup (kilohms).", "A higher load keeps the resonance peak sharp and bright; a lower load damps it.")

# ── CABINET ──
k("cab_on", "Switches the speaker cabinet and microphone on or off.", "Turn it off only if you play through a real guitar cabinet, or load your own impulse responses elsewhere.")
k("cab_enclosure", "The box: 1x12, 2x12, 4x12, open back, 8x10 bass, 4x12 Big, 1x12 open, 4x10 open.",
  "It sets how many cones there are and where, the baffle size, and whether the back is closed (a tight resonance, more low thump) or open (rear-wave cancellation: less bass, more air).")
k("cab_speaker", "The speaker type. Each has its own mids, breakup and top end.",
  "Each voicing is a resonance, cone-breakup peaks and an inductive roll-off, fitted to the published response curve of its class. They are typical of the type, not measurements of one product.")
k("mic_type", "The microphone: dynamic (punchy), large dynamic, ribbon (smooth and dark) or condenser (detailed).", "")
k("mic_pos", "Where the mic points on the speaker: centre is bright and aggressive, edge is darker and rounder.",
  "Off-axis, a cone's high frequencies fall away by the piston law 2J₁(x)/x. The dust cap at the centre adds a presence peak.")
k("mic_dist", "Mic distance (cm): close gives more bass and bite; far gives more room and less bass.",
  "Directional mics boost bass near a source (the proximity effect). Moving the mic also moves the comb filter between the cones.")
k("mic_angle", "Turning the mic off-axis (degrees) softens the top end.", "")
k("room", "How much of the room the mics hear.", "")
k("width", "Stereo width of the cabinet's output.", "")
k("mic2_mode", "A second microphone: Off, Blend (mixed with mic 1) or Stereo (one mic on each side).", "")
k("mic2_type", "The second mic's type.", "")
k("mic2_level", "The second mic's level.", "")
k("mic2_dist", "The second mic's distance (cm).", "")
k("mic2_angle", "The second mic's angle (degrees).", "")
k("low_cut", "Removes rumble below this frequency (Hz). Raise it to tighten the low end in a mix.", "")
k("high_cut", "Removes fizz above this frequency (Hz). Lower it if the distortion sounds harsh.", "")
k("fx_order", "Whether the pedals after the amp go before the cabinet (Pre-Cab, like an effects loop) or after it (Post-Cab, like a studio rack).", "")
k("output_vol", "The final output level.", "")

# ── CAB+ ──
k("cab_mode", "Model (the built-in cabinet), IR (your own impulse responses) or Both blended.", "")
k("ir_blend", "Blend between the two IR files A and B.", "")
k("ir_mix", "Blend between the model and the IR files.", "")
k("mic1_flip", "Flips mic 1's polarity.", "Fixes a thin-sounding two-mic blend.")
k("mic2_flip", "Flips mic 2's polarity.", "")
k("mic_align", "Lines the two mics up in time, so they never cancel.", "")
k("mic2_delay", "Delays mic 2 slightly (ms), for a phase colour.", "Each 0.1 ms moves the comb notches. Engineers do this by moving the mic.")
k("mic1_pan", "Where mic 1 sits left to right.", "")
k("mic2_pan", "Where mic 2 sits left to right.", "")
k("spk_comp", "The speaker compressing when played loud.", "")
k("low_shift", "Moves the speaker's low resonance: more or less thump.", "")
k("high_shift", "Moves the speaker's top-end peaks.", "")
k("air", "The air in front of the speaker.", "")
k("room_size", "The size of the room the mics are in.", "")
k("spk_drive", "The speaker breaking up when pushed.", "")
k("thump", "The cabinet's low-end punch: great for palm mutes.", "")
k("box_res", "The cabinet's own resonance.", "")
k("load_fc", "The speaker resonance the power amp feels.", "")
k("panel", "The cabinet's panels vibrating.", "")

# (2026-12-16) keys added 12-15 / 12-16; each is 0 = as before, so old presets sound the same
k("pre_tube", "The preamp valve type: 12AX7 (the default every preset was made with), 12AT7, 12AU7 or ECC88.", "Lower-gain valves clip later and more cleanly: a 12AT7 or 12AU7 in place of the 12AX7 is the classic way to tame a hot channel.")
k("stack_morph", "Blends the tone stack's circuit toward the one picked in MORPH TO (0 = only CIRCUIT).", "Each circuit's component values are blended, so in between you get a real, in-between tone stack rather than a mix of two outputs.")
k("stack_to", "The tone stack circuit MORPH blends toward.")
k("treb_taper", "How the TREBLE knob spreads over its travel (1 = the audio-taper pot of real amps).")
k("stage_hp", "The lowest the later preamp stages let through, in Hz (0 = the model's own: 25 Hz bass, 35 Hz the rest).", "Only acts while TIGHT is low: above about 4.7 TIGHT sets the later stages itself.")
k("xfmr_hyst", "Hysteresis of the output transformer core: a little extra grit and low-end smear when the power amp is pushed (0 = none).")
k("pwr_se", "Turns the push-pull power stage smoothly into a single-ended one, one tube alone as in a Fender Champ, Vox AC4 or Gibson GA-5: even harmonics, and one side of the wave clips before the other. 0 = push-pull (as before), 1 = fully single-ended; every value between is a blend.")
k("small_tri", "Turns the power tubes smoothly into a small dual triode (12AU7 / 12BH7 in push-pull, the power stage of 1-5 W amps such as the Blackstar HT-1 and HT-5): lower gain, an earlier and softer break-up, less power. Any value between 0 (off) and 1 (all triode) is a real blend.")
k("load_q", "How sharp the speaker's resonance peak is in the power amp's load. 0 = the default (Q 1.3); turn left for a broader peak (down to Q 0.33), right for a sharper one (up to Q 5.2). It turns smoothly through 0.")
