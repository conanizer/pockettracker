#include "ui/vst3_editor.h"

#include "ui/canvas.h"
#include "ui/helpers.h"
#include "ui/theme.h"

namespace pt::ui {

namespace {
constexpr int TEXT_INSET = 14;
constexpr int BAR_INSET  = 8;
constexpr int GAP        = 6;
constexpr int TEXT_COLS  = 34;

constexpr int BOX_W = 2 * TEXT_INSET + TEXT_COLS * CHAR_W - CHAR_SPACING;
constexpr int BOX_X = (DESIGN_W - BOX_W) / 2;
constexpr int BOX_H = 2 * BAR_INSET + 2 * ROW_HEIGHT + GAP +
                      VST3_EDITOR_ROWS * ROW_HEIGHT + GAP + ROW_HEIGHT;

// The value column: its right edge, the list's last column.
constexpr int VALUE_RIGHT = BOX_X + BOX_W - TEXT_INSET;
}  // namespace

void draw_vst3_editor(Canvas& c, const Vst3EditorState& s, const Theme& t) {
    if (!s.isOpen) return;
    c.reset_clip();

    const int boxY = (DESIGN_H - BOX_H) / 2;
    draw_modal_backdrop(c);
    draw_modal_box(c, BOX_X, boxY, BOX_W, BOX_H, t);

    const int x = BOX_X + TEXT_INSET;
    int y = boxY + BAR_INSET;

    const int count = s.picking ? static_cast<int>(s.paths.size()) : static_cast<int>(s.ids.size());
    c.label(c.cased(s.picking ? "VST3 PLUGIN" : "VST3 PARAMS"), x, y + TEXT_PADDING, t.textTitle);
    // "3/128" on the title row: where the cursor is in the list.
    if (count > 0) {
        const std::string pos = std::to_string(s.cursor + 1) + "/" + std::to_string(count);
        c.text(pos, VALUE_RIGHT - static_cast<int>(pos.size()) * CHAR_W, y + TEXT_PADDING, t.textParam);
    }
    y += ROW_HEIGHT + GAP;

    for (int i = s.top; i < count && i < s.top + VST3_EDITOR_ROWS; ++i) {
        const int ry = y + (i - s.top) * ROW_HEIGHT;
        const bool isCursor = i == s.cursor;
        if (isCursor) c.fill_rect(BOX_X + BAR_INSET, ry, BOX_W - 2 * BAR_INSET, ROW_HEIGHT, t.rowCursor);
        const Argb ink = isCursor ? cursor_cell_ink(t) : t.textValue;

        if (s.picking) {
            const std::string& name = s.names[static_cast<size_t>(i)];
            c.text(c.fit_text(name, TEXT_COLS, isCursor), x, ry + TEXT_PADDING, ink);
        } else {
            const std::string& title = s.titles[static_cast<size_t>(i)];
            const std::string& value = s.values[static_cast<size_t>(i)];
            const bool armed = s.ids[static_cast<size_t>(i)] == static_cast<uint32_t>(s.armedParam);
            // "AUS>" marks the parameter AUS/AUF drives.
            if (armed) c.text("AUS", x, ry + TEXT_PADDING, isCursor ? ink : t.textSelection);
            const int nameX = x + (armed ? 4 * CHAR_W : 0);
            const int cols  = TEXT_COLS - 10 - (armed ? 4 : 0);
            c.text(c.fit_text(title, cols, isCursor), nameX, ry + TEXT_PADDING, ink);
            c.text(c.fit_text(value, 9, isCursor), VALUE_RIGHT - 9 * CHAR_W, ry + TEXT_PADDING,
                   isCursor ? ink : t.textParam);
        }
    }
    y += VST3_EDITOR_ROWS * ROW_HEIGHT + GAP;

    const char* hint = s.picking ? "A=LOAD  B=CANCEL"
                                : "A=AUS TARGET  START=GUI  B=CLOSE";
    c.label(c.cased(hint), x, y + TEXT_PADDING, t.textParam);
}

}  // namespace pt::ui
