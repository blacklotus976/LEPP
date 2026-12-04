# Amp and cabinet: what has been proven (before tuning)

All numbers were measured with the test programs `pedal_audit.exe` and `amp_bench.exe` (in `build/Release`) on this machine.

## Speed and memory
| What | Result |
|---|---|
| Delay (latency) | 0.23–0.83 ms (cabinet alone: 13 samples, 0.27 ms) |
| CPU, amp + cabinet, 48 kHz | 7.85 % of one core (amp 7.16, cabinet 0.53; ECO/4x 4.5) |
| Memory | whole bench process peaks at 11.9 MB (several amps and cabinets at once) |

## Quality
| What | Result |
|---|---|
| Aliasing (strongest unwanted tone below the note) | 58.6 dB at 8x, 67.4 dB at 16x |
| Cabinet level held steady over 4 mics x 7 speakers x 3 distances x 3 cabinets | worst 0.33 dB (limit 1.0) |
| Physics checks (proximity effect, off-axis sound, 2x12 comb filter and more) | 401 of 401 pass, at 44.1, 48, 96 and 192 kHz |
| Stress tests (amp, power amp, cabinet) | all pass, no NaN or blow-ups |
| Switching sample rate while playing | smooth (x1.00), level after +0.05 dB |
| Footswitches while playing | all pass |

## Range (what the model can become)
| What | Result |
|---|---|
| Fitter self-test | 0.09 dB |
| 60 random real-style speaker curves the model didn't make | 0.28 dB average, worst 0.56 dB |
| Whole-cabinet fit from 3 mic places | finds the hidden speaker to 0.07 dB, also at a 4th place it never saw |

## Expressivity
- Pedals: 258 controls, 0 dead.
- Amp and cabinet: 0 dead, 0 bumpy, 6 weak (subtle on purpose, e.g. ripple, hum).

## Fixed in this last round
- **Cabinet level:** close to the cone and off centre, a cone ring could be nearer the mic than the dust cap. Its delay was clamped to zero, so the level the cabinet computed didn't match what it played (up to 1.64 dB off). Now every path waits for the nearest ring, and the error is at most 0.33 dB.
- **Freeze pedal timing:** a 32-bit overflow (`1L << 40`, and a sample counter that would wrap after about 12 hours) is now 64-bit.

## What is left: tuning only
Fit real speaker and mic measurements into `speakers/` and `mics/` (see `docs/speaker_voicings.md`), then run listening and ABX tests.
