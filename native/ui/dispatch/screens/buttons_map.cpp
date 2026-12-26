// BUTTON REMAP: its table, the box that asks for an input, and the trial of a new map (ui/button_remap.h).

#include "ui/dispatch/dispatch_common.h"

#include "ui/navigation.h"
#include "ui/settings_store.h"

#include <algorithm>
#include <string>

namespace pt::ui {

using Mode = ButtonRemapState::Mode;

// ─── The buttons ─────────────────────────────────────────────────────────────────────────────────

GestureResult InputDispatcher::buttons_screen(Gesture g) {
    switch (g) {
        case Gesture::A:   buttons_action();  return GestureResult::TAKEN;
        case Gesture::A_B: buttons_clear();   return GestureResult::TAKEN;
        case Gesture::B:   buttons_leave();   return GestureResult::TAKEN;
        default:           return GestureResult::PASS;
    }
}

// Real inputs do not come this way while one is asked for: what does is an on-screen button.
GestureResult InputDispatcher::button_remap_layer(Gesture g) {
    ButtonRemapState& r = s_.buttons;
    switch (g) {
        case Gesture::A:
            if (r.mode == Mode::TRIAL) remap_keep();
            break;
        case Gesture::B: remap_cancel(); break;
        case Gesture::STOP_PREVIEW: return GestureResult::PASS;
        default: break;
    }
    return GestureResult::TAKEN;
}

void InputDispatcher::enter_buttons() {
    if (!remap_device_here(s_, s_.buttons.device))
        s_.buttons.device = remap_device_here(s_, RemapDevice::KEYBOARD) ? RemapDevice::KEYBOARD
                                                                          : RemapDevice::GAMEPAD;
    go_to_screen(s_, {ScreenType::BUTTONS, s_.previousColumn});
}

void InputDispatcher::buttons_action() {
    ButtonRemapState& r   = s_.buttons;
    const int         row = s_.buttonsCursor.row;
    if (row == buttons_row::RESET) {
        if (remap_saved(s_, r.device)) s_.confirm.open(ConfirmDialogState::Kind::BUTTONS_RESET);
        else                           set_status(s_, "ALREADY THE DEFAULT", true);
        return;
    }
    if (row == buttons_row::REMAP) {
        r.draft = ButtonBindings{};
        r.step  = 0;
        remap_listen(Mode::WALK);
    } else if (on_buttons_table(row)) {
        r.target = buttons_row_button(row);
        r.slot   = s_.buttonsCursor.column == 2 ? 1 : 0;
        remap_listen(Mode::CELL);
    }
}

// A+B: the cell's input goes. ALT takes MAIN's place, and on ALT the ones past it go too.
void InputDispatcher::buttons_clear() {
    if (!on_buttons_table(s_.buttonsCursor.row)) return;
    const Button   b    = buttons_row_button(s_.buttonsCursor.row);
    const size_t   slot = s_.buttonsCursor.column == 2 ? 1 : 0;
    ButtonBindings map  = buttons_in_force(s_, s_.buttons.device);
    std::vector<std::string>& mine = *map[b];
    if (slot >= mine.size()) return;
    if (mine.size() == 1 && remap_essential(b)) {
        set_status(s_, std::string(remap_button_label(b)) + " NEEDS A BUTTON", false);
        return;
    }
    if (slot == 0) mine.erase(mine.begin());
    else           mine.resize(1);
    remap_save(std::move(map));
}

// B asks first where a map made here leaves a button with nothing.
void InputDispatcher::buttons_leave() {
    for (const RemapDevice d : {s_.buttons.device, RemapDevice::KEYBOARD, RemapDevice::GAMEPAD}) {
        if (!remap_device_here(s_, d) || !remap_saved(s_, d)) continue;
        const std::vector<Button> unset = remap_unset(buttons_in_force(s_, d));
        if (unset.empty()) continue;
        std::string names;
        for (const Button b : unset) names += (names.empty() ? "" : ", ") + std::string(remap_button_label(b));
        // The cursor is where YES leaves it.
        s_.buttons.device = d;
        for (int i = 0; i < REMAP_ORDER_COUNT; ++i)
            if (REMAP_ORDER[i] == unset[0]) s_.buttonsCursor = {buttons_row::FIRST_BUTTON + i, 1};
        s_.confirm.open(ConfirmDialogState::Kind::BUTTONS_UNSET);
        s_.confirm.lines = {names, "GO BACK AND SET THEM?"};
        return;
    }
    leave_to(ScreenType::SETTINGS);
}

// ─── Asking for an input ─────────────────────────────────────────────────────────────────────────

void InputDispatcher::remap_listen(Mode mode) {
    ButtonRemapState& r = s_.buttons;
    r.mode = mode;
    r.note.clear();

    // START+SELECT as they are now; where either has no input, as they were by default.
    ButtonBindings cancel[REMAP_DEVICE_COUNT];
    for (int i = 0; i < REMAP_DEVICE_COUNT; ++i) {
        const ButtonBindings& now = buttons_in_force(s_, static_cast<RemapDevice>(i));
        const bool whole = !remap_inputs(now, Button::START).empty() && !remap_inputs(now, Button::SELECT).empty();
        cancel[i] = whole ? now : r.base[i];
    }
    remapListener_.start(cancel);

    const ButtonBindings& mine   = cancel[static_cast<int>(r.device)];
    const auto&           start  = remap_inputs(mine, Button::START);
    const auto&           select = remap_inputs(mine, Button::SELECT);
    r.cancelHint = start.empty() || select.empty() ? ""
                       : remap_input_label(r.device, start[0]) + " + " + remap_input_label(r.device, select[0]);
}

void InputDispatcher::on_raw_input(RemapDevice device, const std::string& name, bool down) {
    ButtonRemapState& r = s_.buttons;
    if (!r.listening()) return;
    switch (remapListener_.hear(device, name, down)) {
        case RemapListener::Heard::CANCEL: remap_cancel(); break;
        case RemapListener::Heard::INPUT:
            if (device != r.device) break;
            if (name.empty()) r.note = "THAT KEY HAS NO NAME";
            else              remap_answer(name);
            break;
        case RemapListener::Heard::NOTHING: break;
    }
}

void InputDispatcher::remap_answer(const std::string& name) {
    ButtonRemapState& r = s_.buttons;
    const std::string input = remap_input_label(r.device, name);

    if (r.mode == Mode::WALK) {
        if (const Button owner = remap_owner(r.draft, name); owner != Button::COUNT) {
            r.note = input + " IS ALREADY " + remap_button_label(owner);
            return;
        }
        r.note.clear();
        remap_put(r.draft, r.asked(), 0, name);
        if (++r.step < REMAP_ORDER_COUNT) return;
        r.step         = 0;
        r.mode         = Mode::TRIAL;
        remapTrialEnd_ = now_ms_ + ButtonRemapState::TRIAL_MS;
        r.secondsLeft  = ButtonRemapState::TRIAL_MS / 1000;
        ++r.revision;
        return;
    }

    ButtonBindings map   = buttons_in_force(s_, r.device);
    const Button   owner = remap_owner(map, name);
    if (owner == Button::COUNT || owner == r.target) {
        remap_put(map, r.target, r.slot, name);
        r.mode = Mode::OFF;
        remap_save(std::move(map));
        return;
    }

    const std::string loser = remap_button_label(owner);
    const bool        last  = remap_inputs(map, owner).size() == 1;
    if (last && remap_essential(owner)) {
        r.note = input + " IS THE ONLY " + loser;
        return;
    }
    r.mode         = Mode::OFF;
    r.pendingInput = name;
    s_.confirm.open(ConfirmDialogState::Kind::BUTTON_TAKEN);
    s_.confirm.lines = {input + " IS " + loser + " NOW"};
    if (last) s_.confirm.lines.push_back(loser + " WILL HAVE NO BUTTON");
    s_.confirm.lines.push_back("MOVE IT TO " + std::string(remap_button_label(r.target)) + "?");
}

// The question's YES.
void InputDispatcher::remap_take_pending() {
    ButtonRemapState& r   = s_.buttons;
    ButtonBindings    map = buttons_in_force(s_, r.device);
    remap_put(map, r.target, r.slot, r.pendingInput);
    r.pendingInput.clear();
    remap_save(std::move(map));
}

void InputDispatcher::remap_cancel() {
    ButtonRemapState& r = s_.buttons;
    if (!r.open()) return;
    if (r.mode == Mode::TRIAL) ++r.revision;   // the old map is back in force
    r.mode = Mode::OFF;
    set_status(s_, "BUTTONS NOT CHANGED", true);
}

// ─── The trial, and saving ───────────────────────────────────────────────────────────────────────

void InputDispatcher::remap_keep() {
    s_.buttons.mode = Mode::OFF;
    remap_save(s_.buttons.draft);
}

void InputDispatcher::run_remap_clock() {
    ButtonRemapState& r = s_.buttons;
    if (!r.open()) return;
    // The pad was unplugged: its map can neither be answered nor tried.
    if (!remap_device_here(s_, r.device)) { remap_cancel(); return; }
    if (r.mode != Mode::TRIAL) return;
    const long long left = remapTrialEnd_ - now_ms_;
    if (left <= 0) remap_cancel();
    else           r.secondsLeft = static_cast<int>((left + 999) / 1000);
}

// ⚠️ Written now, not at quit: a handheld switched off at the power button never gets there.
void InputDispatcher::remap_save(ButtonBindings map) {
    // Only where config.json left a button with nothing: that one has to be set before the rest is kept.
    if (!remap_usable(map)) {
        for (const Button b : remap_unset(map))
            if (remap_essential(b)) {
                set_status(s_, std::string("SET ") + remap_button_label(b) + " FIRST", false);
                break;
            }
        return;
    }
    s_.settings.remap[static_cast<int>(s_.buttons.device)] = std::move(map);
    ++s_.buttons.revision;
    const bool ok = save_settings_if_changed(fs_, s_.settings, s_.theme) != SettingsWrite::FAILED;
    set_status(s_, ok ? "BUTTONS SAVED" : "BUTTONS: SAVE FAILED", ok);
}

void InputDispatcher::remap_reset() {
    s_.settings.remap[static_cast<int>(s_.buttons.device)] = ButtonBindings{};
    ++s_.buttons.revision;
    const bool ok = save_settings_if_changed(fs_, s_.settings, s_.theme) != SettingsWrite::FAILED;
    set_status(s_, ok ? "BUTTONS RESET" : "BUTTONS: SAVE FAILED", ok);
}

// ─── The cursor and the edit ─────────────────────────────────────────────────────────────────────

CursorContext InputDispatcher::buttons_context() const {
    ButtonsState bs{buttons_in_force(s_, s_.buttons.device)};
    bs.device       = s_.buttons.device;
    bs.choice       = remap_device_here(s_, RemapDevice::KEYBOARD) && remap_device_here(s_, RemapDevice::GAMEPAD);
    bs.cursorRow    = s_.buttonsCursor.row;
    bs.cursorColumn = s_.buttonsCursor.column;
    return buttons_.cursor_context(bs);
}

// Only DEVICE is a value. ⚠️ Not the song's: false, so it never dirties it.
bool InputDispatcher::buttons_edit(const InputAction& action) {
    if (action.type == ActionType::SET_VALUE && s_.buttonsCursor.row == buttons_row::DEVICE)
        s_.buttons.device = action.value > 0 ? RemapDevice::GAMEPAD : RemapDevice::KEYBOARD;
    return false;
}

}  // namespace pt::ui
