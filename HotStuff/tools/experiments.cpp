// hotstuff_experiments -- every reel scenario (tools/Reel.h) through the real
// Engine, with what an analysis or a plot needs:
//   <out>/<name>_in.wav, <name>_out.wav   (48 kHz, 32-bit float, mono; Mode B)
//   <out>/<name>_frames.csv               every 10 ms: pose + front-view mouth + output level
//   <out>/<name>_shapes.json              4 midsagittal snapshots (outline, tongue, teeth, lips, areas)
//   <out>/hotstuff_reel.wav + .csv        all scenarios, Mode B then Mode A, one file
//
//   hotstuff_experiments <outdir>
#include "Reel.h"
#include <filesystem>

using namespace hotstuff;
using namespace hotstuff_reel;

int main(int argc, char** argv) {
    const std::string out = argc > 1 ? argv[1] : "experiments";
    std::filesystem::create_directories(out);
    int seg = 0;
    for (const auto& s : scenarios()) {
        const auto in = guitarNote(s.seconds, melodyHz(seg++));
        FILE* csv = std::fopen((out + "/" + s.name + "_frames.csv").c_str(), "w");
        std::fprintf(csv, "t,jaw,tip_out,tip_lat,tip_up,lip_spread,lip_gap_cm,lip_width_cm,tongue_out_cm,out_rms\n");
        std::string json = "{\"title\":\"" + s.title + "\",\"snapshots\":[";
        const float snapT[4] = { 0.20f * s.seconds, 0.40f * s.seconds, 0.60f * s.seconds, 0.80f * s.seconds };
        int snap = 0;
        const std::vector<float>* outp = nullptr;
        std::vector<float> outv;
        size_t blk = 0;
        outv = render(s, Mode::B_FullTract, in, [&](float t, const Engine& e) {
            const auto v = e.view();
            const auto& m = e.shape();
            std::fprintf(csv, "%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.6f\n", t, v.pose[JAW], v.pose[TIP_OUT], v.pose[TIP_LAT],
                         v.pose[TIP_UP], v.pose[LIP_SPREAD], m.lipGap, m.lipWidthCm, m.tongueOut, std::pow(10.f, v.outputDb / 20.f));
            ++blk;
            if (snap < 4 && t >= snapT[snap]) {
                auto pts = [](const std::vector<Vec2>& v) {
                    std::string r = "[";
                    for (size_t k = 0; k < v.size(); ++k) { char b[48]; std::snprintf(b, sizeof b, "%s[%.3f,%.3f]", k ? "," : "", v[k].x, v[k].y); r += b; }
                    return r + "]";
                };
                auto pts4 = [&](const std::array<Vec2, 4>& a) { return pts(std::vector<Vec2>(a.begin(), a.end())); };
                std::string ar = "[";
                for (size_t k = 0; k < m.area.size(); ++k) { char b[24]; std::snprintf(b, sizeof b, "%s%.3f", k ? "," : "", m.area[k]); ar += b; }
                ar += "]";
                char hdr[256];
                std::snprintf(hdr, sizeof hdr, "%s{\"t\":%.3f,\"tip_lat\":%.3f,\"tip_up\":%.3f,\"lip_gap\":%.3f,\"lip_width\":%.3f,\"tongue_out\":%.3f,\"dx\":%.4f,",
                              snap ? "," : "", t, v.pose[TIP_LAT], v.pose[TIP_UP], m.lipGap, m.lipWidthCm, m.tongueOut, e.tract().dx());
                json += hdr;
                json += "\"outer\":" + pts(m.outerWall) + ",\"tongue\":" + pts(m.tongue) + ",\"jaw\":" + pts(m.jawFloor) +
                        ",\"upperTeeth\":" + pts4(m.upperTeeth) + ",\"lowerTeeth\":" + pts4(m.lowerTeeth);
                char lips[160];
                std::snprintf(lips, sizeof lips, ",\"upperLip\":[%.3f,%.3f],\"lowerLip\":[%.3f,%.3f],\"area\":", m.upperLip.x, m.upperLip.y, m.lowerLip.x, m.lowerLip.y);
                json += lips + ar + "}";
                ++snap;
            }
        });
        (void)outp; (void)blk;
        std::fclose(csv);
        json += "]}";
        FILE* jf = std::fopen((out + "/" + s.name + "_shapes.json").c_str(), "w");
        std::fputs(json.c_str(), jf); std::fclose(jf);
        writeWav(out + "/" + s.name + "_in.wav", std::vector<float>(in.begin(), in.begin() + (long)outv.size()));
        writeWav(out + "/" + s.name + "_out.wav", outv);
        double pk = 0; for (float x : outv) pk = std::max(pk, (double)std::fabs(x));
        std::printf("%-18s %-60s peak %.3f\n", s.name.c_str(), s.title.c_str(), pk);
    }
    const int n = renderReel(out + "/hotstuff_reel.wav", out + "/hotstuff_reel.csv");
    renderReel(out + "/hotstuff_reel_modeA.wav", out + "/hotstuff_reel_modeA.csv", Mode::A_Mouth);
    renderReference(out + "/hotstuff_reference.wav");
    std::printf("reel: %d segments -> %s/hotstuff_reel.wav\n", n, out.c_str());
    return 0;
}
