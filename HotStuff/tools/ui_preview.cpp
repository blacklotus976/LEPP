// ui_preview: open hotstuff.dll's screen outside LEPP with a synthetic guitar
// streaming through it and the timed pedal on (dev aid / demo).
#include "lepp_plugin.h"
#include "ISoundEffect.h"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
// Save the plugin window (by title) to a 24-bit BMP via PrintWindow.
static void snap(const char* path) {
    HWND w = FindWindowA(nullptr, "HotStuff - the mouth");
    if (!w) return;
    RECT r; GetClientRect(w, &r);
    int W = r.right, H = r.bottom;
    HDC wdc = GetDC(w), mdc = CreateCompatibleDC(wdc);
    HBITMAP bm = CreateCompatibleBitmap(wdc, W, H);
    SelectObject(mdc, bm);
    PrintWindow(w, mdc, PW_CLIENTONLY | 2 /*PW_RENDERFULLCONTENT*/);
    BITMAPINFOHEADER bi{sizeof(bi), W, H, 1, 24, BI_RGB};
    int stride = (W * 3 + 3) & ~3;
    std::vector<char> px((size_t)stride * H);
    GetDIBits(mdc, bm, 0, H, px.data(), (BITMAPINFO*)&bi, DIB_RGB_COLORS);
    BITMAPFILEHEADER fh{0x4D42, (DWORD)(54 + px.size()), 0, 0, 54};
    FILE* f = std::fopen(path, "wb");
    if (f) { std::fwrite(&fh, sizeof fh, 1, f); std::fwrite(&bi, sizeof bi, 1, f); std::fwrite(px.data(), 1, px.size(), f); std::fclose(f); }
    DeleteObject(bm); DeleteDC(mdc); ReleaseDC(w, wdc);
}
int main(int argc, char** argv) {
    HMODULE h = LoadLibraryA(argc > 1 ? argv[1] : "hotstuff.dll");
    if (!h) { std::printf("cannot load\n"); return 1; }
    auto create = (lepp_plugin_create_fn)GetProcAddress(h, "lepp_plugin_create");
    ISoundEffect* fx = static_cast<ISoundEffect*>(create(0));
    std::string ap = argc > 2 ? argv[2] : "2.5";
    if (ap == "demo") fx->init({{"mode", "B"}, {"demo_poses", "1"}}, 48000);
    else fx->init({{"mode", "B"}, {"auto_pedal_s", ap}}, 48000);
    fx->showUI();
    const size_t F = 480; std::vector<float> buf(2 * F);
    double ph = 0; int seconds = argc > 3 ? std::atoi(argv[3]) : 60;
    for (int blk = 0; blk < seconds * 100 && fx->isUIVisible(); ++blk) {
        for (size_t i = 0; i < F; ++i) { ph += 110.0 / 48000; ph -= std::floor(ph); float s = (float)(0.35 * std::tanh(1.6 * (2 * ph - 1))); buf[2 * i] = buf[2 * i + 1] = s; }
        fx->process(buf.data(), F);
        if (argc > 4 && blk > 0 && (blk - 90) % 110 == 0 && blk >= 90 && (blk - 90) / 110 < 11) { char p[512]; std::snprintf(p, sizeof p, "%s_%d.bmp", argv[4], (blk - 90) / 110); snap(p); }
        // Dense capture for judging motion: argv[5] = first block, argv[6] = every n blocks, argv[7] = count.
        if (argc > 7) {
            const int first = std::atoi(argv[5]), every = std::max(1, std::atoi(argv[6])), count = std::atoi(argv[7]);
            if (blk >= first && (blk - first) % every == 0 && (blk - first) / every < count) {
                char p[512]; std::snprintf(p, sizeof p, "%s_m%03d.bmp", argv[4], (blk - first) / every); snap(p);
            }
        }
        Sleep(10);
    }
    fx->hideUI();
    delete fx;
}
