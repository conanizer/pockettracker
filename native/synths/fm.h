#pragma once
#include <cstdint>
#include "../songcore/fm_patch.h"
#include "msfa/env.h"
#include "msfa/fm_core.h"
#include "msfa/lfo.h"
#include "msfa/pitchenv.h"

// FM's sound source: a patch's operators per note, on MSFA (Google's DX7 core, synths/msfa), summed into
// one mono signal that the sampler voice then runs through its own chain, envelopes and sends.
namespace synth {

// A chip's envelope for one operator, run as the chip runs it: a 10-bit attenuation (1/64 of an octave a
// step) walked by the chip's rate table, the OPN's SSG-EG shapes included.
struct ChipEnv {
    enum State : uint8_t { ATTACK, DECAY, SUSTAIN, RELEASE };
    uint16_t att      = 0x3ff;   // 0 = loudest
    uint8_t  state    = RELEASE;
    bool     inverted = false;   // an SSG-EG shape upside down
    uint8_t  rate[4]  = {};      // 0..63 per state, key scaling in
    uint16_t sustain  = 0;       // where DECAY gives way to SUSTAIN
    uint8_t  ssg      = 0;
    uint8_t  shift    = 0;       // EG SHIFT: the range halved per step

    void key_on();
    void key_off();
    bool ssg_state();               // every chip sample; true where the phase restarts
    void clock(uint32_t counter);   // one tick of the chip's envelope clock
    // `n` ticks after `counter`, touching only those where the rate steps. ⚠️ Not with SSG-EG, which
    // looks at every chip sample.
    void run(uint32_t counter, uint32_t n);
    uint32_t output() const;        // the attenuation heard, before level and tremolo
    bool quiet() const { return state == RELEASE && att >= 0x380; }
};

// The OPM's own LFO (songcore::FmPatch::opmLfo: LFRQ, AMD, PMD, WF, AMS << 4 | PMS), run as the chip runs it.
struct OpmLfo {
    bool     on      = false;
    uint8_t  regs[5] = {};
    uint32_t counter = 0;
    uint32_t noise   = 1;     // the noise wave reads a shift register like the chip's noise
    double   owed    = 0.0;   // chip samples, fractional

    void start(const uint8_t (&r)[5], bool chipIsOpm);
    // Advances `chipSamples`; returns the tremolo in attenuation steps and adds the vibrato to
    // `pitchMod` (log2 × 2^24).
    int step(double chipSamples, int32_t& pitchMod);
};

// The OPL's two fixed LFOs: tremolo over 210 × 64 chip samples, vibrato in 8 steps of 1024.
struct OplLfo {
    uint32_t amCounter = 0, pmCounter = 0;
    double   owed = 0.0;
    int      deep = 0;   // the bank's deep tremolo (bit 0) and deep vibrato (bit 1)
    int      fnum = 0;   // the note's frequency number, which the vibrato's depth reads

    // Advances `chipSamples`; returns the tremolo in attenuation steps and the vibrato in octaves.
    int step(double chipSamples, double& vibLog);
};

// An OPL rhythm drum built from phase bits (SD, CY, HH): op[4]'s and op[5]'s phases and the chip's noise.
// Made at the chip's own rate and drawn between its samples: at ours its edges alias elsewhere.
struct OplRhythm {
    uint8_t  drum     = 0;    // songcore::FmRhythm
    uint32_t phase[2] = {};   // op 13's and op 17's, Q24 a cycle
    uint32_t noise    = 1;
    double   owed     = 0.0;  // how far past wave[0] we are, in chip samples
    int32_t  wave[2]  = {};   // the chip's last two samples, before the envelope

    bool from_phase_bits() const {
        return drum == songcore::FM_RHYTHM_SD || drum == songcore::FM_RHYTHM_CY || drum == songcore::FM_RHYTHM_HH;
    }
};

// One note of a patch. The core makes 64 samples at a time; they are handed out as the mix asks.
// A DX7 patch runs MSFA's envelopes and LFO; a chip patch (songcore::FmPatch::chip) its chip's own,
// ticked at the chip's clock.
struct FmNote {
    static constexpr int BLOCK = 64;   // the core's own block; envelopes and gains step once a block

    msfa::Env        env[songcore::FM_OPS];
    msfa::FmOpParams ops[songcore::FM_OPS];
    msfa::PitchEnv   pitchEnv;
    msfa::Lfo        lfo;
    int32_t fbBuf[4]       = {};   // the last feedback loop's, then an earlier one's
    int     fbShift        = 16;   // 16 = no feedback
    int     fbShift2       = 16;
    int     pitchModDepth  = 0;
    int     pitchModSens   = 0;
    float   ampModDb       = 0.0f;   // the LFO's tremolo at full swing, before each operator's share
    float   ampShare[songcore::FM_OPS] = {};
    bool    live[songcore::FM_OPS]     = {};   // in the algorithm
    bool    carrier[songcore::FM_OPS]  = {};
    uint8_t waves[songcore::FM_OPS]    = {};
    int32_t freq[songcore::FM_OPS]     = {};   // the patch's, log2 × 2^24
    bool    fixed[songcore::FM_OPS]    = {};
    int     algorithm = 0;
    float   outGain   = 0.0f;
    float   transpose = 1.0f;          // the patch's transpose as a ratio
    float   fixedHz   = 0.0f;          // a fixed-note patch's pitch, which every key and slide keeps; 0 = none
    float   block[BLOCK] = {};

    // A chip patch's operators.
    int      chip = 0;                    // songcore::FmChip
    ChipEnv  chipEnv[songcore::FM_OPS];
    int32_t  chipLevel[songcore::FM_OPS] = {};   // TL, key scaling, velocity, BRIGHT, in attenuation steps
    uint32_t chipCounter   = 0;           // chip samples since the key went down
    double   chipTicks     = 0.0;         // chip samples owed, fractional
    double   chipPerSample = 0.0;         // chip samples to one of ours, ENV in
    bool     chipSsg       = false;       // an SSG-EG operator: gains sample by sample
    int32_t  chipGains[songcore::FM_OPS][BLOCK] = {};
    float    dtHz[songcore::FM_OPS] = {};  // an OPM's / OPN's DT1 in Hz by the key, MUL in
    bool     vib[songcore::FM_OPS]  = {};  // an OPL operator under the chip's vibrato
    // A chip operator's pitch as the chip makes it: the channel's (its octaves over the note — a DT2, a
    // second voice) rounded to the chip's frequency grid, then times MUL.
    double   chanLog[songcore::FM_OPS]  = {};
    double   mulRatio[songcore::FM_OPS] = {};
    OpmLfo    opmLfo;
    OplLfo    oplLfo;
    OplRhythm rhythm;
    int     left = 0;                  // samples of `block` not handed out yet

    // Starts the note at `hz`; `velocity` 0..127; `bright` and `env` the instrument's knobs, 0x80 = the
    // patch as written. The note keeps what it needs: a change while it sounds reaches the next note.
    void start(const songcore::FmPatch& patch, float hz, int velocity, float sampleRate,
               int brightKnob = 0x80, int envKnob = 0x80);
    void key_up();
    // `frames` samples at `hz` into `out`, written, not added.
    void render(float* out, int frames, float hz, float sampleRate);
    // Every carrier silent, and none will rise again.
    bool finished() const;

private:
    void    start_chip_operator(int k, const songcore::FmPatch& p, float hz, int midinote, int velocity, int brightUp);
    void    compute_block(float hz, float sampleRate);
    void    run_chip_envelopes(float tremoloDb, int amAtt, uint64_t (&resets)[songcore::FM_OPS]);
    void    dx7_operator(int k, double noteLog, int32_t pitchMod, float tremoloDb, double perHz);
    void    chip_operator(int k, double noteLog, int32_t pitchMod, double vibLog, float tremoloDb, int amAtt,
                          double perHz, uint64_t resets);
    int32_t chip_gain(int k, float tremoloDb, int amAtt) const;
    void    render_rhythm(int32_t* out, double noteLog, int32_t pitchMod, float sampleRate);
    void    chip_output_stage(const int32_t* buf);
};

// One voice: up to four notes (a chord).
struct FmVoice {
    static constexpr int NOTES = 4;
    static constexpr int VELOCITY = 100;   // the DX7's neutral: velocity scaling adds nothing there

    FmNote note[NOTES];
    int    velocity = VELOCITY;   // the note's, 1..127, for every note of the chord
    bool   begun[NOTES] = {};   // a strummed note begins at its turn
    bool   keyDown = false;

    // Every note starts again at its next render.
    void start() {
        for (bool& b : begun) b = false;
        keyDown = true;
    }
    // Note `k` begins at `hz` unless it already has.
    void begin(int k, const songcore::FmPatch& patch, float hz, float sampleRate, int bright, int env) {
        if (begun[k]) return;
        note[k].start(patch, hz, velocity, sampleRate, bright, env);
        if (!keyDown) note[k].key_up();
        begun[k] = true;
    }
    void key_up() {
        keyDown = false;
        for (int k = 0; k < NOTES; ++k) if (begun[k]) note[k].key_up();
    }
    bool finished(int notes) const {
        for (int k = 0; k < notes && k < NOTES; ++k) if (!begun[k] || !note[k].finished()) return false;
        return true;
    }
};

}  // namespace synth
