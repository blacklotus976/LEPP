<div align="center">

# LEPP Amp

**A guitar amp, cabinet and 58-pedal board, modelled from circuit equations and the papers behind them.**
**No neural networks, no impulse responses we didn't make ourselves. Just DSP.**

![C++20](https://img.shields.io/badge/C%2B%2B-20-00599C)
![SIMD](https://img.shields.io/badge/SIMD-AVX2%20%2F%20SSE2-2E8B57)
![Latency](https://img.shields.io/badge/latency-~0.5%20ms-success)
![Pedals](https://img.shields.io/badge/pedals-58-8A2BE2)
![Windows](https://img.shields.io/badge/platform-Windows%2010%2F11-0078D6)

📖 **[Open the user manual](../../../../docs/manual/LEPP_Manual.html)** · every knob, every pedal, with pictures
&nbsp;·&nbsp; [How it's built](#how-its-built) · [Pedals](#the-pedals) · [References](#references)

![The whole board](../../../../docs/img/readme/amp_board.png)

</div>

---

## What it is

LEPP Amp is the guitar rig inside [LEPP](../../../../Readme.md). It has three parts, and you can play any of them on its own:

| Part | What you get |
|---|---|
| **Amp head** | A preamp of 1 to 5 triode stages, a passive tone stack, and a push-pull power amp with sag, bias, an output transformer and a negative-feedback loop (PRESENCE, RESONANCE). |
| **Cabinet** | A physical cabinet, not an IR: the speaker, the box, 1 to 8 cones, up to two microphones you place on the cone, and the room around it. |
| **Pedal board** | 58 pedals in any order, before or after the amp. Drives, modulation, delays and reverbs, pitch, filters, maths toys, textures, and a few that play by themselves (drums, rain, an engine). |

It ships as plain-C DLLs (`lepp_amp.dll`, `lepp_pedals.dll`), so it can live inside LEPP Control, a VST3, or your own host.

> **Presets.** Every factory preset is named *"Inspired by …"*. They were fitted by ear and by measurement to the general character of well-known amps. They are not copies, and LEPP has no link to any amp maker.

---

## A quick look

<table>
<tr>
<td width="62%"><img src="../../../../docs/img/readme/head.png" alt="Amp head"><br><sub><b>The head.</b> Preamp, tone stack and power amp. A knob that can't act right now (its switch is off) is greyed out, so nothing is ever silently dead.</sub></td>
<td width="38%"><img src="../../../../docs/img/readme/cab_panel.png" alt="Cabinet"><br><sub><b>The cabinet.</b> Speaker, enclosure, mic type, place, distance and angle, a second mic, and the CAB+ page: polarity, delay, speaker drive and compression, box and panel resonance, room.</sub></td>
</tr>
</table>

<table>
<tr>
<td width="40%"><img src="../../../../docs/img/readme/shimmer.png" alt="Shimmer pedal"><br><sub>Click any pedal to see it large.</sub></td>
<td width="60%"><img src="../../../../docs/img/readme/rain.png" alt="Rain pedal"><br><sub><b>TRÄNEN REGEN</b>: rain and thunder built from physics, drop by drop, and played around you.</sub></td>
</tr>
</table>

![The pedal board](../../../../docs/img/readme/pedalboard.png)

---

## How it's built

### The signal path

```
guitar ─► pre-amp pedals ─► INPUT trim ─► gate ─► PREAMP (1–5 triode stages) ─► TONE STACK
       ─► POWER AMP (phase inverter, push-pull pair, transformer, NFB, sag) ─► CABINET (speaker · box · mics · room)
       ─► post-amp pedals ─► out
```

Every pedal can sit anywhere in the chain, including between the amp and the cabinet.

### Speed: AVX2, plain x64, and the rate router

- **One gate DLL, two cores.** `lepp_amp.dll` checks the CPU when it loads and picks `lepp_ampcore_avx2.dll` or `lepp_ampcore_x64.dll`. On a CPU without AVX2 it still runs, just a little slower. It never crashes on an older machine. The same goes for the pedals.
- **Each block runs at the sample rate it needs.** The *rate router* (the little console on the right of the screen) runs the amp core at 2× to 8× oversampling (up to 384 kHz), the cabinet at the host rate, and each pedal at its own rate (SHIMMER, for instance, is pinned to 48 kHz so its tail sounds the same in every host). The conversions between them are minimum-phase half-band filters.
- **Anti-aliasing.** The tube curves use 1st- and 2nd-order antiderivative anti-aliasing (ADAA) as well as oversampling, so even high gain stays clean at 2×. The **ANTI-ALIAS** knob trades CPU for less fizz.
- **Measured cost.** On one core at 48 kHz in HQ mode: amp ≈ 6.6 %, cabinet ≈ 1.8 %. Latency through the amp is about **0.5 ms**.
- **No allocation on the audio thread.** Cabinet changes, pedal changes and preset loads all prepare their buffers ahead of time.

### Knobs that feel like knobs

- Every knob glides; none of them steps. Structural changes (speaker, mic, room, number of stages) crossfade over 30 ms or dip for 5 ms, so turning a knob mid-chord never clicks.
- A knob that is locked by a preset, held by FREEZE or switched off by its section lever tells you why in a small toast at the bottom of the screen.
- Presets are frozen: a saved sound loads back **bit-identical** after every update. The test suite renders all of them and compares them sample by sample against the last release.

### Tests

| Test | What it proves |
|---|---|
| `amp_basics_check.py` | Gain staging is sane, and every saved and factory preset still renders bit-identical. |
| `amp_knob_zipper.py` | No knob clicks or zips when you turn it while a chord rings. |
| `amp_touch.py` | How the amp answers soft and hard picking (clean-up, compression). |
| `knob_audit.py`, `pedal_knob_audit.py` | Every control of the amp, cabinet and pedals changes the sound over its whole travel. |
| `ui_path_test.cpp` | Every pedal works through the real screen path (switched on and turned there). |
| `pedal_dll_bench` | All pedals give identical output through the DLL interface, with no CPU cost. |

---

## The amp and the cabinet, block by block

| Block | How it's modelled | Based on |
|---|---|---|
| Triode stage | Koren 12AX7 law; the plate load is solved and tabulated, then antialiased (ADAA 1 and 2) | Koren 2003 · Parker, Zavalishin & Le Bivic 2016 · Bilbao, Esqueda, Parker & Välimäki 2017 |
| Stage dynamics | Grid current, coupling-cap and cathode-bypass memory (the "blocking" and bloom when you hit hard), Miller pole, cathode follower | Pakarinen & Yeh 2009 · Dempwolf & Zölzer 2011 · Mačák 2012 |
| Tone stack | The full passive network solved in closed form, not three EQ bands | Yeh & Smith, DAFx 2006 |
| Pedal circuits | Fuzz, Big-Muff-style and booster circuits solved with the nodal DK method | Yeh, Abel & Smith 2010 · Holters & Zölzer 2011 |
| Power amp | Pentode laws, push-pull with phase-inverter balance, bias, class A/AB, cathode bias | Cohen & Hélie, DAFx 2010 |
| Supply | B+ sag with tube or solid-state rectifier, ripple, VARIAC | Pakarinen & Yeh 2009 |
| Output transformer | Core flux, saturation below ~100 Hz, leakage roll-off | Paiva, Pakarinen et al., EURASIP 2011 |
| Speaker | Resonance, breakup peaks and roll-off, fitted to published speaker curves; excursion and voice-coil heating | Celestion published curves · Klippel |
| Cabinet | 1 to 8 cones with their own delays, baffle step, closed-box and open-back behaviour, box and panel modes | — |
| Microphone | Piston directivity 2J₁(x)/x for place and angle, proximity effect, dust-cap and cone-ring paths | Case, AES 2010 |
| Room | Early reflections by image sources, a small diffuse tail, a distant room mic | Allen & Berkley 1979 · Jot 1992 |

---

## The pedals

Grouped as they are on the pedal menu. Where a pedal follows a paper, it's listed; the rest are built from the circuit or from first principles, and the manual explains each one.

### Drive
| Pedal | What it does | Method / paper |
|---|---|---|
| OVERDRIVE | Four drives: mid-hump screamer, transparent breaker, distortion, more | Diode clipping inside the op-amp feedback loop (Yeh, Abel & Smith, DAFx-07) |
| FUZZ | Modern two-stage, Big-Muff style, germanium Fuzz-Face style | Nodal DK circuit solver (Yeh, Abel & Smith 2010; Holters & Zölzer 2011) |
| DIST | High-gain metal distortion, stage by stage | Circuit equations, silicon / LED diodes, 4× oversampled (Le Bivic 2016) |
| BOOST | Clean boost, click-free | — |
| CRUSHER | Fewer bits, lower rate | — |

### Dynamics
| Pedal | What it does | Method / paper |
|---|---|---|
| COMP | Feed-forward compressor with soft knee and parallel MIX | Giannoulis, Massberg & Reiss, JAES 2012 |
| OPTO COMP | Optical levelling, program-dependent | LA-2A-style photocell model |
| GATE | Noise gate with hysteresis | — |
| SWELL | Takes the pick attack off every note | Envelope follower |

### Filter
| Pedal | What it does | Method / paper |
|---|---|---|
| WAH | Inductor wah, LFO or picking driven | Holters & Zölzer, DAFx 2011 |
| ENV FILTER | Picking opens a resonant filter | — |
| LADDER | 24 dB resonant ladder, self-oscillates | Stilson & Smith 1996 · Huovilainen 2004 (solved by Newton) |
| TALK BOX | Vowels through a virtual mouth | Formant filters |
| ACOUSTIC | Electric into an acoustic flat-top | Body and top resonances |

### Modulation
| Pedal | What it does | Method / paper |
|---|---|---|
| MOD | Tremolo, chorus, flanger, phaser, vibrato | Interpolated delays (Laakso, Välimäki, Karjalainen & Laine 1996) |
| CHORUS | Stereo ensemble | Dattorro 1997 |
| PHASE | Four-stage phaser | All-pass ladder with an LFO |
| VIBE | The 60s phase-vibrato | Lamp-and-photocell all-pass chain |
| T-ZERO FLANGE | Tape-style through-zero flange | Dattorro 1997 · D'Angelo & Välimäki 2013 |
| FREQ SHIFT | Every frequency moved by the same Hz | Bode 1965 · Hilbert pair (Valenzuela & Constantinides 1983) |
| RING MOD | Metallic, bell-like tones | — |
| ROTARY | Horn and drum, slow / fast | Doppler + amplitude rotation |
| HARM-TREM | Brownface harmonic tremolo | Crossover, opposite-phase throb |
| AUTO-PAN | Left-right movement | — |
| DOPPLER | A car driving past you | Moving-source delay and distance law |

### Delay & space
| Pedal | What it does | Method / paper |
|---|---|---|
| DELAY | Up to four taps, darker repeats | — |
| TAPE ECHO | Saturation, wow and flutter, head loss | Physical tape model |
| BBD DELAY | Bucket-brigade analog delay | Raffel & Smith, DAFx-10 |
| REVERSE | Every phrase comes back backwards | Overlapped reversed windows |
| REVERB | Spring, hall, room, plate | Abel, Berners, Costello & Smith 2006 · Välimäki, Parker & Abel 2010 · Jot 1992 · Dattorro 1997 |
| SHIMMER | Octave-up feedback reverb | FDN + pitch shift in the loop |
| ROOM | A rectangular room you set in metres | Allen & Berkley 1979 (image sources) |

### Pitch
| Pedal | What it does | Method / paper |
|---|---|---|
| OCTAVE | One and two octaves down, one up | Analog-style divider and rectifier |
| PITCH | Whammy-style shift | Granular, windowed |
| HARMONY | A second voice, fixed interval | — |
| DROP | Drop-tune whole chords cleanly | Phase-locked vocoder (Laroche & Dolson 1999) |
| UNDERTONE | Natural undertones beneath the notes | — |

### Maths
| Pedal | What it does | Method / paper |
|---|---|---|
| SINH-Z | The guitar as a spinning complex number, through sinh/cosh | Analytic signal + complex functions |
| Z-PLANE | z^p, sin z, Möbius maps | Complex-variable mapping |
| FOLD | Wavefolder | Esqueda, Pöntynen, Parker & Bilbao 2017 |
| HARMONIC | Add exactly the 2nd–5th harmonic | Chebyshev polynomials |
| LORENZ | A chaotic LFO that never repeats | The Lorenz attractor |

### Texture
| Pedal | What it does | Method / paper |
|---|---|---|
| GRAIN | Granular cloud | — |
| SPECTRA | Spectral freeze and smear | STFT (Dolson 1986) |
| STRING | A resonating string, bar or bell | Karplus-Strong 1983 · Jaffe & Smith 1983 |
| GLITCH | Stutter, reverse, tape-stop | — |
| CORRUPT | Random bit flips while you play | — |

### Plays by itself
| Pedal | What it does | Method / paper |
|---|---|---|
| DRUMS | A drum kit and metronome after the amp | Modal drum voices |
| ENGINE | Your guitar plays a combustion engine | Delle Monache & Boussard 2015 |
| TRÄNEN REGEN | Rain and thunder around you | Liu, Cheng & Tong, SIGGRAPH 2019 · van den Doel 2005 · Few 1969 · Ribner & Roy 1982 |
| RPM | One throttle for the self-playing pedals | — |

### Christmas
| Pedal | What it does | Method / paper |
|---|---|---|
| BELLS | Octave ring and struck bells on every pick | Modal bell partials |
| SLEIGH | Sleigh bells | PhISEM (Cook 1997) |
| CROONER | 6th, 7th and 9th colours above every note | — |
| SNOWFALL | A line-cliché voice under a held note | — |
| FROST | Icy shimmer with falling sparkles | — |

### Utility
TUNER (40 Hz to 1.5 kHz, low-B ready) · VOLUME · LOOPER (12 s)

---

## References

The papers this code leans on. The full annotated list, with what each one gives us, is in [`reports/Amp and cabinet modelling papers.md`](../../../../reports/Amp%20and%20cabinet%20modelling%20papers.md).

| Area | Reference |
|---|---|
| Triode model | N. Koren, *Improved vacuum tube models for SPICE simulations*, 2003 |
| Tube amps (review) | J. Pakarinen & D. T. Yeh, *A review of digital techniques for modeling vacuum-tube guitar amplifiers*, CMJ 2009 |
| Tone stack | D. T. Yeh & J. O. Smith, *Discretization of the '59 Fender Bassman tone stack*, DAFx 2006 |
| Circuit solving | D. T. Yeh, J. S. Abel & J. O. Smith, *Automated physical modeling of nonlinear audio circuits*, IEEE TASLP 2010 |
| Circuit solving | M. Holters & U. Zölzer, *Physical modelling of a wah-wah effect pedal as a case study for application of the nodal DK method*, DAFx 2011 |
| Power amp | I. Cohen & T. Hélie, *Real-time simulation of a guitar power amplifier*, DAFx 2010 |
| Transformer | R. C. D. Paiva, J. Pakarinen, V. Välimäki et al., *Real-time audio transformer emulation for virtual tube amplifiers*, EURASIP 2011 |
| Anti-aliasing | J. Parker, V. Zavalishin & E. Le Bivic, *Reducing the aliasing of nonlinear waveshaping using continuous-time convolution*, DAFx 2016 |
| Anti-aliasing | S. Bilbao, F. Esqueda, J. Parker & V. Välimäki, *Antiderivative antialiasing for memoryless nonlinearities*, IEEE SPL 2017 |
| Wavefolding | F. Esqueda, H. Pöntynen, J. Parker & S. Bilbao, *Virtual analog models of the Lockhart and Serge wavefolders*, Applied Sciences 2017 |
| Compressor | D. Giannoulis, M. Massberg & J. D. Reiss, *Digital dynamic range compressor design*, JAES 2012 |
| Ladder filter | T. Stilson & J. O. Smith, *Analyzing the Moog VCF*, ICMC 1996 · A. Huovilainen, *Non-linear digital implementation of the Moog ladder filter*, DAFx 2004 |
| Delay lines | J. Dattorro, *Effect design*, parts 1–2, JAES 1997 · T. I. Laakso, V. Välimäki, M. Karjalainen & U. K. Laine, *Splitting the unit delay*, IEEE SP Mag. 1996 |
| BBD | C. Raffel & J. O. Smith, *Practical modeling of bucket-brigade device circuits*, DAFx 2010 |
| Spring reverb | J. S. Abel, D. P. Berners, S. Costello & J. O. Smith, *Spring reverb emulation using dispersive allpass filters*, AES 121, 2006 · V. Välimäki, J. Parker & J. S. Abel, *Parametric spring reverberation effect*, JAES 2010 |
| FDN reverb | J.-M. Jot & A. Chaigne, *Digital delay networks for designing artificial reverberators*, AES 90, 1991 |
| Room | J. B. Allen & D. A. Berkley, *Image method for efficiently simulating small-room acoustics*, JASA 1979 |
| Pitch | J. Laroche & M. Dolson, *Improved phase vocoder time-scale modification of audio*, IEEE TSAP 1999 · M. Dolson, *The phase vocoder: a tutorial*, CMJ 1986 |
| Plucked strings | K. Karplus & A. Strong, 1983 · D. A. Jaffe & J. O. Smith, *Extensions of the Karplus-Strong plucked-string algorithm*, CMJ 1983 |
| Shakers | P. R. Cook, *Physically informed sonic modeling (PhISM)*, CMJ 1997 |
| Engine | S. Delle Monache & P. Boussard, engine sound synthesis from firing pulses through an exhaust and muffler, 2015 |
| Rain | S. Liu, H. Cheng & Y. Tong, rain sound as impact + bubble + material response, SIGGRAPH 2019 · K. van den Doel, *Physically based models for liquid sounds*, ACM TAP 2005 |
| Thunder | A. A. Few, *Power spectrum of thunder*, JGR 1969 · H. S. Ribner & D. Roy, *Acoustics of thunder*, JASA 1982 |
| Microphone on the cone | A. Case, AES 2010 (where the cone's rings sit, how a close mic hears them) |

---

## Read more

- 📖 **[User manual](../../../../docs/manual/LEPP_Manual.html)**: every knob, every pedal, with numbered pictures. *(GitHub shows HTML files as source code. Download the file, or open it with any HTML preview, to read it.)*
- 🏗 [Architecture review](../../../../docs/review/LEPP_amp_architecture_review_2026-12-11.md): what was wrong, block by block, and the fix plan.
- 🔊 [Speaker voicings](../../../../docs/speaker_voicings.md): how the six speakers were fitted.
- 🧰 [Building LEPP](../../../../BUILDING.md)
