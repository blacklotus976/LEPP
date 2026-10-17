#include "MouthAsset.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>

using namespace hotstuff;

namespace hotstuff_ui {

bool MouthAsset::load(const std::string& path) {
    m_parts.clear(); m_actions.clear(); m_error.clear();
    std::ifstream f(path, std::ios::binary);
    if (!f) { m_error = "cannot open " + path; return false; }
    char magic[4];
    f.read(magic, 4);
    if (std::memcmp(magic, "HSM1", 4) != 0) { m_error = "not a HotStuff mouth file"; return false; }
    int32_t nParts = 0, nAct = 0;
    f.read((char*)&nParts, 4); f.read((char*)&nAct, 4);
    for (int i = 0; i < nAct; ++i) { char b[17] = {}; f.read(b, 16); m_actions.push_back(b); }
    for (int p = 0; p < nParts && f; ++p) {
        MouthPart part;
        char nm[33] = {}; f.read(nm, 32); part.name = nm;
        int32_t mat, nv, nf; f.read((char*)&mat, 4); f.read((char*)&nv, 4); f.read((char*)&nf, 4);
        part.material = mat;
        part.rest.resize((size_t)nv * 3); f.read((char*)part.rest.data(), part.rest.size() * 4);
        std::vector<float> uv((size_t)nv * 2); f.read((char*)uv.data(), uv.size() * 4);
        part.edgeDist.resize(nv);
        for (int i = 0; i < nv; ++i) part.edgeDist[i] = uv[2 * i + 1];
        part.lipness.resize(nv); f.read((char*)part.lipness.data(), (size_t)nv * 4);
        part.tris.resize((size_t)nf * 3); f.read((char*)part.tris.data(), part.tris.size() * 4);
        int32_t mask = 0; f.read((char*)&mask, 4);
        for (int a = 0; a < nAct; ++a) {
            if (!(mask & (1 << a))) continue;
            part.actionIndex.push_back(a);
            part.deltas.emplace_back((size_t)nv * 3);
            f.read((char*)part.deltas.back().data(), part.deltas.back().size() * 4);
        }
        part.pos = part.rest;
        part.nrm.assign(part.rest.size(), 0.f);
        m_parts.push_back(std::move(part));
    }
    if (!f) { m_error = "truncated file"; m_parts.clear(); return false; }
    blend(Pose{});
    return true;
}

// Tongue protrusion: the front of the tongue slides forward and RIDES ON the
// lower lip (never replaces it), tapers to a pointed tip and thins as it
// extends; the root stays anchored. Runs on the posed tongue, after the lips.
static void slideTongue(MouthPart& tongue, const MouthPart* lips, const MouthPart* lowerTeeth, float out, float lat) {
    if (out <= 1e-3f) return;
    const size_t n = tongue.rest.size() / 3;
    float zmin = 1e9f, zmax = -1e9f;
    for (size_t i = 0; i < n; ++i) { zmin = std::min(zmin, tongue.rest[3 * i + 2]); zmax = std::max(zmax, tongue.rest[3 * i + 2]); }
    const float L = std::max(zmax - zmin, 1e-3f);
    // Where the lower lip's top edge is right now (centre, lipstick only).
    float lipTop = -0.6f, lipFront = -1e9f;
    if (lips) {
        float best = -1e9f;
        for (size_t i = 0; i < lips->lipness.size(); ++i) {
            float x = lips->pos[3 * i], y = lips->pos[3 * i + 1];
            const bool lowerLip = lips->rest[3 * i + 1] < -0.05f;          // identified at rest (closed mouth)
            if (lowerLip && lips->lipness[i] > 0.5f && std::fabs(x) < 0.35f && y > best) { best = y; }
            if (lowerLip && lips->lipness[i] > 0.5f && std::fabs(x) < 0.35f) lipFront = std::max(lipFront, lips->pos[3 * i + 2]);
        }
        if (best > -1e8f) lipTop = best;
        if (lipFront < -1e8f) lipFront = 0.3f;
    }
    // Rest tip height (front 5% of the tongue).
    float tipY = 0.f; int cnt = 0;
    for (size_t i = 0; i < n; ++i) if ((tongue.rest[3 * i + 2] - zmin) / L > 0.95f) { tipY += tongue.pos[3 * i + 1]; ++cnt; }
    tipY = cnt ? tipY / cnt : 0.f;
    auto sstep = [](float a, float b, float x) { float t = std::clamp((x - a) / (b - a), 0.f, 1.f); return t * t * (3 - 2 * t); };
    // Reach: the tip ends ~2 cm past the lower lip, wherever this tongue's tip rests.
    const float reach = std::max(0.f, (lipFront + 2.0f) - zmax);
    // Only the tongue BODY slides: points more than ~1 cm under the tongue's top
    // surface at the same depth are the floor of the mouth and stay put.
    const int NB = 48;
    float topY[NB]; for (int k = 0; k < NB; ++k) topY[k] = -1e9f;
    auto bin = [&](float z) { return std::clamp((int)((z - zmin) / L * NB), 0, NB - 1); };
    for (size_t i = 0; i < n; ++i) { int k = bin(tongue.rest[3 * i + 2]); topY[k] = std::max(topY[k], tongue.rest[3 * i + 1]); }
    // Edge of the lower front teeth right now: the tongue must pass OVER them.
    float incisorTop = -1e9f, incisorZ = -1.1f;
    if (lowerTeeth)
        for (size_t i = 0; i < lowerTeeth->pos.size() / 3; ++i)
            if (std::fabs(lowerTeeth->pos[3 * i]) < 0.6f && lowerTeeth->pos[3 * i + 1] > incisorTop) {
                incisorTop = lowerTeeth->pos[3 * i + 1]; incisorZ = lowerTeeth->pos[3 * i + 2];
            }
    (void)incisorZ;
    const float ride = std::max(lipTop + 0.32f, incisorTop + 0.35f);   // ON the lip, clear of the teeth
    for (size_t i = 0; i < n; ++i) {
        const float s = (tongue.rest[3 * i + 2] - zmin) / L;
        const float body = 1.f - sstep(0.8f, 1.3f, topY[bin(tongue.rest[3 * i + 2])] - tongue.rest[3 * i + 1]);
        const float f = sstep(0.3f, 1.0f, s) * body;
        float& x = tongue.pos[3 * i]; float& y = tongue.pos[3 * i + 1]; float& z = tongue.pos[3 * i + 2];
        // Thin and taper around the tongue's own centre line, more toward the tip.
        const float yc = tipY + (1.f - f) * 0.0f;
        // From above: a triangle -- wide where it leaves the mouth, a point at the tip.
        x *= 1.f - out * 0.5f * std::pow(f, 1.6f);
        // From the side: thick at the bound base, thin and free toward the tip.
        y = yc + (y - yc) * (1.f - out * 0.58f * std::pow(f, 0.9f));   // flat, not round: wide, not tall
        // Slide forward and settle onto the lower lip; swing sideways from the
        // middle of the tongue (the anatomy already limited how far: lip corners).
        z += out * f * reach;
        // Sideways: the free part BENDS about where it leaves the mouth (a yaw
        // rotation growing along the tongue) -- width and point are kept.
        {
            const float zp = lipFront - 0.6f;                       // ~ the incisors
            const float th = lat * out * 0.42f * f;
            const float c = std::cos(th), sn = std::sin(th), dz = z - zp;
            const float nx = x * c + dz * sn, nz = zp + dz * c - x * sn;
            x = nx; z = nz;
        }
        // Lift follows a log curve: the base stays bound low (floor of the mouth),
        // rises fast where it frees itself, then flattens into the free tip.
        const float lift = std::log1p(6.f * f) / std::log1p(6.f);
        y += out * lift * (ride - tipY);
        // Drape: past the lip front the tip curves gently down over the lip.
        const float past = std::max(0.f, z - (lipFront + 0.3f));
        y -= 0.07f * out * past * past;
    }
    tongue.normalsReady = false;
}

void MouthAsset::blend(const Pose& p) {
    // Controls -> action weights. The asset's jaw action is a 22 degree hinge;
    // the simulated jaw spans 0..14 degrees (Geometry: 0.24 rad).
    float w[16] = {};
    auto set = [&](const char* name, float v) {
        for (size_t i = 0; i < m_actions.size(); ++i) if (m_actions[i] == name) w[i] = v;
    };
    set("jaw", p[JAW] * 0.62f);
    set("round", 0.65f * p[LIP_ROUND]);                 // full measured pucker swells the lips
    set("spread", p[LIP_SPREAD]);
    set("protrude", 0.7f * std::min(1.f, p[LIP_PROTRUDE] + 0.2f * p[LIP_ROUND]));
    set("upper_raise", p[LIP_UPPER]);
    set("lower_drop", 0.5f * std::max(0.f, -p[LIP_LOWER]));
    set("lower_raise", std::max(0.f, p[LIP_LOWER]));
    set("tip_out", 0.f);                                // replaced by the anatomical slide below
    set("tip_up", p[TIP_UP]);
    set("tip_lat", p[TIP_OUT] > 0.2f ? 0.f : p[TIP_LAT]);  // out: the slide swings it
    set("body_up", p[TB_Y] / 1.5f);
    set("body_fwd", p[TB_X] / 1.5f);

    for (auto& part : m_parts) {
        const size_t n = part.rest.size();
        const bool rigid = part.actionIndex.empty();       // static parts: normals once
        if (rigid && part.normalsReady) continue;
        if (!rigid) std::copy(part.rest.begin(), part.rest.end(), part.pos.begin());
        // The JAW BONE (lower teeth + lower gums) is one rigid body: an exact
        // rotation about the temporomandibular hinge -- never a blend, so it
        // keeps its shape at every opening. (Hinge and 22 deg full range are
        // the same constants build_mouth.py uses: pivot = mouth centre + (0,
        // 1.2, -9.5) cm.)
        if (part.name == "teeth_bottom" || part.name == "gums_bottom") {
            float wj = 0.f;
            for (size_t i = 0; i < m_actions.size(); ++i) if (m_actions[i] == "jaw") wj = w[i];
            const float a = wj * 22.f * 3.14159265f / 180.f, c = std::cos(a), sn = std::sin(a);
            const float cy = 1.2f, cz = -9.5f;
            for (size_t i = 0; i < n; i += 3) {
                const float y = part.rest[i + 1] - cy, z = part.rest[i + 2] - cz;
                part.pos[i] = part.rest[i];
                part.pos[i + 1] = cy + y * c - z * sn;
                part.pos[i + 2] = cz + y * sn + z * c;
            }
            goto normals;
        }
        for (size_t k = 0; k < part.actionIndex.size(); ++k) {
            const float wk = w[part.actionIndex[k]];
            if (std::fabs(wk) < 1e-4f) continue;
            const float* d = part.deltas[k].data();
            float* o = part.pos.data();
            for (size_t i = 0; i < n; ++i) o[i] += wk * d[i];
        }
    normals:
        // Area-weighted vertex normals.
        std::fill(part.nrm.begin(), part.nrm.end(), 0.f);
        const float* P = part.pos.data();
        for (size_t t = 0; t + 2 < part.tris.size(); t += 3) {
            const int a = part.tris[t], b = part.tris[t + 1], c = part.tris[t + 2];
            float ux = P[3 * b] - P[3 * a], uy = P[3 * b + 1] - P[3 * a + 1], uz = P[3 * b + 2] - P[3 * a + 2];
            float vx = P[3 * c] - P[3 * a], vy = P[3 * c + 1] - P[3 * a + 1], vz = P[3 * c + 2] - P[3 * a + 2];
            float nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
            for (int v : {a, b, c}) { part.nrm[3 * v] += nx; part.nrm[3 * v + 1] += ny; part.nrm[3 * v + 2] += nz; }
        }
        for (size_t i = 0; i < n; i += 3) {
            float l = std::sqrt(part.nrm[i] * part.nrm[i] + part.nrm[i + 1] * part.nrm[i + 1] + part.nrm[i + 2] * part.nrm[i + 2]);
            if (l > 1e-12f) { part.nrm[i] /= l; part.nrm[i + 1] /= l; part.nrm[i + 2] /= l; }
        }
        part.normalsReady = true;
    }
    // Tongue slide (needs the posed lips), then refresh its normals.
    MouthPart* tongue = nullptr; const MouthPart* lips = nullptr; const MouthPart* lowerTeeth = nullptr;
    for (auto& part : m_parts) {
        if (part.material == 2) tongue = &part;
        if (part.material == 0) lips = &part;
        if (part.name == "teeth_bottom") lowerTeeth = &part;
    }
    if (tongue && p[TIP_OUT] > 1e-3f) {
        slideTongue(*tongue, lips, lowerTeeth, std::clamp(p[TIP_OUT], 0.f, 1.f), std::clamp(p[TIP_LAT], -1.f, 1.f));
        std::fill(tongue->nrm.begin(), tongue->nrm.end(), 0.f);
        const float* P = tongue->pos.data();
        for (size_t t = 0; t + 2 < tongue->tris.size(); t += 3) {
            const int a = tongue->tris[t], b = tongue->tris[t + 1], c = tongue->tris[t + 2];
            float ux = P[3 * b] - P[3 * a], uy = P[3 * b + 1] - P[3 * a + 1], uz = P[3 * b + 2] - P[3 * a + 2];
            float vx = P[3 * c] - P[3 * a], vy = P[3 * c + 1] - P[3 * a + 1], vz = P[3 * c + 2] - P[3 * a + 2];
            float nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
            for (int v : {a, b, c}) { tongue->nrm[3 * v] += nx; tongue->nrm[3 * v + 1] += ny; tongue->nrm[3 * v + 2] += nz; }
        }
        for (size_t i = 0; i < tongue->nrm.size(); i += 3) {
            float l = std::sqrt(tongue->nrm[i] * tongue->nrm[i] + tongue->nrm[i + 1] * tongue->nrm[i + 1] + tongue->nrm[i + 2] * tongue->nrm[i + 2]);
            if (l > 1e-12f) { tongue->nrm[i] /= l; tongue->nrm[i + 1] /= l; tongue->nrm[i + 2] /= l; }
        }
    }
}

} // namespace hotstuff_ui
