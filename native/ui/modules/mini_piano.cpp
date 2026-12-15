#include "ui/modules/mini_piano.h"

#include <algorithm>

namespace pt::ui {

void MiniPianoModule::draw(Canvas& c, int x, int y, uint16_t activePitchMask,
                           const Theme& theme) const {
    constexpr int WHITE_KEY_COUNT = 7;
    constexpr int WHITE_KEY_WIDTH = WIDTH / WHITE_KEY_COUNT;
    constexpr int WHITE_PITCHES[WHITE_KEY_COUNT] = {0, 2, 4, 5, 7, 9, 11};
    constexpr int BLACK_PITCHES[5] = {1, 3, 6, 8, 10};
    constexpr int BLACK_BOUNDARIES[5] = {1, 2, 4, 5, 6};
    constexpr int BLACK_KEY_WIDTH = 7;
    constexpr int BLACK_KEY_HEIGHT = 11;

    const uint16_t mask = activePitchMask & 0x0FFFu;
    c.fill_rect(x, y, WIDTH, HEIGHT, theme.background);

    for (int i = 0; i < WHITE_KEY_COUNT; ++i) {
        const int keyX = x + i * WHITE_KEY_WIDTH;
        const uint16_t bit = static_cast<uint16_t>(1u << WHITE_PITCHES[i]);
        c.fill_rect(keyX, y, WHITE_KEY_WIDTH, HEIGHT,
                    (mask & bit) ? theme.rowCursor : theme.background);
        c.stroke_rect(keyX, y, WHITE_KEY_WIDTH, HEIGHT, theme.textEmpty);
    }

    for (int i = 0; i < 5; ++i) {
        const int boundaryX = x + BLACK_BOUNDARIES[i] * WHITE_KEY_WIDTH;
        const int keyX = boundaryX - BLACK_KEY_WIDTH / 2;
        const uint16_t bit = static_cast<uint16_t>(1u << BLACK_PITCHES[i]);
        c.fill_rect(keyX, y, BLACK_KEY_WIDTH, BLACK_KEY_HEIGHT,
                    (mask & bit) ? theme.rowCursor : theme.background);
        c.stroke_rect(keyX, y, BLACK_KEY_WIDTH, BLACK_KEY_HEIGHT, theme.textEmpty);
    }

    c.stroke_rect(x, y, WIDTH, HEIGHT, theme.textEmpty);
}

}  // namespace pt::ui
