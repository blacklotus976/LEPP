// Mouth3D.h -- the 3-D mouth, rendered with OpenGL 3.0 into an offscreen
// buffer inside the plugin window's own GL context (the one ImGui uses), then
// shown as an ImGui image. Every shape comes from the simulated Pose /
// MouthShape: lips, teeth on a dental arch, jaw, a wet pointed tongue.
#pragma once
#include "hotstuff/Geometry.h"
#include "MouthBody.h"
#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace hotstuff_ui {

class Mouth3D {
public:
    ~Mouth3D();
    // Renders and returns an OpenGL texture id (0 on failure). Call on the
    // panel's thread, inside its ImGui frame.
    unsigned render(int w, int h, const hotstuff::MouthShape& m, const hotstuff::Pose& pose, float timeSec);
    void orbit(float dYaw, float dPitch) { m_yaw += dYaw; m_pitch += dPitch; if (m_pitch > 0.6f) m_pitch = 0.6f; if (m_pitch < -0.5f) m_pitch = -0.5f; }
    void zoom(float d) { m_dist *= (1.f - d); if (m_dist < 4.f) m_dist = 4.f; if (m_dist > 30.f) m_dist = 30.f; }
    void resetView() { m_yaw = -0.32f; m_pitch = 0.12f; m_dist = 13.5f; }
    // The physical mouth (assets/mouth.hsb); without it the procedural mouth is drawn.
    void setAssetPath(const std::string& p) { m_assetPath = p; m_assetTried = false; }
    bool usingAsset() const { return m_asset.loaded() && m_simReady.load(); }
    // Time the tissue simulation took for its last step (its own thread).
    float simStepMs() const { return m_simMs.load(); }
    float drawFps() const { return m_drawFps.load(); }            // new pictures of the mouth per second
    float motionHz() const { const float d = m_simRate.load(); return d > 0.f ? 1.f / d : 0.f; }   // shape updates per second
    float simDtMs() const { return m_simRate.load() * 1000.f; }   // simulated time per step (= wall time between steps)
    const std::string& assetError() const { return m_asset.error(); }
private:
    bool init();
    void ensureTarget(int w, int h);
    bool m_ok = false, m_failed = false;
    unsigned m_prog = 0, m_progZ = 0, m_noiseTex = 0, m_vao = 0, m_vbo = 0, m_ibo = 0, m_vboOcc = 0, m_iboOcc = 0, m_vboT[2] = {0, 0}, m_iboT[2] = {0, 0};
    int m_nT[2] = {0, 0}; bool m_idxDirty = true;
    std::atomic<uint64_t> m_snapSeq{0}; uint64_t m_drawnSeq = ~0ull; float m_drawnView[3] = {0, 0, 0};
    unsigned m_fboMs = 0, m_rbColor = 0, m_rbDepth = 0, m_fbo = 0, m_tex = 0;
    int m_w = 0, m_h = 0;
    float m_yaw = -0.32f, m_pitch = 0.12f, m_dist = 13.5f;
    MouthBody m_asset; std::string m_assetPath; bool m_assetTried = false; float m_lastT = -1.f; bool m_firstStep = true;

    // The soft-tissue simulation runs on its own thread: drawing never waits
    // for physics (a step costs 20-35 ms; the UI stays at its frame rate).
    // Only positions and normals change after load, so the thread publishes
    // just those, double-buffered; everything else in parts() is read-only.
    void simLoop();
    std::thread m_sim;
    std::atomic<bool> m_simRun{false}, m_simReady{false};
    std::atomic<float> m_simMs{0.f};
    std::atomic<float> m_simRate{0.f};
    std::atomic<float> m_drawFps{0.f};
    std::mutex m_poseMx;
    hotstuff::Pose m_simPose{};
    std::mutex m_snapMx;
    std::vector<std::vector<float>> m_snapPos, m_snapNrm;
    float m_snapJaw = 0.f;                       // jaw angle of the published snapshot
    // Sculpted teeth and gums (mouth_cgt.hst, when present) drawn in place of
    // the physics' own (HOTSTUFF_TEETH=gnm draws those instead). Drawing only: the physics still
    // collides against mouth.hsb's teeth. Upper on the skull, lower on the jaw.
    struct DrawPart { std::string name; int material = 0; bool lower = false; std::vector<float> rest, nrm, u, v; std::vector<int> tris; };
    std::vector<DrawPart> m_drawTeeth;
    void loadDrawTeeth(const std::string& path);
};

} // namespace hotstuff_ui
