#pragma once

// SETTINGS > BTN REMAP: which key or pad button presses each of the ten, changed in the app. No SDL here:
// inputs are the names config.json uses ("K", "Left Shift", "leftshoulder"); the shell reports what went
// down and up, and turns the maps into codes.
//
// Three maps, the first one that exists in force: the one on trial, the one saved in settings.json, and
// the base (the defaults as config.json edited them). ⚠️ config.json is never written.

#include "ui/input_config.h"

#include <string>
#include <utility>
#include <vector>

namespace pt::ui {

enum class RemapDevice { KEYBOARD, GAMEPAD };
inline constexpr int REMAP_DEVICE_COUNT = 2;

inline const char* remap_device_name(RemapDevice d) {
    return d == RemapDevice::KEYBOARD ? "KEYBOARD" : "GAMEPAD";
}

// The buttons in the order they are listed and asked for.
inline constexpr Button REMAP_ORDER[] = {
    Button::DPAD_UP, Button::DPAD_DOWN, Button::DPAD_LEFT, Button::DPAD_RIGHT, Button::A,
    Button::B,       Button::L_SHIFT,   Button::R_SHIFT,   Button::SELECT,     Button::START,
};
inline constexpr int REMAP_ORDER_COUNT = static_cast<int>(sizeof(REMAP_ORDER) / sizeof(REMAP_ORDER[0]));
static_assert(REMAP_ORDER_COUNT == static_cast<int>(Button::COUNT));

// "UP", "A", "SELECT".
const char* remap_button_label(Button b);

// ⚠️ Without one of these nobody gets back to SETTINGS to put it right: they always keep an input.
bool remap_essential(Button b);

// An input as printed: "leftshoulder" is L1. A key's name in capitals.
std::string remap_input_label(RemapDevice d, const std::string& name);

// The inputs of `b`; empty where it has none.
const std::vector<std::string>& remap_inputs(const ButtonBindings& map, Button b);

// Who has `name`; COUNT for nobody.
Button remap_owner(const ButtonBindings& map, const std::string& name);

// Every button listed, the essential ones with an input, and no input on two buttons. A saved map that
// is not whole is not used.
bool remap_usable(const ButtonBindings& map);

// The buttons with no input, in order.
std::vector<Button> remap_unset(const ButtonBindings& map);

// `name` onto `b`'s MAIN (slot 0) or ALT (slot 1), taken from whoever has it. Already on `b`'s other
// slot, the two change places.
void remap_put(ButtonBindings& map, Button b, int slot, const std::string& name);

// What is down on each device while an input is asked for. An input counts on its RELEASE, if nothing
// else of its device was down with it, so START and SELECT can be answers and START+SELECT still cancel.
class RemapListener {
public:
    enum class Heard { NOTHING, INPUT, CANCEL };

    // `cancel` is the map START+SELECT is read from, per device.
    void start(const ButtonBindings (&cancel)[REMAP_DEVICE_COUNT]);

    // One input went down or up; INPUT means `name` is the answer.
    Heard hear(RemapDevice d, const std::string& name, bool down);

    // The window lost the focus: the releases will not come.
    void forget();

private:
    struct Device {
        std::vector<std::string> down;
        bool                     alone = true;   // nothing else since the first went down
        std::vector<std::string> start, select;
    };
    Device devices_[REMAP_DEVICE_COUNT];
};

// The box over BUTTON REMAP while an input is asked for or a new map is on trial.
struct ButtonRemapState {
    enum class Mode {
        OFF,
        CELL,   // one cell
        WALK,   // all ten in turn, into `draft`
        TRIAL,  // `draft` is in force until A keeps it or the time runs out
    };
    static constexpr int TRIAL_MS = 10000;

    // ── The screen ───────────────────────────────────────────────────────────────────────────────
    RemapDevice    device = RemapDevice::KEYBOARD;   // the one shown

    // The defaults as config.json edited them, all ten listed. Set once by the shell.
    ButtonBindings base[REMAP_DEVICE_COUNT];

    // Raised whenever the maps in force change; the shell compares it.
    int revision = 0;

    // ── The box ──────────────────────────────────────────────────────────────────────────────────
    Mode           mode = Mode::OFF;
    Button         target = Button::A;   // CELL
    int            slot = 0;             // CELL: 0 MAIN, 1 ALT
    int            step = 0;             // WALK: an index into REMAP_ORDER
    ButtonBindings draft;
    std::string    note;                 // why the last input was refused
    std::string    cancelHint;           // "SPACE + LEFT SHIFT"
    int            secondsLeft = 0;      // TRIAL

    // An input another button has, waiting for the question's answer.
    std::string    pendingInput;

    bool open() const { return mode != Mode::OFF; }
    // Raw inputs are asked for. ⚠️ They are then not button presses.
    bool listening() const { return mode == Mode::CELL || mode == Mode::WALK; }

    // The button being asked for.
    Button asked() const { return mode == Mode::WALK ? REMAP_ORDER[step] : target; }
};

}  // namespace pt::ui
