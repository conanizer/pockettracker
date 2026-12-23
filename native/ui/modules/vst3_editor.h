#pragma once

#include "ui/canvas.h"
#include "ui/theme.h"
#include "ui/vst3_editor.h"

namespace pt::ui {

// The VST3 editor box: the plug-in list or the parameter list (ui/modules/vst3_editor.cpp).
void draw_vst3_editor(Canvas& c, const Vst3EditorState& s, const Theme& t);

}  // namespace pt::ui
