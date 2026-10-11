#pragma once
#include "IMusicEngine.h"
#include <cstring>
#include <optional>
#include <string>

// One fixed-size record per intercepted engine call. Copy-only, no alloc.
struct GraphicsTapCall {
    enum class Kind : uint8_t { NoteOn, NoteOff, Render };
    Kind      kind = Kind::Render;
    char      name[32] = {};
    float     velocity = 0.0f;
    int       channel  = 0;
    uint32_t  frames   = 0;
    float     samples[128] = {};   // L channel preview, trimmed
};

// Lock-free SPSC ring, power-of-two size.
template<typename T, size_t N>
class TapQueue {
public:
    bool push(const T& x) {
        size_t w = m_write.load(std::memory_order_relaxed);
        size_t r = m_read.load(std::memory_order_acquire);
        if (w - r >= N) return false;
        m_buf[w & (N - 1)] = x;
        m_write.store(w + 1, std::memory_order_release);
        return true;
    }
    bool pop(T& out) {
        size_t w = m_write.load(std::memory_order_acquire);
        size_t r = m_read.load(std::memory_order_relaxed);
        if (w == r) return false;
        out = m_buf[r & (N - 1)];
        m_read.store(r + 1, std::memory_order_release);
        return true;
    }
private:
    std::array<T, N>    m_buf{};
    std::atomic<size_t> m_write{0};
    std::atomic<size_t> m_read{0};
};

// IMusicEngine that forwards everything to an inner engine and copies
// note/render signatures into a lock-free queue. The impl's worker thread
// drains that queue. Main and audio threads never wait.
class GraphicsWireTap final : public IMusicEngine {
public:
    explicit GraphicsWireTap(std::unique_ptr<IMusicEngine> inner)
        : m_inner(std::move(inner)) {}

    TapQueue<GraphicsTapCall, 512>& queue() { return m_queue; }
    IMusicEngine* innerEngine() const { return m_inner.get(); }

    bool noteOn(const std::string& n, float v, int ch,
                std::optional<double> t = std::nullopt,
                const std::any& x = {}) override {
        GraphicsTapCall c; c.kind = GraphicsTapCall::Kind::NoteOn;
        c.velocity = v; c.channel = ch;
        std::strncpy(c.name, n.c_str(), sizeof(c.name) - 1);
        m_queue.push(c);
        return m_inner->noteOn(n, v, ch, t, x);
    }
    void noteOff(const std::string& n, int ch, const std::any& x = {}) override {
        GraphicsTapCall c; c.kind = GraphicsTapCall::Kind::NoteOff; c.channel = ch;
        std::strncpy(c.name, n.c_str(), sizeof(c.name) - 1);
        m_queue.push(c);
        m_inner->noteOff(n, ch, x);
    }
    bool noteOn(const std::string& n, std::optional<double> t) override {
        GraphicsTapCall c; c.kind = GraphicsTapCall::Kind::NoteOn; c.velocity = 1.0f;
        std::strncpy(c.name, n.c_str(), sizeof(c.name) - 1);
        m_queue.push(c);
        return m_inner->noteOn(n, t);
    }
    void noteOff(const std::string& n) override {
        GraphicsTapCall c; c.kind = GraphicsTapCall::Kind::NoteOff;
        std::strncpy(c.name, n.c_str(), sizeof(c.name) - 1);
        m_queue.push(c);
        m_inner->noteOff(n);
    }
    bool noteOn(const std::string& n, std::optional<double> t, const std::any& x) override {
        GraphicsTapCall c; c.kind = GraphicsTapCall::Kind::NoteOn; c.velocity = 1.0f;
        std::strncpy(c.name, n.c_str(), sizeof(c.name) - 1);
        m_queue.push(c);
        return m_inner->noteOn(n, t, x);
    }
    void noteOff(const std::string& n, const std::any& x) override {
        GraphicsTapCall c; c.kind = GraphicsTapCall::Kind::NoteOff;
        std::strncpy(c.name, n.c_str(), sizeof(c.name) - 1);
        m_queue.push(c);
        m_inner->noteOff(n, x);
    }

    void renderBuffer(float* b, size_t frames, long long g) override {
        m_inner->renderBuffer(b, frames, g);
        GraphicsTapCall c; c.kind = GraphicsTapCall::Kind::Render;
        size_t n = frames < 128 ? frames : 128;
        c.frames = static_cast<uint32_t>(n);
        for (size_t i = 0; i < n; ++i) c.samples[i] = b[i * 2];
        m_queue.push(c);
    }

    bool init(const std::map<std::string,std::string>& p) override { return m_inner->init(p); }
    void shutdown() override { m_inner->shutdown(); }
    void pause() override { m_inner->pause(); }
    void resume() override { m_inner->resume(); }
    bool isPaused() const override { return m_inner->isPaused(); }
    bool renderChannel(int c, float* b, size_t f) override { return m_inner->renderChannel(c, b, f); }
    void showUI() override { m_inner->showUI(); }
    void hideUI() override { m_inner->hideUI(); }
    void toggleUI() override { m_inner->toggleUI(); }
    bool isUIVisible() const override { return m_inner->isUIVisible(); }
    void showChannelUI() override { m_inner->showChannelUI(); }
    void hideChannelUI() override { m_inner->hideChannelUI(); }
    void toggleChannelUI() override { m_inner->toggleChannelUI(); }
    bool isChannelUIVisible() const override { return m_inner->isChannelUIVisible(); }
    int getChannelCount() const override { return m_inner->getChannelCount(); }
    std::string getChannelName(int c) const override { return m_inner->getChannelName(c); }
    void setChannelPreset(int c, int p) override { m_inner->setChannelPreset(c, p); }
    int  getChannelPreset(int c) const override { return m_inner->getChannelPreset(c); }
    void setChannelVolume(int c, float v) override { m_inner->setChannelVolume(c, v); }
    float getChannelVolume(int c) const override { return m_inner->getChannelVolume(c); }
    void setChannelMute(int c, bool m) override { m_inner->setChannelMute(c, m); }
    bool getChannelMute(int c) const override { return m_inner->getChannelMute(c); }
    void setChannelPan(int c, float p) override { m_inner->setChannelPan(c, p); }
    float getChannelPan(int c) const override { return m_inner->getChannelPan(c); }

protected:
    bool createScreen() override { return false; }
    void destroyScreen() override {}

private:
    std::unique_ptr<IMusicEngine> m_inner;
    TapQueue<GraphicsTapCall, 512> m_queue;
};