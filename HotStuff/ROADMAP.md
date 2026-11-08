# HotStuff roadmap

## End of the project: every modelled part becomes a setting

The mouth we ship is one specific mouth: female (the owner's choice), with a
full set of sculpted teeth, a 14.5 cm vocal tract, lips of a set fullness. Other
people will want a different one. Before release, everything we modelled has to
be exposed as an editable setting, with presets, so a user can build their own
mouth instead of using ours.

What to map (each one already exists as a number somewhere in the code or the
asset build; the work is to gather them, name them, give them sane ranges, and
make the sound AND the 3D mouth follow them together):

| Area | Settings | Where it lives today |
|---|---|---|
| Body | voice type (female / male / child), vocal-tract length, throat (pharynx) share | `Body` in `core/include/hotstuff/Geometry.h`, the throat-share slider |
| Throat | throat on/off (folds + throat, or the mouth alone), larynx height, "metal" narrowing | `Mode`, `Settings::metal`, larynx in `Engine.cpp` |
| Teeth | present / partly missing / none, size, arch width, fang length, gap, bite (overbite, overjet), edge line | `tools/assets/fit_cgt_teeth.py` (`fang=`, widths, edge-line targets, `OVERBITE`/`OVERJET`), the collision fields in `build_body.py` |
| Gums | colour, how much shows | shader in `plugin/Mouth3D.cpp` |
| Lips | fullness of upper and lower lip, width, corner shape, lipstick colour, gloss | `lipratio`/`corners` in `build_body.py`, lip shader |
| Tongue | size, length, colour | `Body::tongueSize`, shader |
| Muscles | strength of the lip lift, smile, rounding | `MouthBody::maxForce` |
| Expression | default lip lift and smile in the 3D view | `HOTSTUFF_EXPRESSION`, `Mouth3D.cpp` |

A toothless mouth is a good first test of the whole chain: the sound must lose
the teeth's effect on S/F/TH (the teeth bypass branch in `Tract`), the 3D mouth
must drop the teeth and the collision must stop the tongue at the gums instead.

### Rebuild chain when the mouth changes

1. `tools/assets/fit_cgt_teeth.py` -- teeth and gums to draw (and to collide with)
2. `tools/assets/build_body.py ... teeth=... sdf_h=0.06 lipratio=1` -- the physical mouth (`mouth.hsb`)
3. `build/Release/bake_poses.exe mouth.hsb mouth.hsk` -- the real-time shapes (~40 min)

A user-facing editor will need steps 2-3 to be fast or precomputed per preset.

## Universal target: any mouth, any voice, tuned from a recording

Free GitHub release goal: anyone clones a voice or tunes their own mouth. Guitar gives the note; the throat and mouth do the rest.

One larynx, two ways through the mouth:
- **The larynx** (`Settings::fold*`, per voice in `.voice` files as `larynx rest R swing S soft F gap G low L`): the folds ring at your note whatever the guitar's tone, and ring an octave up under the voice's range (`foldLowHz`, a woman's 155 Hz, 0 = never).
- **Words (`track` + `shapes` events)**: `core/include/hotstuff/WordTube.h`, a power-wave tube of 21 sections (15 cm, sound to 12 kHz). `tools/shape_analysis.py`: a pitch-free envelope (CheapTrick) divided by what our own larynx emits, measured, then Wakita 1973. `tools/make_phrase.py name --text "..." [--tts kokoro:bf_emma]` or `--wav voice.ogg`; `tools/make_set.py` builds `events/sing.hot`. If the larynx defaults change, run make_set again: the shapes are computed against them.
- **Free movement (phonemes, LFOs, live sliders)**: the articulated mouth, shaped by a voice profile (`assets/voices/*.voice`). All tongue effects run here.

What makes it read as a woman (measured with `tools/judge_voice.py`, `tools/female_report.py`):
- A square-ish pulse (even harmonics missing) is hollow: it read as a child. Pulses must fall evenly.
- Firm closure reads adult; softer and a small gap read younger; much softer reads as a child. The optimum is broad once the folds ring cleanly.
- Pitch: under about 150 Hz no mouth reads female, so the folds go up an octave. Flat guitar notes are not the problem (stepped notes keep 0.93).
- Raising the formants (`--formants`) above 1.03 quickly reads as a child (1.09: 0.67 woman). Young comes from the source voice and the folds, not from a smaller mouth.
- A low-frequency flow leak (near-field radiation has no zero at DC) and any limiter hit lower the score.

Tools: `tools/voicefit.cpp` (fit a voice to formants), `tools/clone_voice.py` (fit from one recording of the 12 Hillenbrand words), `tools/final_report.py` and `tools/female_report.py` (scorecards), `tools/validate_audio.py`, `tools/voice_measures.py`, `tools/speech_copy.py`, `tools/tube_proof.py`, `tools/dbg_overlap.cpp` (collision counts). Models live in `tools/models/` (not committed): judge, Kokoro, Vosk; sources are in each tool's header.

3D chain: `bake_poses` (.hsk, ~1 h), `tools/pose_clusters.py` then `bake_poses --correct` (.hsp, exact shapes where speech goes, ~1 h).

Still open:
- Sound words from the articulated mouth, not from recorded shapes: the articulators cannot yet reach what real speech does (rules 0.2-0.4 on the recogniser, shape tracks 0.9+).
- Typing new words needs a text-to-speech voice or a recording; a phrase is authored offline, then plays in real time.
- A note under the voice's range jumps to its octave at the boundary (D3 up, E3 not): a melody crossing it leaps. A register that follows the phrase would be smoother.
- The upper notes: above about 520 Hz words suffer, as they do in a real soprano; singers tune the first formant to the note (Joliveau, Smith & Wolfe 2004), we do not yet.
- Voice messages: run them through `make_phrase.py --wav`.
