#include "ui/modules/folder_picker_overlay.h"

#include <string>

#include "ui/helpers.h"

namespace pt::ui {

namespace {

// Every line — the path, the names, the hint — holds TEXT_COLS glyphs with TEXT_INSET of air on both
// sides; the box is sized from that, so the margins match. The hint fills it exactly.
constexpr int TEXT_COLS  = 28;
constexpr int TEXT_INSET = 14;
constexpr int BAR_INSET  = 8;   // the cursor bar
constexpr int BOX_W      = 2 * TEXT_INSET + TEXT_COLS * CHAR_W - CHAR_SPACING;
constexpr int BOX_X      = (DESIGN_W - BOX_W) / 2;
constexpr int GAP        = 6;   // air above and below the list
static_assert(BOX_W + 2 * (MODAL_BORDER - 1) <= DESIGN_W, "the folder picker is wider than the screen");

// The title, air, the rows, air, the hint.
constexpr int BOX_H = 2 * BAR_INSET + ROW_HEIGHT + GAP + FOLDER_PICKER_ROWS * ROW_HEIGHT + GAP + ROW_HEIGHT;
static_assert(BOX_H + 2 * (MODAL_BORDER - 1) <= DESIGN_H, "the folder picker is taller than the screen");

}  // namespace

void draw_folder_picker(Canvas& c, const FolderPickerState& s, const Theme& t) {
    if (!s.isOpen) return;
    c.reset_clip();

    const int BOX_Y = (DESIGN_H - BOX_H) / 2;
    draw_modal_backdrop(c);
    draw_modal_box(c, BOX_X, BOX_Y, BOX_W, BOX_H, t);

    const int x = BOX_X + TEXT_INSET;
    int       y = BOX_Y + BAR_INSET;
    // The tail of a deep path is the part that says where you are.
    c.text(Canvas::clip_text_head(s.title, TEXT_COLS), x, y + TEXT_PADDING, t.textTitle);
    y += ROW_HEIGHT + GAP;

    if (s.entries.empty()) c.label(c.cased("EMPTY FOLDER"), x, y + TEXT_PADDING, t.textParam);
    for (int i = s.top; i < s.count() && i < s.top + FOLDER_PICKER_ROWS; ++i) {
        const FolderPickerEntry& e        = s.entries[static_cast<size_t>(i)];
        const int                ry       = y + (i - s.top) * ROW_HEIGHT;
        const bool               isCursor = i == s.cursor;
        const bool               isFolder = e.kind == FolderPickerEntry::Kind::FOLDER;
        if (isCursor) c.fill_rect(BOX_X + BAR_INSET, ry, BOX_W - 2 * BAR_INSET, ROW_HEIGHT, t.rowCursor);
        // As in the file browser: a folder in brackets and the title colour, a name as it was typed.
        const Argb ink = isCursor ? cursor_cell_ink(t)
                       : e.kind == FolderPickerEntry::Kind::UP || isFolder ? t.textTitle
                                                                           : t.textValue;
        c.text(c.fit_text(isFolder ? "[" + e.name + "]" : e.name, TEXT_COLS, isCursor), x, ry + TEXT_PADDING, ink);
    }
    y += FOLDER_PICKER_ROWS * ROW_HEIGHT + GAP;

    // A on a sound loads it; on ".." or a folder it goes in. Bank files open too, but read as a sound.
    const FolderPickerEntry* e     = s.current();
    const bool               loads = e && (e->kind == FolderPickerEntry::Kind::FILE ||
                                           e->kind == FolderPickerEntry::Kind::VOICE);
    c.label(c.cased(std::string(loads ? "A=LOAD" : "A=OPEN") + "  B=USE FOLDER  R+\xE2\x86\x90=UP"), x,
            y + TEXT_PADDING, t.textParam);
}

}  // namespace pt::ui
