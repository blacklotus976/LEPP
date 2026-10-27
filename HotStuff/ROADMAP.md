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
