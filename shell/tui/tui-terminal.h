#pragma once
// The terminal frontend (PT_TUI): ASCII labels or ANSI truecolor half-blocks, keys
// read from stdin and fed back into the app's SDL input queue. SDL still runs, for audio only (and a
// hidden dummy video device, so the rest of the shell is unchanged). POSIX terminals only.

#ifndef PT_TUI
#define PT_TUI 0
#endif

class SdlInput;
namespace pt::ui {
class Canvas;
struct Theme;
}

namespace pt::tui {

// Raw mode, the alternate screen, no cursor. Safe to call twice.
bool begin();

// Back to the shell's screen and settings. Safe to call twice, and without begin().
void end();

// Paint `canvas` for the terminal's current size, touching only cells that changed since the last
// paint. Cheap to call every frame.
void present(const ui::Canvas& canvas, const ui::Theme& theme);

// Read whatever stdin has and push it into SDL's event queue as key events, so the app's existing
// input mapping (WASD/arrows, K/J, U/I, SPACE, F10…) works unchanged.
void poll_keys(const SdlInput& input);

}  // namespace pt::tui
