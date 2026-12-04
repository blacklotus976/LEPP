// the Big Muff circuit alone at 96 kHz: ns per sample, Newton steps per sample
#include "SoundEffects/GuitarAmp/AmpCircuit.h"
#include <chrono>
#include <cstdio>
#include <vector>
#include <cstdlib>
using pedals::NlDk;
void muff(NlDk& c, double sus, double tone) {
    c.clear(); c.nU = 23; c.Vcc = 9.0; const double Is = 7.59e-15, bF = 486.0, bR = 2.5, dIs = 2.52e-9, dN = 1.752;
    c.capacitor(NlDk::kIn, 1, 1e-6); c.resistor(1, 2, 39e3); c.resistor(2, 3, 470e3); c.capacitor(2, 3, 470e-12); c.resistor(2, 0, 100e3);
    c.resistor(NlDk::kVcc, 3, 47e3); c.transistor(2, 3, 4, false, Is, bF, bR, 1.0, 1.0, false); c.resistor(4, 0, 100);
    c.capacitor(3, 5, 1e-6); c.resistor(5, 6, std::max(10.0, (1.0 - sus) * 100e3)); c.resistor(6, 0, std::max(10.0, sus * 100e3)); c.capacitor(6, 7, 1e-6); c.resistor(7, 8, 10e3);
    c.resistor(8, 9, 470e3); c.capacitor(8, 9, 470e-12); c.resistor(8, 0, 100e3); c.resistor(NlDk::kVcc, 9, 47e3); c.transistor(8, 9, 10, false, Is, bF, bR, 1.0, 1.0, true); c.resistor(10, 0, 100);
    c.capacitor(9, 11, 1e-6); c.diodePair(11, 8, dIs, dN); c.capacitor(9, 12, 1e-6); c.resistor(12, 13, 10e3);
    c.resistor(13, 14, 470e3); c.capacitor(13, 14, 470e-12); c.resistor(13, 0, 100e3); c.resistor(NlDk::kVcc, 14, 47e3); c.transistor(13, 14, 15, false, Is, bF, bR, 1.0, 1.0, true); c.resistor(15, 0, 100);
    c.capacitor(14, 16, 1e-6); c.diodePair(16, 13, dIs, dN);
    c.resistor(14, 17, 27e3); c.capacitor(17, 0, 10e-9); c.capacitor(14, 18, 4.7e-9); c.resistor(18, 0, 27e3);
    c.resistor(17, 19, std::max(10.0, tone * 100e3)); c.resistor(19, 18, std::max(10.0, (1.0 - tone) * 100e3));
    c.capacitor(19, 20, 1e-6); c.resistor(NlDk::kVcc, 20, 470e3); c.resistor(20, 0, 100e3); c.resistor(NlDk::kVcc, 21, 10e3); c.transistor(20, 21, 22, false, Is, bF, bR, 1.0, 1.0, true); c.resistor(22, 0, 2.2e3);
    c.capacitor(21, 23, 1e-6); c.resistor(23, 0, 500e3); c.out = 23;
}
int main() {
    const double fs = 96000; NlDk c; muff(c, 0.6, 0.5); c.build(1.0 / fs); c.dcSolve(); if (std::getenv("NONEWTON")) c.iters = 0;
    const int N = (int)fs * 3; std::vector<double> x(N); for (int i = 0; i < N; ++i) x[i] = 0.3 * std::sin(2 * 3.14159265 * 110 * i / fs) * (i % 48000 < 30000 ? 1.0 : 0.02);
    double sum = 0; c.nIter = c.nTick = 0;
    auto t0 = std::chrono::steady_clock::now(); for (int i = 0; i < N; ++i) sum += c.tick(x[i]);
    const double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("ports %d, capacitors %d: %.1f ns per sample, %.2f Newton steps per sample (check %.6f)\n", c.nP, c.nS, t / N * 1e9, (double)c.nIter / c.nTick, sum);
}
