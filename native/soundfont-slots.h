#pragma once
#include <atomic>
#include <cstdint>
#include <string>

#include "songcore/program.h"   // PROGRAM_SLOTS

struct tsf;   // defined in soundfont-voice.cpp

// One slot per loaded PRESET: every instrument can hold its own, plus a new sound and a background
// load before the old ones are let go. Memory is the limit, not this.
// ⚠️ Never fewer: a slot given to another sound is played by the instrument still routed to it.
static const int MAX_SOUNDFONTS = songcore::PROGRAM_SLOTS + 2;

// ⚠️ The audio thread reads `handle` and `gen` only, without a lock: `freeSoundfontSlot` swaps the
// handle out and waits for the block boundary before closing it. A voice whose slot's `gen` moved
// since it was armed is detached at the next block.
struct SoundfontEntry {
    std::atomic<tsf*>     handle{nullptr};
    std::atomic<uint32_t> gen{0};  // bumped by every free
    int instrumentId = -1;         // owner; -1 = free
    // ⚠️ A slot is identified by path AND bank AND preset — one file at two sounds is two slots.
    std::string filePath;
    int bank = -1, preset = -1;
};

extern SoundfontEntry soundfonts[MAX_SOUNDFONTS];
