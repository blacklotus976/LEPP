// IVisualizable.h
#pragma once

#include <string>
#include <map>
#include <memory>
#include <atomic>
#include <functional>
#include "ImGuiPanel.h"
#include "imgui.h"
#include "IChannel.h"

class DefaultVisualPanel : public ImGuiPanel {
public:
    DefaultVisualPanel(std::function<void()> drawFn,
                       std::function<void()> closeFn)
        : m_drawFn(drawFn), m_closeFn(closeFn) {}

    void setChannelToggleFn(std::function<void()> fn) {
        m_channelToggleFn = fn;
    }

protected:
    void onFrame(ImGuiIO&, int W, int H) override {
        // Only draw the channel button if a toggle function was set
        if (m_channelToggleFn) {
            ImGui::SetCursorPos(ImVec2(ImGui::GetWindowWidth() - 180, 10));
            if (ImGui::Button("Channel Settings", ImVec2(160, 24))) {
                m_channelToggleFn();
            }
        }
        if (m_drawFn) m_drawFn();
    }

    void onClose() override {
        if (m_closeFn) m_closeFn();
    }

private:
    std::function<void()> m_drawFn;
    std::function<void()> m_closeFn;
    std::function<void()> m_channelToggleFn;
};

class IVisualizable {
public:
    virtual ~IVisualizable() = default;

    // ─── WRAPPER init – forces showScreen ──────────────────────────────────
    bool init(const std::map<std::string, std::string>& params,
              bool showScreen) {
        if (!init(params)) return false;

        m_showScreenRequested = showScreen;
        if (showScreen) showUI();
        else hideUI();
        return true;
    }

    // ─── REAL INIT – ENGINE IMPLEMENTS THIS ──────────────────────────────
    virtual bool init(const std::map<std::string, std::string>& params) = 0;



    // ─── SCREEN CONTROL ──────────────────────────────────────────────────
    virtual void showUI() {
        if (isUIVisible()) return;
        m_userClosed = false;
        if (createScreen()) {
            m_customScreenVisible = true;
            return;
        }
        createDefaultScreen();
        m_customScreenVisible = true;
    }

    virtual void hideUI() {
        if (!isUIVisible()) return;
        destroyScreen();
        destroyDefaultScreen();
        m_customScreenVisible = false;
    }

    virtual void toggleUI() {
        if (isUIVisible()) hideUI();
        else showUI();
    }

    virtual bool isUIVisible() const {
        // NOT `m_defaultPanel != nullptr` — the panel object can outlive its
        // window (native X-button close exits the panel's own thread
        // without anyone destroying the unique_ptr; see ImGuiPanel::onClose
        // and createDefaultScreen() below). isAlive() reflects whether the
        // window is really still there.
        return m_customScreenVisible || (m_defaultPanel && m_defaultPanel->isAlive());
    }

    void reopenUI() {
        m_userClosed = false;
        showUI();
    }

    // ─── CHANNEL UI ──────────────────────────────────────────────────────
    virtual void showChannelUI() {
        if (isChannelUIVisible()) return;
        if (createChannelScreen()) {
            m_channelVisible = true;
            return;
        }
        createDefaultChannelScreen();
        m_channelVisible = true;
    }

    virtual void hideChannelUI() {
        if (!isChannelUIVisible()) return;
        destroyChannelScreen();
        destroyDefaultChannelScreen();
        m_channelVisible = false;
    }

    virtual void toggleChannelUI() {
        if (isChannelUIVisible()) hideChannelUI();
        else showChannelUI();
    }

    virtual bool isChannelUIVisible() const {
        return m_channelVisible || (m_defaultChannelPanel && m_defaultChannelPanel->isAlive());
    }

    void reopenChannelUI() {
        showChannelUI();
    }

    void onScreenClosed() {
        m_customScreenVisible = false;
        m_userClosed = true;
    }

    void onChannelScreenClosed() {
        m_channelVisible = false;
    }

protected:
    // ─── OVERRIDE THESE TO PROVIDE CUSTOM SCREENS ──────────────────────
    virtual bool createScreen() { return false; }
    virtual void destroyScreen() {}

    virtual bool createChannelScreen() { return false; }
    virtual void destroyChannelScreen() {}

    virtual void drawCustomUI() {}
    virtual void drawCustomChannelUI() {}

private:
    // ─── DEFAULT SCREEN IMPLEMENTATIONS ──────────────────────────────────
    void createDefaultScreen() {
        if (m_defaultPanel && m_defaultPanel->isAlive()) return;
        if (m_defaultPanel) m_defaultPanel.reset(); // stale (natively closed) — safe here, we're not on its own thread
        auto drawFn = [this]() {
            // drawCustomUI() is the easy way to fill this default window;
            // the hint only shows when a component draws nothing at all.
            const float y0 = ImGui::GetCursorPosY();
            drawCustomUI();
            if (ImGui::GetCursorPosY() != y0) return;
            ImGui::TextColored(ImVec4(0.6f, 0.6f, 0.6f, 1.0f),
                            "No custom UI provided.");
            ImGui::TextColored(ImVec4(0.5f, 0.5f, 0.5f, 1.0f),
                            "Override createScreen() or drawCustomUI() to provide your own screen.");
        };
        auto closeFn = [this]() { onScreenClosed(); };
        m_defaultPanel = std::make_unique<DefaultVisualPanel>(drawFn, closeFn);

        // Automatically detect if the object also implements IChannel
        if (dynamic_cast<IChannel*>(this)) {
            m_defaultPanel->setChannelToggleFn([this]() { toggleChannelUI(); });
        }

        m_defaultPanel->start("LEPP - Default Settings", 800, 600);
        m_customScreenVisible = true;
    }

    void destroyDefaultScreen() {
        if (m_defaultPanel) {
            m_defaultPanel->stop();
            m_defaultPanel.reset();
        }
        m_customScreenVisible = false;
    }

    void createDefaultChannelScreen() {
        if (m_defaultChannelPanel && m_defaultChannelPanel->isAlive()) return;
        if (m_defaultChannelPanel) m_defaultChannelPanel.reset(); // stale — safe here, not its own thread
        auto drawFn = [this]() {
            ImGui::Text("Channel Settings");
            ImGui::Separator();
            drawCustomChannelUI();
            ImGui::TextColored(ImVec4(0.5f, 0.5f, 0.5f, 1.0f),
                               "No custom channel UI provided.");
        };
        auto closeFn = [this]() { onChannelScreenClosed(); };
        m_defaultChannelPanel = std::make_unique<DefaultVisualPanel>(drawFn, closeFn);
        m_defaultChannelPanel->start("LEPP - Channel Settings", 600, 400);
        m_channelVisible = true;
    }

    void destroyDefaultChannelScreen() {
        if (m_defaultChannelPanel) {
            m_defaultChannelPanel->stop();
            m_defaultChannelPanel.reset();
        }
        m_channelVisible = false;
    }

    // ─── STATE ────────────────────────────────────────────────────────────
    // atomic: onScreenClosed()/onChannelScreenClosed() can now fire from the
    // panel's own background thread (ImGuiPanel::onClose(), on a native
    // X-button close), while isUIVisible() etc. are read every frame from
    // the UI thread — these were a real (if narrow) data race before.
    std::unique_ptr<DefaultVisualPanel> m_defaultPanel;
    std::unique_ptr<DefaultVisualPanel> m_defaultChannelPanel;
    std::atomic<bool> m_customScreenVisible{false};
    std::atomic<bool> m_channelVisible{false};
    std::atomic<bool> m_userClosed{false};
    bool m_showScreenRequested = true;
};