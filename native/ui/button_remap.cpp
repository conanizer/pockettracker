#include "ui/button_remap.h"

#include <algorithm>

namespace pt::ui {

namespace {

bool has(const std::vector<std::string>& names, const std::string& name) {
    return std::find(names.begin(), names.end(), name) != names.end();
}

bool any_in(const std::vector<std::string>& names, const std::vector<std::string>& of) {
    return std::any_of(names.begin(), names.end(), [&](const std::string& n) { return has(of, n); });
}

}  // namespace

const char* remap_button_label(Button b) {
    switch (b) {
        case Button::DPAD_UP:    return "UP";
        case Button::DPAD_DOWN:  return "DOWN";
        case Button::DPAD_LEFT:  return "LEFT";
        case Button::DPAD_RIGHT: return "RIGHT";
        default:                 return button_name(b);
    }
}

bool remap_essential(Button b) {
    // R leaves the screens the song is written on; the D-pad, A and B do the rest of the way.
    return is_dpad(b) || b == Button::A || b == Button::B || b == Button::R_SHIFT;
}

std::string remap_input_label(RemapDevice d, const std::string& name) {
    static constexpr struct { const char* name; const char* label; } PAD[] = {
        {"dpup", "D-UP"},         {"dpdown", "D-DOWN"},      {"dpleft", "D-LEFT"},
        {"dpright", "D-RIGHT"},   {"leftshoulder", "L1"},    {"rightshoulder", "R1"},
        {"lefttrigger", "L2"},    {"righttrigger", "R2"},    {"leftstick", "L3"},
        {"rightstick", "R3"},     {"back", "SELECT"},        {"guide", "MENU"},
    };
    if (d == RemapDevice::GAMEPAD)
        for (const auto& p : PAD)
            if (name == p.name) return p.label;
    std::string out = name;
    for (char& c : out)
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 32);
    return out;
}

const std::vector<std::string>& remap_inputs(const ButtonBindings& map, Button b) {
    static const std::vector<std::string> none;
    return map[b] ? *map[b] : none;
}

Button remap_owner(const ButtonBindings& map, const std::string& name) {
    for (const Button b : REMAP_ORDER)
        if (has(remap_inputs(map, b), name)) return b;
    return Button::COUNT;
}

bool remap_usable(const ButtonBindings& map) {
    std::vector<std::string> seen;
    for (const Button b : REMAP_ORDER) {
        if (!map[b] || (map[b]->empty() && remap_essential(b))) return false;
        for (const std::string& name : *map[b]) {
            if (name.empty() || has(seen, name)) return false;
            seen.push_back(name);
        }
    }
    return true;
}

std::vector<Button> remap_unset(const ButtonBindings& map) {
    std::vector<Button> out;
    for (const Button b : REMAP_ORDER)
        if (remap_inputs(map, b).empty()) out.push_back(b);
    return out;
}

void remap_put(ButtonBindings& map, Button b, int slot, const std::string& name) {
    if (!map[b]) map[b].emplace();
    std::vector<std::string>& mine = *map[b];
    const size_t at = std::min(static_cast<size_t>(slot), mine.size());

    const auto here = std::find(mine.begin(), mine.end(), name);
    if (here != mine.end()) {
        if (at < mine.size()) std::iter_swap(here, mine.begin() + static_cast<long>(at));
        return;
    }
    for (auto& other : map.keys)
        if (other) other->erase(std::remove(other->begin(), other->end(), name), other->end());
    if (at < mine.size()) mine[at] = name;
    else                  mine.push_back(name);
}

void RemapListener::start(const ButtonBindings (&cancel)[REMAP_DEVICE_COUNT]) {
    for (int i = 0; i < REMAP_DEVICE_COUNT; ++i) {
        devices_[i]        = Device{};
        devices_[i].start  = remap_inputs(cancel[i], Button::START);
        devices_[i].select = remap_inputs(cancel[i], Button::SELECT);
    }
}

RemapListener::Heard RemapListener::hear(RemapDevice d, const std::string& name, bool down) {
    Device& dev = devices_[static_cast<int>(d)];
    if (down) {
        if (has(dev.down, name)) return Heard::NOTHING;
        dev.alone = dev.down.empty();
        dev.down.push_back(name);
        return any_in(dev.down, dev.start) && any_in(dev.down, dev.select) ? Heard::CANCEL : Heard::NOTHING;
    }

    // ⚠️ A release whose press was not heard is the button that opened the box.
    const auto it = std::find(dev.down.begin(), dev.down.end(), name);
    if (it == dev.down.end()) return Heard::NOTHING;
    dev.down.erase(it);
    return dev.alone ? Heard::INPUT : Heard::NOTHING;
}

void RemapListener::forget() {
    for (Device& d : devices_) {
        d.down.clear();
        d.alone = true;
    }
}

}  // namespace pt::ui
