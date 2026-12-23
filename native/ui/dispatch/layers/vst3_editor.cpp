// The VST3 editor over the INSTRUMENT screen: choosing the plug-in a VST3 slot hosts, then moving its
// parameters, arming the one AUS/AUF drives and opening the plug-in's own window.
#include "ui/dispatch/dispatch_common.h"

#include <algorithm>
#include <cstdlib>
#include <string>
#include <vector>

#if PT_VST3
#include <filesystem>
#endif

namespace pt::ui {

void InputDispatcher::open_vst3_editor(int instrumentId, bool pickPlugin) {
    Vst3EditorState& e = s_.vst3Editor;
    e = Vst3EditorState{};
    e.isOpen       = true;
    e.instrumentId = instrumentId;
    e.picking      = pickPlugin || host_.vst3_param_count(instrumentId) == 0;

    if (e.picking) {
#if PT_VST3
        namespace fs = std::filesystem;
        std::vector<std::string> dirs;
        if (const char* home = std::getenv("HOME")) dirs.push_back(std::string(home) + "/.vst3");
        dirs.push_back("/usr/lib/vst3");
        dirs.push_back("/usr/local/lib/vst3");
        dirs.push_back("/usr/lib/x86_64-linux-gnu/vst3");
        // Where the slot's own plug-in lives, so a re-pick can reach it.
        const songcore::Instrument& ins =
            host_.project().instruments[static_cast<size_t>(instrumentId)];
        if (ins.vst3Path.has_value()) {
            const std::string parent = fs::path(*ins.vst3Path).parent_path().string();
            if (!parent.empty()) dirs.push_back(parent);
        }

        std::vector<std::pair<std::string, std::string>> found;   // name, path
        for (const std::string& dir : dirs) {
            std::error_code ec;
            for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
                std::error_code entryEc;
                if (!it->is_directory(entryEc) || entryEc) continue;
                const std::string path = it->path().string();
                if (path.size() < 5 || path.compare(path.size() - 5, 5, ".vst3") != 0) continue;
                found.emplace_back(it->path().stem().string(), path);
            }
        }
        std::sort(found.begin(), found.end());
        found.erase(std::unique(found.begin(), found.end()), found.end());
        for (const auto& f : found) { e.names.push_back(f.first); e.paths.push_back(f.second); }
#endif
    }
    vst3_editor_refresh();
}

// The parameter list, from the plug-in's controller: names once, the visible values every frame,
// and the armed AUS target.
void InputDispatcher::vst3_editor_refresh() {
    Vst3EditorState& e = s_.vst3Editor;
    if (!e.isOpen || e.picking) return;
    const int id = e.instrumentId;
    const int count = host_.vst3_param_count(id);

    if (static_cast<int>(e.ids.size()) != count) {
        e.ids.clear();
        e.titles.clear();
        e.values.clear();
        for (int i = 0; i < count; ++i) {
            uint32_t paramId = 0;
            std::string title, units;
            double value = 0.0;
            if (!host_.vst3_param_info(id, i, &paramId, &title, &units, &value)) continue;
            e.ids.push_back(paramId);
            e.titles.push_back(title.empty() ? ("PARAM " + std::to_string(paramId)) : title);
            e.values.emplace_back();
        }
    }
    // Formatting a value is the plug-in's own work: only the rows the box draws.
    for (int i = e.top; i < count && i < e.top + VST3_EDITOR_ROWS; ++i)
        e.values[static_cast<size_t>(i)] = host_.vst3_param_display(id, i);

    e.armedParam = host_.project().instruments[static_cast<size_t>(id)].vst3AutomationParam;
    const int n = static_cast<int>(e.ids.size());
    if (e.cursor >= n) e.cursor = n > 0 ? n - 1 : 0;
    if (e.top > e.cursor) e.top = e.cursor;
    if (e.cursor >= e.top + VST3_EDITOR_ROWS) e.top = e.cursor - VST3_EDITOR_ROWS + 1;
    if (e.top < 0) e.top = 0;
}

// ←/→ on a parameter: one step of its own resolution (a switch snaps, a continuous knob is 1/128).
void InputDispatcher::vst3_editor_nudge(int delta) {
    Vst3EditorState& e = s_.vst3Editor;
    if (e.picking || e.cursor < 0 || e.cursor >= static_cast<int>(e.ids.size())) return;
    uint32_t paramId = 0;
    std::string title, units;
    double value = 0.0;
    if (!host_.vst3_param_info(e.instrumentId, e.cursor, &paramId, &title, &units, &value)) return;
    double next = std::clamp(value + delta / 128.0, 0.0, 1.0);
    host_.set_vst3_param(e.instrumentId, paramId, next);
    mark_modified();
    vst3_editor_refresh();
}

GestureResult InputDispatcher::vst3_editor_layer(Gesture g) {
    Vst3EditorState& e = s_.vst3Editor;
    switch (g) {
        case Gesture::DPAD_UP:    vst3_editor_move(e, -1, false); break;
        case Gesture::DPAD_DOWN:  vst3_editor_move(e, +1, false); break;
        case Gesture::DPAD_LEFT:
            if (!e.picking) vst3_editor_nudge(-4);
            break;
        case Gesture::DPAD_RIGHT:
            if (!e.picking) vst3_editor_nudge(+4);
            break;
        case Gesture::B_UP:      vst3_editor_move(e, -VST3_EDITOR_ROWS, true); break;
        case Gesture::B_DOWN:    vst3_editor_move(e, +VST3_EDITOR_ROWS, true); break;

        case Gesture::A:
        case Gesture::A_A:
            if (e.picking) {
                if (e.cursor >= 0 && e.cursor < static_cast<int>(e.paths.size()) &&
                    host_.load_vst3(e.instrumentId, e.paths[static_cast<size_t>(e.cursor)])) {
                    e.picking = false;
                    e.cursor  = 0;
                    e.top     = 0;
                    mark_modified();
                }
            } else if (e.cursor >= 0 && e.cursor < static_cast<int>(e.ids.size())) {
                // Arm (or disarm) the parameter AUS/AUF moves.
                const uint32_t id = e.ids[static_cast<size_t>(e.cursor)];
                const uint32_t next =
                    static_cast<uint32_t>(e.armedParam) == id ? 0xFFFFFFFFu : id;
                host_.set_vst3_automation_param(e.instrumentId, next);
                mark_modified();
            }
            vst3_editor_refresh();
            break;

        // The plug-in's own window, over everything.
        case Gesture::A_START:
            if (!e.picking) {
                if (host_.vst3_editor_open(e.instrumentId)) host_.close_vst3_editor(e.instrumentId);
                else                                       host_.open_vst3_editor(e.instrumentId);
            }
            break;

        case Gesture::B:
            // Back to the parameters from a re-pick; otherwise close.
            if (e.picking && host_.vst3_param_count(e.instrumentId) > 0) {
                e.picking = false;
                vst3_editor_refresh();
            } else {
                host_.close_vst3_editor(e.instrumentId);
                s_.vst3Editor = Vst3EditorState{};
            }
            break;

        case Gesture::STOP_PREVIEW: return GestureResult::PASS;
        default: break;
    }
    return GestureResult::TAKEN;
}

}  // namespace pt::ui
