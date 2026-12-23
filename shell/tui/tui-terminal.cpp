// The terminal frontend: the Canvas painted as ASCII (or ANSI half-blocks with PT_TUI_BLOCKS=1),
// and stdin as SDL key events.
#include "tui/tui-terminal.h"

#if PT_TUI && !defined(_WIN32)

#include <cmath>   // before <SDL.h> (see sdl-audio-engine.h)
#include <SDL.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <algorithm>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

#include "ui/canvas.h"
#include "sdl/sdl-input.h"

namespace pt::tui {

namespace {

bool          active_ = false;
termios       saved_{};
// The controlling terminal, not stdout: the app tees its log through stdout, and the TUI must not
// share that pipe.
int           ttyIn_  = -1;
int           ttyOut_ = -1;

// The last painted frame, so a paint emits only what changed. fg/bg for the half-block mode, ch for
// the ASCII one; a mode switch resets it. 0xFFFFFFFF / 0 = never painted.
struct Grid {
    int cols = 0, rows = 0;
    std::vector<uint32_t> fg, bg;
    std::vector<char>     ch;
};

bool half_blocks() {
    const char* v = std::getenv("PT_TUI_BLOCKS");
    return v != nullptr && v[0] != '0';
}

Grid last_;
uint64_t lastHash_ = 0;
bool     forceRepaint_ = true;

// stdin, parsed as keys.
std::string pending_;
Uint32      escapeAt_ = 0;

void emit(const std::string& text) {
    for (size_t i = 0; i < text.size();) {
        const auto n = write(ttyOut_, text.data() + i, text.size() - i);
        if (n > 0) i += n;
        else if (n == 0 || errno != EINTR) break;
    }
}

Grid text_grid(const ui::Canvas& canvas, int cols, int rows) {
    Grid grid;
    grid.ch.assign(cols * rows, ' ');
    grid.bg.assign(cols * rows, 0);
    // A row boundary may fall halfway through a terminal cell. Track the actual
    // text baseline so painting the next stripe cannot erase the previous line.
    std::vector<int> line(cols * rows, -1);
    std::vector<uint32_t> background(cols * ui::DESIGN_H);
    for (const auto& op : canvas.terminalOps) {
        const int x = op.x * cols / ui::DESIGN_W;
        const int y = op.y * rows / ui::DESIGN_H;
        if (op.text.empty()) {
            const int right = (op.x + op.w) * cols / ui::DESIGN_W;
            const int bottom = (op.y + op.h - 1) * rows / ui::DESIGN_H;
            for (int py = op.y; py < op.y + op.h; ++py)
                std::fill(background.begin() + py * cols + x, background.begin() + py * cols + right, op.color);
            for (int j = y; j <= bottom; ++j)
                for (int i = x; i < right; ++i) {
                    const int py = line[j * cols + i];
                    if (py < op.y || py >= op.y + op.h) continue;
                    grid.ch[j * cols + i] = ' ';
                    grid.bg[j * cols + i] = 0;
                }
        } else {
            for (int i = x; i < cols && i - x < static_cast<int>(op.text.size()); ++i) {
                grid.ch[y * cols + i] = op.text[i - x];
                line[y * cols + i] = op.y;
                grid.bg[y * cols + i] = background[op.y * cols + i];
            }
        }
    }
    return grid;
}

// The mean color of a rectangle of the canvas.
uint32_t block_color(const uint32_t* px, int x0, int x1, int y0, int y1) {
    uint64_t r = 0, g = 0, b = 0, n = 0;
    for (int y = y0; y < y1; ++y) {
        const uint32_t* row = px + static_cast<size_t>(y) * ui::DESIGN_W;
        for (int x = x0; x < x1; ++x) {
            const uint32_t c = row[x];
            r += (c >> 16) & 0xFF; g += (c >> 8) & 0xFF; b += c & 0xFF; ++n;
        }
    }
    if (n == 0) return 0;
    return static_cast<uint32_t>(((r / n) << 16) | ((g / n) << 8) | (b / n));
}

bool terminal_size(int& cols, int& rows) {
    winsize ws{};
    if (ioctl(ttyOut_, TIOCGWINSZ, &ws) != 0 || ws.ws_col == 0 || ws.ws_row == 0) return false;
    cols = std::min<int>(ws.ws_col, 320);
    rows = std::min<int>(ws.ws_row, 120);
    return true;
}

void push_key(int sym, Uint16 mod, bool down) {
    SDL_Event ev{};
    ev.type            = down ? SDL_KEYDOWN : SDL_KEYUP;
    ev.key.state       = down ? SDL_PRESSED : SDL_RELEASED;
    ev.key.keysym.sym  = sym;
    ev.key.keysym.mod  = mod;
    ev.key.repeat      = 0;
    SDL_PushEvent(&ev);
}

// Traditional terminals have no key-up event. Keep a prefix down briefly for chords.
struct Held { int sym; Uint32 since; };
std::vector<Held> held;

}  // namespace

bool begin() {
    if (active_) return true;
    ttyIn_  = open("/dev/tty", O_RDONLY | O_NOCTTY | O_CLOEXEC | O_NONBLOCK);
    ttyOut_ = open("/dev/tty", O_WRONLY | O_NOCTTY | O_CLOEXEC);
    if (ttyIn_ < 0 || ttyOut_ < 0) {
        if (ttyIn_ >= 0) close(ttyIn_);
        if (ttyOut_ >= 0) close(ttyOut_);
        ttyIn_ = ttyOut_ = -1;
        return false;
    }
    if (tcgetattr(ttyIn_, &saved_) != 0) { end(); return false; }
    termios raw = saved_;
    raw.c_lflag &= ~(ICANON | ECHO);
    raw.c_iflag &= ~(IXON | ICRNL);
    raw.c_cc[VMIN]  = 0;
    raw.c_cc[VTIME] = 0;
    if (tcsetattr(ttyIn_, TCSANOW, &raw) != 0) { end(); return false; }
    active_ = true;
    std::atexit(end);
    forceRepaint_ = true;
    // The alternate screen: the app paints over it, and the shell's scrollback comes back on exit.
    const char *enter = "\x1b[?1049h\x1b[?25l\x1b[2J";
    emit(enter);
    return true;
}

void end() {
    if (active_) {
        active_ = false;
        emit("\x1b[0m\x1b[?25h\x1b[?1049l");
        tcsetattr(ttyIn_, TCSANOW, &saved_);
    }
    held.clear();
    if (ttyIn_ >= 0) close(ttyIn_);
    if (ttyOut_ >= 0) close(ttyOut_);
    ttyIn_ = ttyOut_ = -1;
    last_ = Grid{};
    pending_.clear();
}

void present(const ui::Canvas& canvas, const ui::Theme& theme) {
    if (!active_) return;

    int cols = 80, rows = 24;
    terminal_size(cols, rows);
    if (cols <= 0 || rows <= 0) return;

    const uint32_t* px = canvas.pixels();
    const bool blocks = half_blocks();

    // Identical frame? The UI redraws at display rate; the terminal should hear about it only once.
    uint64_t hash = 1469598103934665603ull ^ static_cast<uint64_t>(cols) * 31u ^
                    static_cast<uint64_t>(rows) ^ (blocks ? 0x9E3779B9ull : 0ull);
    for (int y = 0; blocks && y < ui::DESIGN_H; ++y) {
        const uint32_t* row = px + static_cast<size_t>(y) * ui::DESIGN_W;
        for (int x = 0; x < ui::DESIGN_W; ++x)
            hash = (hash ^ row[x]) * 1099511628211ull;
    }
    if (blocks && hash == lastHash_ && !forceRepaint_ && last_.cols == cols && last_.rows == rows) return;
    lastHash_ = hash;
    forceRepaint_ = false;

    if (last_.cols != cols || last_.rows != rows) {
        last_.cols = cols;
        last_.rows = rows;
        last_.fg.assign(static_cast<size_t>(cols) * rows, 0xFFFFFFFFu);
        last_.bg.assign(static_cast<size_t>(cols) * rows, 0xFFFFFFFFu);
        last_.ch.assign(static_cast<size_t>(cols) * rows, 0);
        emit("\x1b[0m\x1b[2J");
    }

    std::string out;
    const Grid text = blocks ? Grid{} : text_grid(canvas, cols, rows);
    bool inverse = false;
    out.reserve(static_cast<size_t>(cols) * rows * 4);
    char buf[64];
    int cursorX = -1, cursorY = -1;
    for (int ry = 0; ry < rows; ++ry) {
        const int y0 = ry * ui::DESIGN_H / rows;
        const int y1 = (ry + 1) * ui::DESIGN_H / rows;
        const int ym = y0 + (y1 - y0) / 2;
        for (int cx = 0; cx < cols; ++cx) {
            const int x0 = cx * ui::DESIGN_W / cols;
            const int x1 = (cx + 1) * ui::DESIGN_W / cols;
            const size_t at = static_cast<size_t>(ry) * cols + cx;

            if (blocks) {
                const uint32_t top    = block_color(px, x0, x1, y0, ym);
                const uint32_t bottom = block_color(px, x0, x1, ym, y1);
                if (last_.fg[at] == top && last_.bg[at] == bottom) continue;
                last_.fg[at] = top;
                last_.bg[at] = bottom;
                if (cursorX != cx || cursorY != ry) {
                    std::snprintf(buf, sizeof buf, "\x1b[%d;%dH", ry + 1, cx + 1);
                    out += buf;
                    cursorX = cx;
                    cursorY = ry;
                }
                std::snprintf(buf, sizeof buf, "\x1b[38;2;%u;%u;%um\x1b[48;2;%u;%u;%um\xe2\x96\x80",
                              (top >> 16) & 0xFF, (top >> 8) & 0xFF, top & 0xFF,
                              (bottom >> 16) & 0xFF, (bottom >> 8) & 0xFF, bottom & 0xFF);
                out += buf;
                ++cursorX;
                continue;
            }

            const char ch = text.ch[at];
            const uint32_t bg = text.bg[at];
            if (last_.ch[at] == ch && last_.bg[at] == bg) continue;
            last_.bg[at] = bg;
            const bool highlight = bg == theme.rowCursor || bg == theme.rowSelection;
            if (inverse != highlight) {
                inverse = highlight;
                out += inverse ? "\x1b[7m" : "\x1b[0m";
            }
            last_.ch[at] = ch;
            if (cursorX != cx || cursorY != ry) {
                std::snprintf(buf, sizeof buf, "\x1b[%d;%dH", ry + 1, cx + 1);
                out += buf;
                cursorX = cx;
                cursorY = ry;
            }
            out += ch;
            ++cursorX;
        }
    }
    if (!out.empty()) emit(out + "\x1b[0m");
}

void poll_keys(const SdlInput& input) {
    if (!active_) return;
    int cols = 80, rows = 24;
    terminal_size(cols, rows);
    if (last_.cols != cols || last_.rows != rows) {
        SDL_Event ev{};
        ev.type = SDL_WINDOWEVENT;
        ev.window.event = SDL_WINDOWEVENT_EXPOSED;
        SDL_PushEvent(&ev);
    }

    char chunk[256];
    for (;;) {
        const ssize_t n = read(ttyIn_, chunk, sizeof chunk);
        if (n > 0) {
            pending_.append(chunk, static_cast<size_t>(n));
            continue;
        }
        if (n < 0 && errno == EINTR) continue;
        break;
    }

    const Uint32 now = SDL_GetTicks();
    for (auto it = held.begin(); it != held.end();) {
        if (now - it->since < 220) { ++it; continue; }
        push_key(it->sym, KMOD_NONE, false);
        it = held.erase(it);
    }
    auto tap_key = [&](int sym, Uint16 mod = KMOD_NONE) {
        Button b{};
        if (sym == SDLK_TAB && !input.key_to_button(sym, b)) sym = SDLK_LSHIFT;
        for (auto it = held.begin(); it != held.end(); ++it) {
            if (it->sym != sym) continue;
            push_key(sym, mod, false);
            held.erase(it);
            break;
        }
        push_key(sym, mod, true);
        if (input.key_to_button(sym, b) && !ui::is_dpad(b) && b != Button::START)
            held.push_back({sym, now});
        else {
            push_key(sym, mod, false);
            for (auto& key : held) key.since = now;
        }
    };
    while (!pending_.empty()) {
        const unsigned char c = static_cast<unsigned char>(pending_[0]);
        if (c == 0x1b) {
            // A sequence: ESC '[' (CSI) or ESC 'O' (SS3), ending on a byte 0x40-0x7E. Terminals send
            // either form (application cursor mode uses SS3), and some add parameters ("\x1b[1;2A").
            if (pending_.size() >= 2 && (pending_[1] == '[' || pending_[1] == 'O')) {
                size_t finalAt = std::string::npos;
                for (size_t i = 2; i < pending_.size(); ++i) {
                    const unsigned char b = static_cast<unsigned char>(pending_[i]);
                    if (b >= 0x40 && b <= 0x7e) { finalAt = i; break; }
                }
                if (finalAt == std::string::npos) {
                    if (!escapeAt_) escapeAt_ = now;
                    if (now - escapeAt_ < 80 && pending_.size() < 32) break;
                    pending_.clear();
                    escapeAt_ = 0;
                    break;
                }
                escapeAt_ = 0;
                const char k = pending_[finalAt];
                const int sym = k == 'A' ? SDLK_UP : k == 'B' ? SDLK_DOWN
                              : k == 'C' ? SDLK_RIGHT : k == 'D' ? SDLK_LEFT
                              : k == 'H' ? SDLK_HOME : k == 'F' ? SDLK_END
                              : k == '~' && pending_.substr(2, finalAt - 2) == "21" ? SDLK_F10
                              : k == 'Z' ? SDLK_TAB : 0;
                if (sym != 0) tap_key(sym);
                pending_.erase(0, finalAt + 1);
                continue;
            }
            // A lone ESC waits for the rest of a sequence; after a moment it is the ESC key.
            if (escapeAt_ == 0) escapeAt_ = now;
            if (now - escapeAt_ < 40) break;
            escapeAt_ = 0;
            tap_key(SDLK_ESCAPE);
            pending_.erase(0, 1);
            continue;
        }
        escapeAt_ = 0;
        pending_.erase(0, 1);

        if (c == '\r' || c == '\n')      tap_key(SDLK_RETURN);
        else if (c == 0x7f || c == 8)    tap_key(SDLK_BACKSPACE);
        else if (c == '\t')             tap_key(SDLK_TAB);
        else if (c >= 1 && c <= 26)      tap_key('a' + (c - 1), KMOD_CTRL);   // Ctrl+letter
        else if (c >= 32 && c < 127) {
            const bool upper = c >= 'A' && c <= 'Z';
            tap_key(upper ? c - 'A' + 'a' : c, upper ? KMOD_SHIFT : KMOD_NONE);
        }
    }
}

}  // namespace pt::tui

#endif
