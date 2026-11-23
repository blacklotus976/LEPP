// Player.cpp -- see Player.h.
#include "Player.h"
#include "Os.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>

namespace med {

std::shared_ptr<Compiled> compileSong(const Doc& doc, const std::vector<RouteInfo>& available) {
    auto c = std::make_shared<Compiled>();
    // Where each layer sounds. A route that no longer exists falls back to the main engine.
    std::map<std::pair<int, int>, int> routeIndex;
    c->routeOfLayer.resize(doc.layers.size());
    for (size_t i = 0; i < doc.layers.size(); ++i) {
        int group = doc.layers[i].group, channel = doc.layers[i].channel, channels = 16;
        bool found = available.empty();
        for (const RouteInfo& r : available) if (r.group == group) { channels = std::max(1, r.channels); found = true; }
        if (!found) { group = 0; for (const RouteInfo& r : available) if (r.group == 0) channels = std::max(1, r.channels); }
        channel = std::clamp(channel, 0, channels - 1);
        auto key = std::make_pair(group, channel);
        auto it = routeIndex.find(key);
        if (it == routeIndex.end()) { it = routeIndex.emplace(key, (int)c->routes.size()).first; c->routes.push_back({ group, channel }); }
        c->routeOfLayer[i] = it->second;
    }
    std::vector<const Note*> notes;
    doc.collectPlayed(notes);
    c->spans.reserve(notes.size());
    c->events.reserve(notes.size() * 2);
    for (const Note* n : notes) {
        if (n->layer >= doc.layers.size()) continue;
        const double a = doc.beatToSec(n->start), b = std::max(a + 0.001, doc.beatToSec(n->end()));
        c->spans.push_back({ a, b, n->layer, n->pitch, (uint8_t)n->playVel() });
        c->events.push_back({ a, n->layer, n->pitch, (uint8_t)n->playVel(), true });
        c->events.push_back({ b, n->layer, n->pitch, 0, false });
        c->maxSpan = std::max(c->maxSpan, b - a);
        c->lengthSec = std::max(c->lengthSec, b);
    }
    // At the same moment a note ends before the next begins, or repeats would cut themselves.
    std::sort(c->events.begin(), c->events.end(), [](const Compiled::Ev& x, const Compiled::Ev& y) {
        return x.sec != y.sec ? x.sec < y.sec : (x.on != y.on ? !x.on : x.pitch < y.pitch);
    });
    std::sort(c->spans.begin(), c->spans.end(), [](const Compiled::Span& x, const Compiled::Span& y) { return x.start < y.start; });
    return c;
}

void Player::start(Sink sink) {
    m_sink = std::move(sink);
    for (auto& l : m_live) l.store(1001);
    for (auto& a : m_activity) a.store(0);
    m_run.store(true);
    m_thread = std::thread(&Player::run, this);
}
void Player::stop() {
    if (!m_run.exchange(false)) return;
    if (m_thread.joinable()) m_thread.join();
}
void Player::setSong(std::shared_ptr<Compiled> song) {
    std::lock_guard<std::mutex> lk(m_songMutex);
    m_pending = std::move(song);
    m_hasPending.store(true);
}
// The last request wins, however quickly they follow each other.
void Player::play() { m_wantStop.store(false); m_wantStart.store(true); }
void Player::pause() { m_wantStart.store(false); m_wantStop.store(true); }
void Player::seek(double sec) { m_seek.store(std::max(0.0, sec)); m_pos.store(std::max(0.0, sec)); }
void Player::setLayerLive(int layer, bool audible, float gain) {
    if (layer < 0 || layer >= kMaxLayers) return;
    m_live[layer].store(audible ? (uint32_t)std::lround(std::clamp(gain, 0.0f, 2.0f) * 1000.0f) + 1u : 0u, std::memory_order_relaxed);
}

void Player::noteOn(const Compiled& c, int layer, int pitch, int vel) {
    const uint32_t live = m_live[layer].load(std::memory_order_relaxed);
    if (live <= 1) return;
    const int route = c.routeOfLayer[(size_t)layer];
    const float v = std::min(1.0f, (float)vel / 127.0f * (float)(live - 1) / 1000.0f);
    const size_t key = (size_t)route * 128 + (size_t)pitch;
    const auto& dest = c.routes[(size_t)route];
    // Already held here: strike it again. One voice per pitch per route, always, because
    // only the last note holding a pitch sends its off, and a synth releases one voice per off.
    if (key < m_count.size() && m_count[key]++ > 0 && m_sink) m_sink(dest.group, dest.channel, pitch, 0.0f);
    m_sounding.push_back({ (uint16_t)layer, route, (uint8_t)pitch });
    m_activity[layer].fetch_add(1, std::memory_order_relaxed);
    if (m_sink) m_sink(dest.group, dest.channel, pitch, v);
}
void Player::noteOff(const Compiled& c, int layer, int pitch) {
    // Only the last note holding this pitch on this route lets it go: two layers
    // sharing an engine channel can no longer cut or strand each other.
    for (size_t i = 0; i < m_sounding.size(); ++i) {
        const Sounding s = m_sounding[i];
        if (s.layer != layer || s.pitch != pitch) continue;
        m_sounding[i] = m_sounding.back(); m_sounding.pop_back();
        m_activity[layer].fetch_sub(1, std::memory_order_relaxed);
        const size_t key = (size_t)s.route * 128 + (size_t)s.pitch;
        if (key < m_count.size() && --m_count[key] <= 0) {
            m_count[key] = 0;
            if (m_sink) m_sink(c.routes[(size_t)s.route].group, c.routes[(size_t)s.route].channel, pitch, 0.0f);
        }
        return;
    }
}
void Player::silenceLayer(const Compiled& c, int layer) {
    for (size_t i = m_sounding.size(); i-- > 0;)
        if (m_sounding[i].layer == layer) noteOff(c, layer, m_sounding[i].pitch);
}
void Player::allOff(const Compiled& c) {
    while (!m_sounding.empty()) noteOff(c, m_sounding.back().layer, m_sounding.back().pitch);
}
void Player::chase(const Compiled& c, double sec, int onlyLayer) {
    auto it = std::lower_bound(c.spans.begin(), c.spans.end(), sec - c.maxSpan, [](const Compiled::Span& s, double v) { return s.start < v; });
    for (; it != c.spans.end() && it->start < sec; ++it)
        if (it->end > sec + 0.02 && (onlyLayer < 0 || it->layer == onlyLayer)) noteOn(c, it->layer, it->pitch, it->vel);
}

void Player::run() {
    os::highResTimer(true);
    os::raiseThreadPriority();
    using Clock = std::chrono::steady_clock;
    std::shared_ptr<Compiled> song = std::make_shared<Compiled>();
    size_t next = 0;
    std::vector<uint32_t> liveSeen(kMaxLayers, 1001);
    auto last = Clock::now();
    const auto locate = [&](double sec) {
        return (size_t)(std::lower_bound(song->events.begin(), song->events.end(), sec, [](const Compiled::Ev& e, double v) { return e.sec < v; }) - song->events.begin());
    };
    while (m_run.load()) {
        const auto now = Clock::now();
        const double dt = std::chrono::duration<double>(now - last).count();
        last = now;

        if (m_hasPending.exchange(false)) {
            std::shared_ptr<Compiled> fresh;
            { std::lock_guard<std::mutex> lk(m_songMutex); fresh = std::move(m_pending); }
            if (fresh) {
                const bool wasPlaying = m_playing.load();
                allOff(*song);
                song = std::move(fresh);
                m_count.assign(song->routes.size() * 128, 0);
                next = locate(m_pos.load());
                if (wasPlaying) chase(*song, m_pos.load(), -1);
            }
        }
        const double sought = m_seek.exchange(-1.0);
        if (sought >= 0.0) {
            allOff(*song);
            m_pos.store(sought);
            next = locate(sought);
            if (m_playing.load()) chase(*song, sought, -1);
        }
        if (m_wantStart.exchange(false) && !m_playing.load()) {
            if (m_pos.load() >= song->lengthSec) m_pos.store(0.0);
            next = locate(m_pos.load());
            m_playing.store(true);
            chase(*song, m_pos.load(), -1);
        }
        if (m_wantStop.exchange(false) && m_playing.load()) {
            m_playing.store(false);
            allOff(*song);
            if (m_sink) m_sink(-1, 0, -1, 0.0f);   // and whatever else is held on the other side
        }
        // Mute, solo: a muted layer lets go at once, an unmuted one picks up what is held.
        const int layers = (int)std::min<size_t>(song->routeOfLayer.size(), kMaxLayers);
        for (int l = 0; l < layers; ++l) {
            const uint32_t live = m_live[l].load(std::memory_order_relaxed);
            if ((live <= 1) == (liveSeen[(size_t)l] <= 1)) { liveSeen[(size_t)l] = live; continue; }
            liveSeen[(size_t)l] = live;
            if (live <= 1) silenceLayer(*song, l);
            else if (m_playing.load()) chase(*song, m_pos.load(), l);
        }

        if (m_playing.load()) {
            const double pos = m_pos.load() + dt * m_speed.load();
            m_pos.store(pos);
            while (next < song->events.size() && song->events[next].sec <= pos) {
                const Compiled::Ev& e = song->events[next++];
                if (e.layer >= layers) continue;
                if (e.on) noteOn(*song, e.layer, e.pitch, e.vel);
                else noteOff(*song, e.layer, e.pitch);
            }
            if (!song->events.empty() && next >= song->events.size() && pos >= song->lengthSec + 0.5) {   // empty: its notes may still be on the way
                allOff(*song);
                if (m_sink) m_sink(-1, 0, -1, 0.0f);
                m_playing.store(false);
                m_pos.store(0.0);
                next = 0;
            }
        }
        os::sleepMs(1);
    }
    allOff(*song);
    os::highResTimer(false);
}

} // namespace med
