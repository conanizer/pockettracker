#pragma once

// The small browser that A raises on FM's PATCH: the folders and sounds inside one folder, never above
// the type's own (`root`). A on a sound loads it; B makes the row step the folder you are in. Listing
// and choosing are ui/dispatch/layers/folder_picker.cpp; drawing is ui/modules/folder_picker_overlay.h.

#include <string>
#include <vector>

namespace pt::ui {

inline constexpr int FOLDER_PICKER_ROWS = 14;   // shown at once; the list scrolls past that

struct FolderPickerEntry {
    enum class Kind { UP, FOLDER, FILE, VOICE };
    Kind        kind = Kind::FILE;
    std::string name;        // as shown, before a folder's brackets
    std::string path;        // VOICE: its bank file
    int         index = 0;   // VOICE: its place in the bank
};

struct FolderPickerState {
    enum class For { FM_PATCH };

    bool                           isOpen = false;
    For                            row    = For::FM_PATCH;
    int                            ops    = 4;   // FM: the mode whose files are listed
    std::string                    root;    // the type's own folder: going up stops here
    std::string                    dir;     // the folder shown — what B makes the row step
    std::string                    bank;    // FM: the bank file whose voices are shown, or ""
    std::string                    title;   // `dir` from the root's own name on
    std::vector<FolderPickerEntry> entries;
    int                            cursor = 0;
    int                            top    = 0;   // the first row shown

    bool at_root() const { return dir == root && bank.empty(); }
    int  count() const { return static_cast<int>(entries.size()); }
    const FolderPickerEntry* current() const {
        return cursor >= 0 && cursor < count() ? &entries[static_cast<size_t>(cursor)] : nullptr;
    }
};

// UP/DOWN wrap; a page (LEFT/RIGHT) stops at either end.
inline void folder_picker_move(FolderPickerState& s, int delta, bool page) {
    if (s.entries.empty()) return;
    const int n = s.count();
    if (page) {
        s.cursor += delta;
        if (s.cursor < 0) s.cursor = 0;
        if (s.cursor >= n) s.cursor = n - 1;
    } else {
        s.cursor = ((s.cursor + delta) % n + n) % n;
    }
    if (s.cursor < s.top) s.top = s.cursor;
    if (s.cursor >= s.top + FOLDER_PICKER_ROWS) s.top = s.cursor - FOLDER_PICKER_ROWS + 1;
}

}  // namespace pt::ui
