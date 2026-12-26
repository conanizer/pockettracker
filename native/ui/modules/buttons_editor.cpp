#include "ui/modules/buttons_editor.h"

#include <string>

#include "ui/helpers.h"

namespace pt::ui {

namespace {

constexpr int NAME_X = 10;
constexpr int MAIN_X = 142;
constexpr int ALT_X  = 326;

constexpr int CELL_CHARS = (ALT_X - MAIN_X) / CHAR_W;   // 10: "LEFT SHIFT"

// A gap and the table's header row stand between the actions and the buttons.
int row_y(int row) {
    return HEADER_Y + (row + (row >= buttons_row::FIRST_BUTTON ? 2 : 0)) * ROW_HEIGHT;
}

}  // namespace

void ButtonsModule::draw(Canvas& c, int x, int y, const ButtonsState& s) const {
    const Theme& t = s.theme;
    c.fill_rect(x, y, WIDTH, HEIGHT, t.background);
    c.label("BUTTON REMAP", x + NAME_X, y + TEXT_PADDING, t.textTitle);

    const auto text_y = [&](int row) { return y + row_y(row) + TEXT_PADDING; };
    const auto action = [&](int row, const char* name, const std::string& value) {
        const bool on = s.cursorRow == row;
        draw_cell_label(c, name, x + NAME_X, text_y(row), on, t);
        draw_cursor_cell(c, c.cased(value), x + MAIN_X, text_y(row), on, t.textValue, t);
    };
    action(buttons_row::DEVICE, "DEVICE", remap_device_name(s.device));
    action(buttons_row::REMAP, "REMAP", "ALL>");
    action(buttons_row::RESET, "RESET", s.custom ? "TO DEFAULT" : "IS DEFAULT");

    const int  headerY = text_y(buttons_row::FIRST_BUTTON) - ROW_HEIGHT;
    const int  column  = on_buttons_table(s.cursorRow) ? s.cursorColumn : 0;
    c.label("MAIN", x + MAIN_X, headerY, header_color(column, 1, 1, t));
    c.label("ALT", x + ALT_X, headerY, header_color(column, 2, 2, t));

    for (int row = buttons_row::FIRST_BUTTON; row < buttons_row::COUNT; ++row) {
        const Button b      = buttons_row_button(row);
        const auto&  inputs = remap_inputs(s.map, b);
        draw_cell_label(c, remap_button_label(b), x + NAME_X, text_y(row), s.cursorRow == row, t);
        for (int slot = 0; slot < 2; ++slot) {
            const size_t i     = static_cast<size_t>(slot);
            const bool   on    = s.cursorRow == row && s.cursorColumn == slot + 1;
            const bool   empty = i >= inputs.size();
            std::string  text  = empty ? "--" : c.fit_text(remap_input_label(s.device, inputs[i]), CELL_CHARS, on);
            // config.json may list more than two.
            if (slot == 1 && inputs.size() > 2) text += "+";
            draw_cursor_cell(c, text, x + (slot == 0 ? MAIN_X : ALT_X), text_y(row), on,
                             empty ? t.textEmpty : t.textValue, t);
        }
    }
}

// The table's cells and the two actions answer A; only DEVICE is a value.
CursorContext ButtonsModule::cursor_context(const ButtonsState& s) const {
    if (s.cursorRow == buttons_row::DEVICE && s.choice)
        return cc::enum_cycle(static_cast<int>(s.device), REMAP_DEVICE_COUNT);
    return cc::read_only();
}

void draw_button_remap(Canvas& c, const ButtonRemapState& s, const Theme& t) {
    if (!s.open()) return;
    draw_modal_backdrop(c);

    constexpr int BOX_W = 480;
    constexpr int BOX_H = 7 * ROW_HEIGHT + 2 * SECTION_GAP;
    constexpr int BOX_X = (DESIGN_W - BOX_W) / 2;
    constexpr int BOX_Y = (DESIGN_H - BOX_H) / 2;
    draw_modal_box(c, BOX_X, BOX_Y, BOX_W, BOX_H, t);

    const auto line = [&](int row, const std::string& words, Argb ink) {
        const std::string text = c.cased(words);
        c.text(text, BOX_X + (BOX_W - c.text_width(text)) / 2,
               BOX_Y + SECTION_GAP + row * ROW_HEIGHT + TEXT_PADDING, ink);
    };

    const std::string device = remap_device_name(s.device);
    if (s.mode == ButtonRemapState::Mode::TRIAL) {
        line(0, "KEEP THE NEW BUTTONS?", t.textTitle);
        line(2, "PRESS THE NEW A TO KEEP", t.textParam);
        line(3, "B GOES BACK TO THE OLD", t.textParam);
        line(5, "BACK TO THE OLD IN " + std::to_string(s.secondsLeft), t.textValue);
        return;
    }

    if (s.mode == ButtonRemapState::Mode::WALK)
        line(0, device + " " + std::to_string(s.step + 1) + "/" + std::to_string(REMAP_ORDER_COUNT), t.textTitle);
    else
        line(0, device + (s.slot == 0 ? " MAIN" : " ALT"), t.textTitle);
    line(2, s.device == RemapDevice::KEYBOARD ? "PRESS A KEY FOR" : "PRESS A BUTTON FOR", t.textParam);
    line(3, remap_button_label(s.asked()), t.textValue);
    if (!s.note.empty()) line(4, s.note, t.textTitle);
    if (!s.cancelHint.empty()) line(6, s.cancelHint + ": CANCEL", t.textEmpty);
}

}  // namespace pt::ui
