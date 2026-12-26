#pragma once

// BUTTON REMAP, from SETTINGS: which key or pad button presses each of the ten. MAIN and ALT are two inputs
// for the same button. The rows above the table pick the device, ask for all ten, or go back to the
// defaults.

#include "ui/button_remap.h"
#include "ui/canvas.h"
#include "ui/cursor.h"
#include "ui/platform_caps.h"
#include "ui/theme.h"

namespace pt::ui {

// The rows; from FIRST_BUTTON on, one per button in REMAP_ORDER.
namespace buttons_row {
inline constexpr int DEVICE       = 0;
inline constexpr int REMAP        = 1;
inline constexpr int RESET        = 2;
inline constexpr int FIRST_BUTTON = 3;
inline constexpr int COUNT        = FIRST_BUTTON + REMAP_ORDER_COUNT;
}  // namespace buttons_row

inline bool on_buttons_table(int row) {
    return row >= buttons_row::FIRST_BUTTON && row < buttons_row::COUNT;
}
inline Button buttons_row_button(int row) { return REMAP_ORDER[row - buttons_row::FIRST_BUTTON]; }

// Column 0 is the label; MAIN and ALT in the table, one cell above it.
inline int buttons_max_column(int row) { return on_buttons_table(row) ? 2 : 1; }

struct ButtonsState {
    const ButtonBindings& map;   // the one in force
    RemapDevice device       = RemapDevice::KEYBOARD;
    bool        choice       = false;   // both devices are here
    bool        custom       = false;   // changed in the app
    int         cursorRow    = 0;
    int         cursorColumn = 1;
    Theme       theme        = theme_classic();
};

class ButtonsModule {
public:
    static constexpr int WIDTH  = 510;
    static constexpr int HEIGHT = 392;

    void draw(Canvas& c, int x, int y, const ButtonsState& s) const;

    CursorContext cursor_context(const ButtonsState& s) const;
};

// The box that asks for an input, or counts the trial down.
void draw_button_remap(Canvas& c, const ButtonRemapState& s, const Theme& t);

}  // namespace pt::ui
