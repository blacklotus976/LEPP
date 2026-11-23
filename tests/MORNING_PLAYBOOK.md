# Morning playbook: 4 hours to a crack-free LEPP at the card's limit

Goal: your friend plays as hard as he wants. Every input method, any sample rate,
recorded parts playing over live recording, and no cracks we cannot explain.
Close LEPP Studio before running `lepp_soak` (only one program can own the card).

---

## Part 1. The theory in plain words (5 minutes to read)

**What a crack is.** Sound is a stream of numbers, 48,000 (or 44,100, 96,000...) per
second. A crack is one of two things:
- **a gap:** some numbers were missing, so the wave jumps to silence and back (a click);
- **a flat top:** the wave was louder than the ceiling, so its tops were cut flat (crunch).

**Why gaps happen.** Two devices (the card's input and the output) each have their own
clock. They are never exactly equal (differences of 10-300 parts per million are
normal). Windows also hands sound over in packets (input usually 10 ms), not one
number at a time. So between input and output there must be a small waiting room (a
buffer) with a safety margin bigger than one packet. And the speed difference must be
corrected continuously by stretching the sound by a few ppm, which is inaudible.
Without the margin, a late packet = a gap. Without the correction, the waiting room
slowly empties (gap) or overflows (sound thrown away) every few seconds.

**Why flat tops happen.** Inside LEPP everything is 32-bit float. It cannot clip
inside, even 10 loud parts summed. Flat tops can only come from:
1. the card's converter, if the guitar is hotter than its maximum (we cannot undo that; we detect and report it);
2. the speakers / output, which cannot go over full scale. That is what the look-ahead limiter handles, smoothly;
3. saving as 16/24-bit when the mix is over full scale (exports are limited first, so no hard clip).

**dBFS.** 0 dBFS = the loudest a card / file can hold (1.0). -6 dBFS = half. Aim for
guitar peaks around -12 to -6 dBFS at the card.

**Sample rates.** Any rate works. A different rate goes through the sample-rate converter.
Tested at every pair from 22.05 kHz to 192 kHz, it adds noise + distortion 90-147 dB
below the music (inaudible), keeps the level exact from -80 dBFS to +12 dBFS, and leaves no gaps.

---

## Part 2. The three input methods: what each is for

| | **A. Studio sound-card input** | **B. Rack: GuitarInputCapture (WASAPI)** | **C. Rack: AsioGuitarInput** |
|---|---|---|---|
| Where | Studio page, INPUT row | Rack, a group's INPUT module | Rack, a group's INPUT module |
| Goes to | its own track in a take (+ the take's Mix) | the group's engine / amp, live (play through effects) | the group's engine / amp, live |
| Windows path | WASAPI shared (Windows converts the rate) | WASAPI exclusive or shared | ASIO driver (lowest latency, ~5 ms trip) |
| Rate | Windows' setting for the card; converted to LEPP's | capture rate selectable, converted by LEPP | driver rate selectable, converted by LEPP |
| Buffer / clock fix | CardJitter: 2 packets + drift correction (NEW) | LiveAudioBus: 2 packets + drift from the start (FIXED last night) | LiveAudioBus (same) |
| Settings screen | the Studio row (device, gain, monitor, effects) | Rack -> input -> show (full screen) | Rack -> input -> show (NEW last night) |
| Can share the card with the ASIO output? | yes | yes | NO: ASIO allows one user; use WASAPI output with it |

Choose:
- **Recording the guitar dry into a take:** A.
- **Playing through LEPP's amp live, lowest delay:** C (ASIO), with output WASAPI_Exclusive.
- **Playing through the amp live without ASIO:** B.

---

## Part 3. What changed (last night) and the proof

| Fix | File | Proof (offline, synthetic) |
|---|---|---|
| Card input: margin + drift correction | `Recording/CardJitter.h`, `CardInput.cpp` | old 32-152 cracks per 2 min at -100..-300 ppm; new 0 (`--cardjitter`, `--torture`) |
| Look-ahead limiter on speakers + exports | `Recording/LookaheadLimiter.h`, `CoreSynthesisBridge.cpp`, `AudioFile.cpp` | overlap at 2.6x full scale: take keeps 2.57, speakers exactly 0.98, gain ramp max 0.008 per sample |
| Guitar bus: 2 packets, drift filter from the start | `LiveAudioBus.h` | was 1 gap with 10/20 ms packets; now 0 in all 9 cases |
| UI lock: wait 1/4 block, fade instead of silence | `CoreSynthesisBridge.cpp` | counted as LOCK in Studio |
| ASIO input: driver reset handled, auto driver, settings screen | `AsioGuitarInput.*`, `AudioApiSettingsPanel.h` | builds; needs the card |
| Studio: live SLOW / LOCK / CARD gaps / IN margin / LIMIT readout | `StudioApp.cpp` | screenshot OK |
| Waveform amber = over 1.0 (safe); real flat tops written in the take line | `StudioApp.cpp`, `Studio.h`, `Runtime.cpp` | `--torture` |
| SRC quality, all rates 22.05-192 kHz | `LiveClockBridge.h` (unchanged, verified) | `--srcquality`: 24/24 PASS |

Run all of it (3 minutes): `ab_render --torture 10`, `--srcquality`, `--cardjitter`,
`--clipmix`, `--stress`. Last night: all 0 failed / ALL PASS.

---

## Part 4. The 4-hour plan

**0:00-0:15 Setup.**
Plug in the UGM. Check Windows Sound settings: the UGM input's format and "Exclusive mode"
boxes ticked. Run the offline suite above (everything must pass).

**0:15-0:45 Input A (Studio card) with the guitar.**
1. Studio -> INPUT = UGM. Watch the LCD: `CARD gaps 0 lost 0`, `IN +~20ms`.
2. Your friend plays as hard as possible for 2 minutes. Record.
3. Take line: no `CLIPPED`, no `WARNING`. If CLIPPED: guitar volume knob down (the UGM has no gain knob; we cannot fix flat tops in software).
4. Now **two loud parts playing (REC on) + record over them**. LCD: `LIMIT` may show (fine), SLOW/LOCK/CARD stay 0.
5. Play the new take. Listen at the loudest moments.

**0:45-1:30 Inputs C (ASIO) and B (WASAPI guitar), live through the amp.**
1. Output = WASAPI_Exclusive. Rack group input = AsioGuitarInput -> show.
   Status line: driver, rate, buffer, `gaps 0`. Try buffer 32, 64, 128. Pick the smallest with gaps 0 for 2 minutes of hard playing.
2. Change Sample rate on that screen: 44100, 96000, 192000 -> APPLY. Status must show "converting the rate" and gaps 0. Listen: same sound, no noise.
3. Same with GuitarInputCapture (B) and its screen.

**1:30-2:00 Output rate.**
Rack top: Sample rate box -> 44100 / 96000 / 192000 (Out rate). The output reopens at that rate (exclusive if
the card accepts it, otherwise shared). Repeat a short play + record + playback at each rate; LCD must stay clean.

**2:00-3:30 Soak while we fix whatever appeared.**
```
build_new\Release\lepp_soak.exe --api WASAPI_Exclusive --card UGM --hours 1.5 --take 120
```
Any `BAD` line names the cause (table in `SOAK_TEST.md`).

**3:30-4:00 Final rehearsal** with your friend's real use: his settings, his loudness, overdubs.

---

## Part 5. Symptom -> cause -> action

| You see / hear | Cause | Action |
|---|---|---|
| `CARD gaps` grows | card sound not arriving in time | tell me; read `IN +ms` and ppm; raise the output block |
| `SLOW` grows | computer too slow for the block | bigger output buffer, fewer heavy effects (amp oversample off) |
| `LOCK` grows | a UI edit held the engine (fades now, still a dip) | tell me which click caused it |
| ASIO screen `gaps` grows | ASIO buffer too small for this PC | buffer 64 -> 128 |
| `LIMIT -6 dB` or more all the time | parts too loud together | lower clip volumes (they are written at their dB) |
| take says `CLIPPED at the input` | guitar hotter than the UGM converter | guitar volume knob / pad / DI box |
| amber waveform | over full scale but safe in float | turn the clip down if you want |
| ASIO input fails to start | ASIO output is using the driver | output = WASAPI_Exclusive |
| noise after changing rate | should not happen (-90 dB measured) | tell me the rate pair |

---

## Part 6. Honest limits
- Software cannot recover sound the card clipped, or a block the computer was too slow to make. Both are now detected, counted and shown live.
- The new buffers add delay: A (recording) ~20 ms, corrected in takes. B and C (live through the amp) now keep two input packets instead of one: with ASIO (C) at 32-64 frames that is only +0.7-1.3 ms (trip stays ~5-8 ms); with WASAPI (B) packets are ~10 ms, so B is ~10 ms slower live than before -- another reason to play live through C. Monitoring on the UGM headphones has zero added delay.
- Nothing has been run with the real UGM yet. That is what this morning is for.
