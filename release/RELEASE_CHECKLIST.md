# Release checklist (draft)

Status key: [x] done, [~] started, [ ] to do.

## Sound
- [x] 23 amp presets: 12 fitted earlier, 11 fitted to captures on 2026-11-29
- [x] SUPER amps (9 installed): AC30, Bassman 50, Bassman tweed (estimated), EVH 5150 red, EVH Stealth, EVH 5150 III LBX-S, Deluxe Reverb, Dual Rectifier, JCM800
- [x] SUPER cab speakers: Mesa 4x12 V30, Marshall 1960TV Greenback, Twin 2x12 open back
- [x] SUPER refits (2026-11-30, `tests/tools/fit_super2.py`): CMA-ES, the AUDIBLE loss (what can be heard: bands by loudness, no
      >12 kHz, harmonics floored at -60 dB), more of the power amp in the build, the VOICED PREAMP (stage_voice), and JOINT amp +
      cabinet fits (0.5 amp alone + 0.5 capture through a real IR vs our amp through our cabinet, the power amp loaded by that
      cabinet's speaker). Log `data/super2/queue.log`; `tests/tools/compare_supers.py`; installed only what beats the old one on
      held-out captures (old SUPER and cabinet folders backed up in `data/super2/installed_backup_2026-11-30/`). Held-out audible loss:
      Dual Rectifier 5.62 -> 4.12 (joint), JCM800 5.87 -> 4.45 (joint), Deluxe 8.09 -> 5.61 (classic refit), EVH LBX-S 5.98 -> 3.24
      (voiced), EVH Stealth 6.51 -> 5.11 (voiced). Not refitted yet: EVH 5150 50W (red), Bassman 50, Bassman 5F6-A, AC30
- [x] Joint cabinet presets: "Mesa Rectifier 4x12 V30 (joint fit, Dual Rectifier)", "Marshall 1960A 4x12 G12M Greenback (joint fit,
      JCM800)"; the amp SUPER names its partner in "cabinet_pair". The fitted sound needs both: the load lives in the cabinet preset
- [x] New cabinet control LOAD Fc (`load_fc`, CAB+ page): the speaker-in-box resonance the power amp sees, x the old estimate (1 = as
      before; every older preset bit-identical: golden 66/66, preset_check 38/38). The Dual Rectifier pair fitted 1.29 (~106 Hz)
- [x] Dead SUPER knobs: `tests/tools/super_check.py` sweeps every knob; `tests/tools/unflatten_knobs.py` wires a knob the captures cannot
      pin 1:1 to the amp's own control when the loss allows (Deluxe BASS; EVH LBX-S PRESENCE, RESONANCE; Stealth PRESENCE, DEPTH).
      Every knob of the six refitted SUPERs now changes the sound (super_check); the LBX-S PRESENCE, weak until then, acts since PRES POST
- [x] THE TOP END (2026-11-30 afternoon). Found: every high-gain fit runs our power amp SATURATED (with the voiced preamp's output it only
      leaves saturation below MASTER ~0.6), so PRESENCE (it works through the NFB) did nothing (LBX-S -42 dB end to end) and TREBLE was
      squashed: hence presence / treble / master pinned. Real clipped waves have sharp edges with a spike; ours were rounded by the same
      plate low-pass after the LAST stage as between the others and two 16 kHz corners in the power amp. New amp keys (defaults = the old
      amp: golden 66/66, every installed preset bit-identical in both cores, plain-x64 core 0 unguarded AVX): LAST MILLER
      (`last_miller_hz`), XFMR Q (`xfmr_q`, the transformer's leakage resonance), PI Hz (`pi_hz`), PRES Hz (`pres_hz`), XFMR HIGH up to
      40 kHz, PRES POST / DEPTH POST (`pres_post` / `res_post`: the part of presence / depth still heard when the power amp is saturated,
      base-rate shelves), STACK POS + POST GAIN (`stack_pos`, `post_gain`: the voiced preamp's last stages after the tone stack; tried,
      not used: the fits still saturated the power amp). Fitter: MASTER on a log scale, DRIVE from 0.01, spec "hf" / "post_tone".
      Refits installed (held-out audible loss, old -> new): Dual Rectifier amp alone 4.12 -> 3.97 (through the cabinet 5.31 -> 5.28; treble
      unpinned); JCM800 amp alone 4.45 -> 4.38 (cabinet 5.56 -> 5.58: a tie; treble and presence unpinned); EVH LBX-S 3.24 -> 3.03 (PRESENCE
      now acts: -0.3 dB end to end instead of -42); EVH Stealth 5.11 -> 5.14 (a tie on its 3 held-out captures, train 3.81 -> 3.40; PRESENCE
      -25.5 -> -6.0 dB and DEPTH -24.9 -> -7.8 dB end to end: every knob acts). Old files backed up in
      `data/super2/installed_backup_2026-11-30b/`. CPU through lepp_amp.dll (`data/super2/cpu_topend.txt`, 5 interleaved rounds): every
      change is within this laptop's noise (Rectifier 7.01 -> 6.80 % of a core, JCM800 6.13 -> 6.33, LBX-S 6.70 -> 6.54, Stealth 6.67 ->
      6.38); the new keys are coefficients worked out once, the two POST shelves one biquad each at 48 kHz. preset_check 38/38 ok
- [~] Blind A/B listening test: kit built in `demo/ab_kit` (12 pairs, 4 amps, the first SUPERs); new kit `demo/ab_kit2` for the
      refits (20 pairs, 5 amps, 6 of them amp + cabinet pairs; README.txt); `demo/ab_kit3` for the presets after the top-end work
      (18 pairs, 4 amps, 6 amp + cabinet pairs, every setting held out of the fit); needs 5+ players, at least 10 pairs each
- [x] CPU of the refits (`data/super2/cpu_final.txt`, idle, 5 interleaved rounds): the new presets cost less than the old ones
      (Dual Rectifier 8.06 -> 6.39 % of a core, LBX-S 7.79 -> 6.68); the plain-x64 core has no unguarded AVX (isa_scan on its .obj)
- [ ] Factory rigs made by a player (genre sets: clean, blues, rock, metal, djent)

## Names and legal
- [ ] Rename every preset "<style name> (inspired by <amp>)"
- [ ] No logos, faceplates or look-alike graphics of real brands; no brand names in the plugin's own name
- [ ] Trademark notice in the manual, the installer and the About box (text: MANUAL_DRAFT.md section 8)
- [ ] Never ship: NAM captures, IRs, `data/amps`, `data/cabs`, `data/irs`, or the fitting tools. Ship only our own preset files
      and speaker files (numbers of our engine).
- [ ] Short legal review: the T3K licence (fitting allowed, no redistribution of the captures), trademark use, the EULA

## Product
- [ ] VST3 build target: there is no VST3 bundle in the build yet (the amp, pedals and UI are DLLs and an exe)
- [ ] macOS / AU (decide: Windows only at launch?)
- [ ] Installer: `release/installer_draft.iss` (Inno Setup); code signing certificate
- [ ] Licensing / copy protection (decide: own key system or a service such as iLok or a store's own)
- [ ] Trial mode (e.g. full features, 14 days, or a free version with 2 amps + drums)
- [ ] DAW tests: Reaper, Cubase, Ableton, Studio One, FL Studio, Bitwig
- [x] Save/restore of the chosen SUPER preset in the host's session (2026-12-04: super_amp, super_knobs, super_cab, cab_rate are settings keys; presets are .ini)
- [ ] Manual (draft: MANUAL_DRAFT.md), demo videos, website, store page

## Known issues
- [x] Voiced preamp now beats the classic one on held-out captures (Rectifier 4.38 vs 4.94, JCM800 4.51 vs 5.39, LBX-S 3.24 vs 4.76);
      not on the Deluxe (6 captures: the voiced and the joint fits overfit, the classic refit was kept)
- [~] The fits pinned PRESENCE / TREBLE / MASTER: the top end is fixed (see THE TOP END above; treble no longer pinned, PRESENCE acts on
      the LBX-S and Stealth), but every high-gain fit still prefers a heavily saturated power amp (MASTER 6-10, NFB near 1, the LBX-S
      in_gain / stage_gain at their range ends). Open question: are the captured amps' power stages really that driven (the LBX-S is a
      15 W EL84 amp, fitted with 6L6 tubes), or does the preamp still lack something the saturated power amp supplies
- [x] LOW GAIN (2026-12-01): cause found: the first stage (before the GAIN pot) is driven hard by every fit, so it clips at every GAIN
      (Rectifier GAIN 1: H3 -24 dB ours vs -37 real). GAIN now drives three curves (drive, IN GAIN, STAGE GAIN). Installed: Dual Rectifier
      v10 (held-out 4.62 -> 4.19, amp alone 3.97 -> 3.51, through the cabinet 5.27 -> 4.86, GAIN 1 8.77 -> 7.97) and JCM800 v7 (4.98 -> 4.79,
      cabinet 5.58 -> 5.26). New keys, off by default (golden 66/66 bit-identical): GAIN SPLIT (`gain_split`, part of the pot's cut before the
      first stage; tried, a tie on the JCM800) and CLEAN HEADROOM (`clean_headroom`, the PREAMP-off clean stage's soft limit, 1.5 = as
      before; for clean amps). Speakers V30 / Greenback refit to 13 kHz on all 4 cones (data/super2/spk13k): not installed (no gain in the pair).
      Still open: GAIN 1-2 remain the worst captures (7-9)
      LOW END (12-01 afternoon): a SUPER knob curve can carry "low": a correction at GAIN 0/1/2, gone at 3 (the curve from 3 up untouched).
      tests/tools/fit_lowgain.py fits only that. Installed: Rectifier G1 7.98 -> 6.97, G2 5.82 -> 5.63; JCM800 G1 8.20 -> 6.50, G1.5 7.60 -> 6.60,
      G2 7.08 -> 5.54, G2.5 6.83 -> 5.94; every capture from GAIN 3 up identical. Rectifier has no held-out capture under GAIN 3 (2 used).
      super_check replays the curve without "low" (Python Model): the low end is not covered by it.
- [x] SUPERS CLOSED (2026-12-01): 9 SUPERs, held-out 3.0-6.2 (LBX-S 3.03, Rectifier 4.19, JCM800 4.79, EVH 5150 4.84, Stealth 5.14,
      Bassman 50 5.37, Deluxe 5.61, AC30 6.20) except Bassman 5F6-A (~8, only 5 captures: needs more captures, not more fitting).
      No more refits planned; reopen only for a new capture pack or a listening complaint.
- [ ] (old note) Low-gain captures fit worst (Rectifier GAIN 1, JCM800 G1-G2): each alone fits well (Rectifier GAIN 1 9.2 -> 4.4, MAX 5.9 -> 2.3),
      so one GAIN -> drive curve cannot span clean and saturated; the real GAIN pot does more than attenuate
- [ ] Drums go silent when the whole amp is switched off
- [ ] EVH 5150 (red): HIGH / MID / RESONANCE barely act; refit did not fix it (the captures barely vary those knobs); kept the first fit
      (not refitted on 2026-11-30; unflatten_knobs.py could wire them 1:1)
- [ ] Our CUT knob is a low shelf (cuts lows); a Vox-style CUT needs a high-cut
- [ ] Regression golden file not re-saved since the drums were added
- [~] PRESET RULES (2026-12-01): RIG (setup) presets restore everything (amp, cabinet, pedals, board, order); AMP / CABINET presets change
      only their part; PEDALS presets now hold only their own pedals (on the board and switched on when stored; none on = the whole board)
      and loading one adds missing ones to the board and sets them, leaving every other pedal, the order and the board as they were
      (old PEDALS presets: their switched-on pedals). SUPERs lock the amp and cabinet ranges. Built; NOT yet tried in the plugin UI.
- [~] DRUMS (2026-12-01): STEPS/BEAT (`drums_div` 1-4) and REVS (`drums_revs`: take-off, idle, sudden rev jumps) appended after the
      drums (old kits unchanged). No knobs for them on the drum screen yet (set by kit presets). Fixed: the amp's 8 s idle skip silenced the
      drums and looper with no guitar playing. Kits: "Inspired by Hot for Teacher intro (loop)" (9 triplet steps at 256, measured 12.79
      steps/s), "Engine take-off (inspired by Hot for Teacher)". Renders in data/drum_renders; not listened to yet.

## NOT FOR THE VST3 (development only)
- [ ] **RPM pedal** (`rpm`, shown as "RPM (DEV)"): VOLUME and MULT for the DRUMS pedal, glued just before DRUMS on the board
      (AmpEffect::glueRpm). Made for a mini-jack expression pedal on MULT. Remove from the VST3 build's pedal list
      (LeppPedalsBuiltin.cpp `p_rpm`, the `kAll` entry, slot SRpm) or hide it there.

## 2026-12-01 late
- [x] ENGINE pedal (AmpEngine.h): 16 knobs; runs at 96 kHz (rateNeed >= 88.2 kHz); not yet listened to by the owner.
- [x] DRUMS: runs at 96 kHz; JINGLE kind (sleigh bells); RPM MULT/VOL inputs.
- [ ] New amp_bench golden needed: the pedal list grew (engine, rpm), the old golden is "shorter".
