# Recording crack tests: what to run, and why

All programs are in `build_new\Release\`. Close LEPP Studio before the hardware tests
(only one program can hold the card in exclusive mode).

## 1. Offline tests (no hardware, ~3 minutes): run these first

| Command | What it proves | Pass |
|---|---|---|
| `ab_render.exe --torture 1` | the whole recording path with synthetic audio, worst cases on purpose (below) | `torture: 0 failed` |
| `ab_render.exe --torture 30` | the same, 30 minutes of simulated card time per case | `torture: 0 failed` |
| `ab_render.exe --cardjitter` | old vs new sound-card buffer, side by side | NEW column all 0 |
| `ab_render.exe --clipmix` | MUTE / REC / play-alone rules for clips | `clipmix: 0 failed` |
| `ab_render.exe --stress` | every engine, effect and output still works | `stress: ALL PASS` |

What `--torture` checks:
1. **Overlapping peaks.** Two recorded parts peak at the same moment plus loud live input (about 2.6x full scale). The take must keep the real sum, the speakers must stay under the ceiling, and the volume dip must be a smooth ramp, not a chop.
2. **NaN / inf.** An effect that outputs garbage must give silence, never a bang.
3. **Sound-card clocks.** The card runs −300 to +300 ppm off the output, packets arrive 0–10 ms late, blocks go from 32 to 512, and the computer stalls now and then. There must be no gap in what the take receives.
4. **Sample-rate mismatch.** A guitar input at 44.1 / 48 / 88.2 / 96 kHz goes into a 48 kHz output, in ASIO-sized pieces, with clock drift. There must be no gaps.
5. **Speed.** Both new parts must run far faster than real time (measured: limiter about 259x, card buffer about 1800x).

## 2. Overnight with the real card (you plug in the UGM + guitar)

```
lepp_soak.exe --api WASAPI_Exclusive --card UGM --hours 8 --take 120
```
It records 2-minute takes from the card all night. Two loud parts loop over every take
and are written into it (the overlap case). Every 10 seconds it logs the computer load,
overruns, lock misses, card gaps, lost frames, clock drift, buffer margin and limiter
depth. After each take it logs whether the take has lost frames or clipped flat tops.
Logs go to `build_new\Release\soak_logs\soak_<date>.log`.

Run it again with the other combinations, one night (or one hour) each:
```
lepp_soak.exe --api WASAPI_Exclusive --card UGM --hours 1 --take 120 --rate 44100
lepp_soak.exe --api WASAPI_Exclusive --card UGM --hours 1 --take 120 --rate 96000
lepp_soak.exe --api PortAudio        --card UGM --hours 1 --take 120
```
`--rate` sets the output rate to something different from the card's own rate, which
tests the sample-rate conversion. If you want the guitar actually recorded, leave the
guitar plugged in and strum now and then; the in-peak column shows it arriving.
A take that clipped at the input says `CLIPPED at the input N times`.

### Reading the log
| Line says | Meaning | What fixes it |
|---|---|---|
| `ok` | that 10 seconds was clean | nothing to do |
| `card gaps +N` / `lost +N` | the card's sound did not arrive in time: a gap in the take | send me the log (buffer margin / drift) |
| `overruns +N` | the computer was too slow for a block: a gap on the speakers | bigger output block, fewer effects |
| `lockmiss +N` | a block faded out because the engine was busy with an edit | send me the log |
| `limiter -X dB` | how much the speakers were turned down for an overlap (not a crack) | turn clips down if it is large all the time |
| `CLIPPED at the input` | the sound was already flat when it arrived from the card | the guitar's volume knob, a pad, or a DI box |
| `drift ±1000 ppm` for a long time | the clocks differ more than the correction can follow | send me the log |
| last line `CLEAN` | the whole night passed | done |

Exit code 0 = clean, 1 = something cracked (the BAD lines say what and when).

## 3. What was fixed (2026-11-11), and why it cracked before

1. **The sound-card input kept no safety margin.** Windows delivers the input in
   ~10 ms packets, but LEPP used them with only 2–3 ms in hand. A late packet meant
   a block of silence in the take. Now it keeps two packets plus a block
   (`Recording/CardJitter.h`), and takes are moved back by that margin so they stay in time.
2. **The two clocks were never corrected.** If the card ran slower than the output,
   the buffer slowly emptied and cracked every few seconds (32–152 cracks per 2 minutes
   in simulation). Now a speed correction of a few ppm keeps the margin steady, so no
   sound is ever thrown away or invented.
3. **The speaker limiter chopped the wave.** When parts overlapped over full scale it
   cut the volume in the middle of a wave (crunch). Now it looks 1.5 ms ahead and dips
   smoothly (`Recording/LookaheadLimiter.h`). It is proven never to pass the ceiling.
   Exports use the same limiter. Takes are captured before it, at their real level.
4. **A UI click could silence a whole block.** The audio waited only ~0.1 ms for an
   edit to finish. Now it waits up to a quarter of a block. If the edit is still
   running, the sound fades out over 64 samples instead of stepping to silence.
5. **The ASIO guitar input ignored the driver's restart requests.** A USB hiccup or
   a buffer change in the ESI panel left it dead. Now it closes and reopens the driver.
6. **The waveform showed every loud take as red and flat.** Amber now means "over full
   scale, safe in 32-bit float". Real clipping (flat tops in the samples) is counted
   and written in the take's line.

## 4. Known limits (honest)
- The buffer margin adds about 20 ms to the input; takes are corrected for it, live monitoring is not affected (you monitor on the UGM).
- If the computer itself is too slow for a block (an overrun), no buffer can save that block. It is counted, not hidden.
- If the guitar is hotter than the UGM's converter, the flat tops are made inside the card; software cannot undo them. They are detected and reported.
