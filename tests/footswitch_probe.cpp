// footswitch_probe.cpp -- live check of the RPM pedal's gas: finds the foot
// switch on Line In, then prints the gas state and the revs (the real DrumRpm
// curve) every 100 ms.   footswitch_probe [seconds]
#include "Footswitch.h"
#include "AmpDrums.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>

int main(int argc, char** argv) {
    const int seconds = argc > 1 ? std::atoi(argv[1]) : 25;
    pedals::DrumRpm rpm;                 // wants the foot switch
    rpm.init(48000.0);
    std::this_thread::sleep_for(std::chrono::milliseconds(1500));   // open + learn the resting hum
    std::printf("foot switch: %s  (%s)\n", footswitch::present() ? "FOUND" : "not found", footswitch::deviceName());
    for (int t = 0; t < seconds * 10; ++t) {
        for (int b = 0; b < 10; ++b) rpm.process(nullptr, 480);   // 100 ms of 48 kHz blocks
        const float revs = rpm.readout(1);
        char bar[41]; const int n = (int)((revs - 800.0f) / 6200.0f * 40.0f + 0.5f);
        for (int i = 0; i < 40; ++i) bar[i] = i < n ? '#' : '.'; bar[40] = 0;
        float hn, hi, le; int ne; footswitch::debug(hn, hi, le, ne);
        std::printf("%5.1fs  %s  %4.0f rpm  %s  hum %.5f (rest %.5f)  edges %d last %+.3f\n", t / 10.0, rpm.gas() ? "GAS " : "    ", revs, bar, hn, hi, ne, le);
        std::fflush(stdout);
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    return 0;
}
