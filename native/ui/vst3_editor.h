#pragma once

// The VST3 editor over the INSTRUMENT screen: the plug-in list when the slot is empty (or LOAD is
// pressed), and the plug-in's parameter list once one is loaded. A=choose / arm, B=close,
// ←/→=value, START=the plug-in's own window.

#include <cstdint>
#include <string>
#include <vector>

namespace pt::ui {

struct Vst3EditorState {
    bool isOpen  = false;
    bool picking = false;   // the plug-in list; false: the parameter list
    int  instrumentId = -1;
    int  cursor = 0;
    int  top    = 0;

    // picking
    std::vector<std::string> paths;   // the .vst3 bundles
    std::vector<std::string> names;   // their display names

    // parameters
    std::vector<uint32_t>    ids;
    std::vector<std::string> titles;
    std::vector<std::string> values;
    int armedParam = -1;             // the id AUS/AUF drives, -1 = none
};

inline constexpr int VST3_EDITOR_ROWS = 12;

// Move the cursor by `delta` rows (wrapping) or a page (clamped), keeping `top` in view.
inline void vst3_editor_move(Vst3EditorState& s, int delta, bool page) {
    const int count = s.picking ? static_cast<int>(s.paths.size()) : static_cast<int>(s.ids.size());
    if (count <= 0) { s.cursor = 0; s.top = 0; return; }
    if (page) {
        s.cursor += delta;
        if (s.cursor < 0) s.cursor = 0;
        if (s.cursor >= count) s.cursor = count - 1;
    } else {
        s.cursor = ((s.cursor + delta) % count + count) % count;
    }
    if (s.cursor < s.top) s.top = s.cursor;
    if (s.cursor >= s.top + VST3_EDITOR_ROWS) s.top = s.cursor - VST3_EDITOR_ROWS + 1;
}

}  // namespace pt::ui
