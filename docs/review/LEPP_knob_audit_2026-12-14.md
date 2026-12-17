# LEPP knob audit: where no sound comes out, and what to improve (2026-12-14)

Every control of the amp, the cabinet and all 58 pedals was turned from its lowest to its highest value on a guitar-like take and measured.

- **Amp and cabinet:** `tests/tools/knob_audit.py`, 25 steps per knob, on a clean amp, a high-gain amp and the setting a knob needs to act (for example MIC 2 on for the mic 2 knobs).
- **Pedals:** `tests/tools/pedal_knob_audit.py`, each control at its lowest and its highest value, with the pedal on and the rest at defaults.

What the flags mean:

- **DEAD:** under 0.3 dB change (amp) or 0.5 dB (pedals) everywhere tried.
- **FLAT:** a long stretch of the travel does nothing.
- **JUMP:** the sound jumps between two neighbouring positions.

The papers cross-check uses `reports/Amp and cabinet modelling papers.md` and the 2026-12-11 architecture review.

---

## 1. Where no sound comes out (or nothing changes)

### 1a. Real problems: fix these

| # | Where | What happens | Likely cause | Fix |
|---|---|---|---|---|
| 1 | **DRUMS** pedal | Silent when switched on, even with the transport running. | The default kit is empty (every slot has 0 hits, metronome off). The screen says "empty: zoom to add". | Ship a default groove (kick on 1 and 3, snare on 2 and 4, closed hat on eighths) and the metronome on. A pedal you switch on must make a sound. |
| 2 | Amp **SAG** | 0.2 dB clean, 0.5 dB high gain over the whole knob. | The droop is real but too small, and it barely affects how hard picking compresses. | Scale the supply resistance so that SAG 10 with a tube rectifier drops B+ by 15–25 % on a hard chord: a 2–4 dB squeeze with a 30–80 ms recovery. Then check with `amp_touch.py`. |
| 3 | Amp **B+ TIME** (`bplus_time`) | Dead (0.1–0.2 dB). | It only changes how fast a droop that is already tiny happens. | It comes back to life once #2 is fixed. Measure it with a step burst, not a steady take. |
| 4 | Amp **RIPPLE** | Dead (≤ 0.14 dB). | The ripple is too small to modulate the output stage. | Make it audible as a 100/120 Hz intermodulation (1–3 % depth at full) when the supply is loaded. |
| 5 | Amp **GAIN SPLIT** (`gain_split`) | Dead even with the voiced preamp on. | The split is probably renormalised away. | Find where the total gain is rescaled after the split, or remove the knob. |
| 6 | Amp **CLEAN HEADROOM** (`clean_headroom`) | Dead even with the preamp bypassed. | The path it scales is not reached, or is normalised. | Trace it. If it can't act, hide it. |
| 7 | Amp **GATE REL / GATE HOLD** | Dead on a held take (0.2 dB at most). | They only matter as a note dies. The test plays notes, not gaps, and the gate never closes. | Probably fine. Confirm with a take that has gaps; if still dead, fix the release law. |
| 8 | Amp **POWER SCALE** (WATTS) | Flat over 46 % of its travel. | A clamp, or a log taper that crowds one end. | Re-map the taper so each tenth of the knob changes something. |
| 9 | Amp **BIAS X** | Flat over 46 % of its travel (alive at high gain). | Excursion only starts above a threshold. | Re-map the taper so the threshold sits near 20 % of the knob. |
| 10 | Amp **POWER MODE** | Flat over 50 %. | A selector with whole-number positions shown as a knob. | Show it as a switch (class AB / cathode / class A). |
| 11 | Amp **HIGH CUT** | Flat over 42 % of its travel. | Above the speaker's own roll-off, the knob has little left to cut. | Limit the range to 2–8 kHz, or remap it. |
| 12 | Amp **GATE** knob | Flat over 62 %, then jumps 17–23 dB near the top. | The threshold law is far too steep at the end. | Map it in dB (−90 to −30 dBFS, linear in dB). |
| 13 | Amp **ROOM** | Only 0.4 dB at defaults. | The room is mixed very low with the close mic. | Since the 12-11 fix, ROOM MIC m (`room_ref`) is how much room you hear, so give ROOM a stronger range, or say on the knob that it's the room size. |
| 14 | **DELAY** TONE | 1.4 dB even with full mix and feedback (the first test said DEAD). | A gentle shelf, not a filter. | A real low-pass in the feedback loop (1–10 kHz), so each repeat gets darker. |
| 15 | **DIST** MID Hz | Dead when MID is at 0, only 1 dB at full MID. | The mid band is narrow and shallow. | Widen the mid boost/cut to ±12 dB and grey MID Hz out when MID is 0. |
| 16 | **CHORUS** MODE | Barely changes (1.5 dB with full mix). | The two modes are too close. | Make the second mode clearly different (more voices, wider), or merge it into VOICES. |
| 17 | **SNOWFALL** STEP ms | Dead on this take. | It only acts on a note held long enough. | Probably fine. Check it with a sustained note. |
| 18 | **ROTARY** RAMP s | Dead. | It only acts when the speed changes. | Fine (by design). Test it with a speed change. |

### 1b. Silent by design: no fix needed, but make it obvious

| Where | Why it's silent | Suggestion |
|---|---|---|
| Every LEVEL / VOLUME knob at 0 | Level 0 is silence. | Fine. |
| TUNER | The output is muted while tuning (OUTPUT knob). | Show "MUTED" on the pedal when output is 0. |
| LOOPER | Nothing until you record. | Fine. Show "press to record". |
| GATE pedal | The test take is loud, so the gate never closes. | Fine. |
| RPM | A control for the other self-playing pedals; it makes no sound itself. | Make the label say "controls DRUMS / ENGINE / RAIN". |
| HUM, HISS, HISS COLOR, BUZZ, MAINS, NOISE FLOOR | The NOISE section lever is OFF by default, and the screen greys them. | Fine, but the audit should test them with `sec_noise=1`. |
| MIC 2 knobs, PRES POST, RES POST, voicing knobs | They act only when their switch is on. Measured alive there (2–15 dB). | Fine. |

---

## 2. Knob by knob: range today, and where it should be

Range is the largest change in the sound (dB, worst third-octave or level) across the whole knob. **Target** is what a pro unit gives.

### Amp head

| Knob | Clean / high gain | Verdict | Target |
|---|---|---|---|
| GAIN | 9.5 / 11.7 | Good | — |
| BASS | 3.8 / 2.3 | Too weak | 8–15 dB. A real FMV stack swings the bass about 15 dB clean. Check the stack's loading. |
| MIDDLE | 3.1 / 2.9 | Too weak | 8–12 dB |
| TREBLE | 6.8 / 5.1 | OK-ish | 10–15 dB |
| SCOOP | 3.9 / 3.4 | OK | — |
| CUT | 11.7 / 12.3 | Good | — |
| MASTER | 11.1 / 9.6 | Good | — |
| PRESENCE | 7.8 / 7.6 | Good (fixed 12-11) | — |
| RESONANCE | 5.3 / 4.2 | OK | 6–10 dB, tied to the speaker's resonance |
| NFB | 2.2 / 2.1 | Weak | 4–6 dB: less feedback should be clearly looser and brighter. |
| SAG | 0.2 / 0.5 | **Dead in practice** | See 1a #2. |
| TIGHT | 5.1 / 5.2 | Good (now glides) | — |
| BIAS (preamp) | 0.6 / 2.4 | Weak clean | Fine at high gain. |
| POWER BIAS | 1.4 / 4.2 | OK | — |
| BASS TAPER | 1.0 / 0.8 | Weak | It's a subtle pot law, so fine. |
| INPUT TRIM | 3.9 / 1.3 | OK | — |
| PICK | 2.3 / 2.0 | OK | — |
| CLARITY | 0.7 / 1.5 | Weak | 3 dB or more. |
| BLOOM | 0 / 1.6 | Dead on clean | Bloom should act on a pushed clean too. |
| CF COMP | 0.2 / 1.4 | Weak clean | By design (a cathode follower clips only when driven). |
| XFMR DRIVE | 0.2 / 1.4 | Weak | Measure it on a low-B palm mute: that is where it should act. |
| VARIAC | 1.4 / 2.1 | OK | — |
| TONE STACK / TUBE MODEL / STAGES / POWER MODEL | 1.4–4.6 switching | OK | — |
| ANTI-ALIAS | 0.2 / 0.3 | Correct | It should be near-inaudible except for fizz. |

### Cabinet

| Knob | Range | Verdict |
|---|---|---|
| MIC POSITION | 10.2 | Good |
| MIC DISTANCE | 7.4 | Good |
| MIC ANGLE | 8.7 | Good |
| LOW CUT | 9.8–10.6 | Good |
| HIGH CUT | 16, but flat 42 % | Remap (1a #11) |
| ROOM | 0.4 | Weak (1a #13) |
| OUTPUT VOLUME | 5.4 | OK |
| MIC 2 distance / angle / level | 3.9–4.6 with mic 2 on | OK |
| SPKR LOAD / IMPEDANCE / DAMPING | 0.7–2.6 | OK, subtle by nature |

### Pedals

All 58 pedals were measured; 53 make sound at their defaults. Alive controls typically swing 3–25 dB. Weak or dead controls are listed in 1a (#14–18). The rest pass.

---

## 3. What the papers say we still lack (status after 12-11 to 12-14)

| Paper recommendation | Status now | Still to do |
|---|---|---|
| Speaker impedance inside the NFB loop (Fractal-style) | **Done** (SPKR LOAD, IMPEDANCE, DAMPING) | Tie its resonance to the chosen speaker automatically. |
| Grid current, coupling-cap and cathode memory per stage (Pakarinen & Yeh 2009; Dempwolf & Zölzer 2011) | **Present** (grid current in AmpTube, cathode bypass, blocking) | Touch test: clean and crunch get *darker* as you dig in (12.2 → 10.6 and 11.0 → 7.5). A real amp gets brighter. Check that the blocking and bias-shift filters don't darken hard notes. **Top priority for "feel".** |
| Supply B+ time constant, Bias X, rectifier (Fractal, Helix) | Present | Too small to hear (SAG, B+ TIME, RIPPLE: 1a #2–4). |
| Output transformer LF saturation (Paiva et al. 2011) | Present | Weak on the test take. Verify on low-B chug (`chug_test.py`). |
| Linear speaker detail beats nonlinear tricks (Yeh 2008) | Speakers fitted to Celestion curves | Finer fit: a parallel filter bank of 20–40 sections. |
| Dual-mic polarity, delay, pan | **Done** (CAB+) | — |
| IR loader | Code path exists | Ship IRs we own. A user IR loader with a 2-IR blend is the biggest commercial gap left. |
| Late diffuse room tail and a room mic | **Done** (air tail, ROOM MIC m) | ROOM range (1a #13). |
| ADAA2 plus drive-dependent oversampling | ADAA1/2 present | Lower oversampling automatically at low gain to save CPU. |
| Tone-stack loading by source and load impedance (Yeh & Smith 2006) | Closed-form stack | BASS and MID swing only 3–4 dB; the textbook stack swings far more. Check the component values and the make-up gain. |

---

## 4. All improvements, in order

**A. Feel (what you notice first under your hands)**
1. Hard picking must get **brighter and grittier**, not darker. Find the darkening in clean and crunch (bloom, blocking, bias-shift filters, or the pick-attack path) and invert or remove it. Acceptance: in `amp_touch.py`, brightness rises with picking strength on all three amps.
2. Clean dynamics: 5–6 dB louder per 6 dB harder picking (today 3.5). Reduce the compression the clean preamp adds.
3. SAG, B+ TIME and RIPPLE audible (1a #2–4): a hard chord squeezes, then breathes back.
4. NFB with 4–6 dB of range: low feedback looser and brighter, high feedback tighter.

**B. Range (each knob doing what its label says, over its whole travel)**

5. BASS, MIDDLE and TREBLE ranges up to what the passive stack really gives (8–15 dB).
6. Remap POWER SCALE, BIAS X, HIGH CUT and the GATE knob so they have no dead stretches and no jumps.
7. Make ROOM act on its own (or relabel it), and give DELAY TONE a real filter.
8. DIST MID Hz: a wider band, greyed out when MID is 0. CHORUS MODE: clearly different modes.
9. CLARITY and BLOOM acting on clean as well.
10. GAIN SPLIT and CLEAN HEADROOM: make them work, or hide them.

**C. No dead-on-arrival pedals**

11. DRUMS starts with a groove and the metronome on.
12. Silent-by-design pedals (TUNER muted, LOOPER empty, RPM) say so on the pedal itself.

**D. Tests, so this doesn't come back**

13. Add `pedal_knob_audit.py` and `knob_audit.py` to the test suite. A DEAD or JUMP that isn't on an allow-list fails the build.
14. Make the audit set each knob's context (NOISE lever on, a take with gaps for gates, a held note for SNOWFALL, a speed change for ROTARY, transport running for DRUMS).
15. Keep `amp_touch.py` and `amp_knob_zipper.py` in the suite: no clicks, and touch response in range.

**E. Bigger work (from the papers)**

16. A user IR loader with a 2-IR blend, and our own measured IRs to ship.
17. Speaker fits as a parallel filter bank, for the fine breakup structure.
18. Tie the speaker-impedance resonance to the chosen cabinet automatically.
19. Lower oversampling automatically at low gain (saves CPU, no audible change).
20. Split `AmpEffect` into Preamp, PowerAmp, Cabinet, Board, PresetState and UiBridge (from the 12-11 review).

Everything that changes the sound keeps the saved presets bit-identical: new behaviour goes in as the fresh-amp default, and old presets keep the old value.
