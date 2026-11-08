// PanelSwitch.h
// How a classic window (ImGui or GDI) learns it should offer "New graphics":
// IVisualizable::showUI sets this on its own thread around createScreen(), and
// the panel's start(), on that same thread, copies it. Panels nobody opened that
// way (games, settings) find it empty and show no button.
#pragma once
#include <functional>

inline std::function<void()>& lepp_panel_switch_fn() {
    thread_local std::function<void()> fn;
    return fn;
}
