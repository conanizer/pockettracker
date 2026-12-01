#pragma once

// The folder picker's drawing; state is ui/folder_picker.h.

#include "ui/canvas.h"
#include "ui/folder_picker.h"
#include "ui/theme.h"

namespace pt::ui {

// No-op when it is not open.
void draw_folder_picker(Canvas& c, const FolderPickerState& s, const Theme& t);

}  // namespace pt::ui
