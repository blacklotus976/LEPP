// AudioApiSettingsPanel.h
// The settings screen every audio API opens from its SHOW button (Win32Panel:
// own thread, never touches the audio thread). A row per setting -- left-click
// cycles forward, right-click backward -- a live status block, and:
//   APPLY & RESTART : stores the choices (ComponentRegistry overrides, persisted
//                     in %APPDATA%\LEPP\audio_api_settings.json) and asks the
//                     Runtime to rebuild this API with them on the host thread.
//   RESET           : back to apiconfig.json's values.
// Extra buttons (e.g. "open the ASIO driver's panel") are plain callbacks.
#pragma once
#include "Win32Panel.h"
#include "AudioApiSettingsStore.h"
#include <functional>
#include <string>
#include <vector>
#include <mutex>
#include <algorithm>

class AudioApiSettingsPanel : public Win32Panel {
public:
    struct Field {
        std::string key, label, tooltip;
        std::vector<std::string> values;   // what is stored in the params
        std::vector<std::string> labels;   // what is shown (same size as values)
        int sel = 0;
    };
    struct Action { std::string label; std::function<void()> run; };

    AudioApiSettingsPanel(std::string apiName, std::vector<Field> fields,
                          std::function<std::vector<std::string>()> status,
                          std::vector<Action> actions = {})
        : m_api(std::move(apiName)), m_fields(std::move(fields)),
          m_status(std::move(status)), m_actions(std::move(actions)) {}
    // An INPUT (not an output) uses the same screen: its settings are stored
    // under `category`, and APPLY calls `onApply` (which restarts that input)
    // instead of asking the Runtime to rebuild the audio output.
    void setInputMode(std::string category, std::string title, std::function<void()> onApply) {
        m_category = std::move(category); m_title = std::move(title); m_onApply = std::move(onApply);
    }

    // Picks the option matching `current` (or keeps `fallback` selected).
    static void select(Field& f, const std::string& current) {
        for (size_t i = 0; i < f.values.size(); ++i) if (f.values[i] == current) { f.sel = (int)i; return; }
        if (!current.empty()) {   // a value not in the list: show it as-is, keep it selectable
            f.values.insert(f.values.begin(), current);
            f.labels.insert(f.labels.begin(), current);
            f.sel = 0;
        }
    }

protected:
    void onPaint(HDC dc, int W, int H) override {
        const bool l = m_lDown.load(), r = m_rDown.load();
        const bool lClick = l && !m_prevL, rClick = r && !m_prevR;
        m_prevL = l; m_prevR = r;
        const int mx = m_mx.load(), my = m_my.load();
        auto in = [&](int x, int y, int w, int h) { return mx >= x && mx <= x + w && my >= y && my <= y + h; };

        fillRect(dc, 0, 0, W, H, RGB(12, 16, 28));
        fillRect(dc, 8, 8, W - 8, 34, RGB(10, 20, 40));
        frameRect(dc, 8, 8, W - 8, 34, RGB(0, 160, 220));
        text(dc, 16, 13, m_api + "  --  " + m_title, RGB(120, 235, 255), 15, FW_BOLD);

        std::string tip;
        int y = 48;
        const int cx = 230, cw = W - cx - 24;
        for (auto& f : m_fields) {
            text(dc, 16, y + 3, f.label, RGB(180, 200, 220), 13);
            const bool hot = in(cx, y, cw, 22);
            fillRect(dc, cx, y, cx + cw, y + 22, hot ? RGB(50, 60, 80) : RGB(30, 36, 50));
            frameRect(dc, cx, y, cx + cw, y + 22, RGB(100, 140, 180));
            const std::string shown = f.labels.empty() ? "" : f.labels[(size_t)f.sel];
            text(dc, cx + 8, y + 4, shown, RGB(220, 235, 255), 13);
            if (!f.values.empty() && hot) {
                if (lClick) f.sel = (f.sel + 1) % (int)f.values.size();
                if (rClick) f.sel = (f.sel + (int)f.values.size() - 1) % (int)f.values.size();
            }
            if (in(16, y, cx - 20, 22) || hot) tip = f.tooltip;
            y += 30;
        }

        y += 6;
        auto button = [&](int x, int w, const std::string& s, COLORREF edge) {
            const bool hot = in(x, y, w, 28);
            fillRect(dc, x, y, x + w, y + 28, hot ? RGB(0, 90, 60) : RGB(20, 50, 40));
            frameRect(dc, x, y, x + w, y + 28, edge);
            text(dc, x + 12, y + 6, s, RGB(210, 255, 225), 13, FW_BOLD);
            return hot && lClick;
        };
        if (button(16, 190, "APPLY & RESTART", RGB(0, 200, 120))) {
            for (const auto& f : m_fields)
                if (!f.values.empty()) AudioApiSettings::set(m_category, m_api, f.key, f.values[(size_t)f.sel]);
            AudioApiSettings::setStatus("Applying...");
            if (m_onApply) m_onApply(); else AudioApiSettings::requestReapply();
        }
        if (button(216, 190, "RESET TO DEFAULTS", RGB(200, 160, 60))) {
            AudioApiSettings::clear(m_category, m_api);
            AudioApiSettings::setStatus("Resetting...");
            if (m_onApply) m_onApply(); else AudioApiSettings::requestReapply();
        }
        int ax = 416;
        for (auto& a : m_actions) {
            const int w = (int)a.label.size() * 8 + 26;
            if (button(ax, w, a.label, RGB(100, 160, 220)) && a.run) a.run();
            ax += w + 10;
        }

        y += 44;
        text(dc, 16, y, "Status", RGB(200, 180, 120), 13, FW_BOLD);
        y += 20;
        if (m_status) for (const auto& line : m_status()) { text(dc, 16, y, line, RGB(150, 210, 170), 12); y += 17; }
        const std::string last = AudioApiSettings::statusText();
        if (!last.empty()) { y += 4; text(dc, 16, y, "Last apply: " + last, last == "Applied." ? RGB(150, 230, 160) : RGB(240, 170, 110), 12); y += 17; }
        text(dc, 16, H - 22, "Left-click a value to cycle forward, right-click backward. Changes take effect on APPLY.", RGB(90, 110, 140), 11);

        if (!tip.empty()) {
            const int tw = std::min(W - 24, (int)tip.size() * 7 + 20), tx = std::max(8, std::min(mx + 12, W - tw - 8)), ty = std::max(8, my - 30);
            fillRect(dc, tx, ty, tx + tw, ty + 24, RGB(20, 30, 50));
            frameRect(dc, tx, ty, tx + tw, ty + 24, RGB(200, 220, 255));
            text(dc, tx + 8, ty + 5, tip, RGB(220, 240, 255), 12);
        }
    }

private:
    std::string m_api;
    std::vector<Field> m_fields;
    std::function<std::vector<std::string>()> m_status;
    std::vector<Action> m_actions;
    std::string m_category = "AUDIO_DRIVERS", m_title = "audio output settings";
    std::function<void()> m_onApply;
    bool m_prevL = false, m_prevR = false;
};
