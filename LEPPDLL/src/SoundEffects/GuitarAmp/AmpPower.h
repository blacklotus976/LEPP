// AmpPower.h -- the physical power amp: what a real push-pull tube output stage does that a clipping curve cannot.
//
//   phase inverter (long-tail pair, slightly unbalanced) -> two coupling caps into the power grids (grid conduction charges them:
//   BIAS EXCURSION, the crossover gap that opens after a hard hit) -> two power tubes (a measured-shape plate-current law per tube
//   type, limited by the SCREEN voltage) -> the output transformer (core saturation below ~100 Hz, the primary inductance's
//   low cut, the leakage inductance's top cut) -> the SPEAKER LOAD (the voice coil's impedance: its resonance bump and inductive
//   rise; a pentode stage is a current source, so the voltage follows the impedance) -> NEGATIVE FEEDBACK from the speaker back
//   to the phase inverter, through the PRESENCE and DEPTH (resonance) networks, which take highs / lows out of the feedback.
//   The POWER SUPPLY: a rectifier (silicon or tube: series resistance), a filter cap (B+ TIME), the screen node behind a choke,
//   and its ripple (load current x 120 Hz).
//
// Sources (see LEPP/reports/Amp and cabinet modelling papers.md): Macak & Schimmel DAFx-11 (push-pull + transformer + load);
// Cohen & Helie DAFx-10 (pentode laws); Paiva, Pakarinen et al. EURASIP 2011 (transformer: distortion only below ~100 Hz);
// Aiken (presence/resonance = taking bands out of the NFB); Fractal forum (amp as transconductance; Supply Sag vs B+ Time
// Constant vs Bias Excursion); Line 6 (Bias X, Ripple, Hum).
// All voltages and currents are normalised (1 = the stage's nominal swing); every state is a one-pole, every filter a biquad.
#pragma once
// The code is in AmpPowerT.h, written once for any number type: here the shipped amp (float samples, double design), which is
// bit-identical to the PowerAmp that was here (tests/ad/power_test.cpp checks it); the fitter instantiates the same template on
// ad::Dual for exact gradients.
#include "AmpPowerT.h"

namespace power {
using Params = ParamsT<float, double>;
using PowerAmp = PowerAmpT<float, double>;
using TubeLaw = TubeLawT;
inline TubeLaw tubeLaw(int t) { return tubeLawT(t); }
} // namespace power
