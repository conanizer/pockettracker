#pragma once

#include <cstdint>

#include "ui/canvas.h"
#include "ui/theme.h"

namespace pt::ui {

class MiniPianoModule {
public:
    static constexpr int WIDTH = 105;
    static constexpr int HEIGHT = 22;

    void draw(Canvas& c, int x, int y, uint16_t activePitchMask, const Theme& theme) const;
};

}  // namespace pt::ui
