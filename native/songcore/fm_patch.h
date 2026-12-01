#ifndef POCKETTRACKER_SONGCORE_FM_PATCH_H
#define POCKETTRACKER_SONGCORE_FM_PATCH_H

// An FM sound as the engine plays it: six operators in DX7 terms, whichever file it was read from. A
// four- or two-operator patch leaves the first operators silent and uses an algorithm of its own size.
// ⚠️ POD and arithmetic only: the engine's parameter table holds it.

#include <cstdint>

namespace songcore {

constexpr int FM_OPS = 6;

// Operator waveforms: the OPL family's eight, the TX81Z's four squared ones (sin·|sin|), then the OPM's
// noise. ⚠️ A number is stored in files: append only.
// FM_NOISE is a new random sign at the operator's own `freq` (fixed, in Hz): the note does not move it,
// nor does its input; its level follows the envelope in dB, as the chip's does (fm.cpp).
enum FmWave : uint8_t {
    FM_SINE, FM_HALF, FM_ABS, FM_QUARTER, FM_ALT, FM_CAMEL, FM_SQUARE, FM_LOGSAW,
    FM_SQ_SINE, FM_SQ_HALF, FM_SQ_ALT, FM_SQ_CAMEL,
    FM_NOISE,
    FM_WAVE_COUNT
};

// Algorithms: the DX7's 32, the 4-operator chips' 8 (the OPM's connections, which the DX21 family and
// the OPN share), the OPL's 2, the OPL3's four-operator 4, and two OPL voices at once (a DMX "double
// voice"): each pair FM or AM, its own feedback. ⚠️ Stored in files: append only.
constexpr int FM_ALG_DX7    = 0;    // 0..31 = DX7 1..32
constexpr int FM_ALG_4OP    = 32;   // 32..39 = 4-op 1..8
constexpr int FM_ALG_2OP    = 40;   // 40 FM, 41 the two added
constexpr int FM_ALG_OPL4   = 42;   // 42..45 = FM-FM, AM-FM, FM-AM, AM-AM
constexpr int FM_ALG_DOUBLE = 46;   // 46..49 = first voice FM/AM + 2 × second voice FM/AM
constexpr int FM_ALGORITHMS = 50;

// Whose envelopes a patch runs: the DX7's (each operator's `rate` / `level`), or a chip's own, from its
// registers (`ar` … `egShift`) — the OPM's (and the DX21 / TX81Z family's, the same generator), the
// OPN's (with SSG-EG) or the OPL's. ⚠️ Stored in files: append only.
enum FmChip : uint8_t { FM_CHIP_NONE, FM_CHIP_OPM, FM_CHIP_OPN, FM_CHIP_OPL };

// The OPL's rhythm-mode drums, as a WOPL bank numbers them. BD and TT play as plain operators; SD, CY
// and HH take their phase from bits of two operators' phases and the chip's noise. ⚠️ Stored in files.
enum FmRhythm : uint8_t { FM_RHYTHM_NONE, FM_RHYTHM_BD, FM_RHYTHM_SD, FM_RHYTHM_TT, FM_RHYTHM_CY, FM_RHYTHM_HH };

// How many operators the algorithm plays: the last ones of `op[]`.
inline int fm_algorithm_ops(int alg) {
    if (alg >= FM_ALG_OPL4) return 4;
    if (alg >= FM_ALG_2OP) return 2;
    if (alg >= FM_ALG_4OP) return 4;
    return 6;
}

struct FmOperator {
    // A DX7 patch's envelope, 0..99; a chip patch runs its registers below (`ar` …) instead.
    uint8_t rate[4]  = {99, 99, 99, 99};
    uint8_t level[4] = {99, 99, 99, 0};
    // Output level in 0.75 dB steps through the DX7's curve: its OL 99 is 127. A chip's operator at full
    // level modulates twice as deep as a DX7's, so a chip patch reaches 135.
    uint8_t out = 0;
    // The DX7's keyboard level scaling: break point (0 = A-1, 39 = C3), depths 0..99, curves 0..3
    // (−LIN −EXP +EXP +LIN).
    uint8_t breakPoint = 39, leftDepth = 0, rightDepth = 0, leftCurve = 0, rightCurve = 0;
    uint8_t rateScaling  = 0;   // 0..7
    uint8_t ampModSens   = 0;   // 0..3
    uint8_t velocitySens = 0;   // 0..7
    uint8_t fixed = 0;          // 1: `freq` is a pitch in Hz, not a ratio to the note
    uint8_t wave  = FM_SINE;
    int32_t freq  = 0;          // log2 × 2^24 of the ratio (or of the Hz), detune included
    // A chip's envelope as its registers hold it, read when the patch's `chip` is set: the rates AR D1R
    // D2R RR (an OPL's D2R is its RR, or 0 with EGT on), SL (0 = the top), KS (an OPL's KSR, 0/1), an
    // OPL's KSL register value 0..3, the OPN's SSG-EG (bit 3 on, bits 0..2 the shape), EG SHIFT 0..3.
    uint8_t ar = 0, d1r = 0, d2r = 0, rr = 0, sl = 0, ks = 0, ksl = 0, ssg = 0, egShift = 0;
    // The OPM's / OPN's DT1 (−3..3) and MUL (0 = ×0.5): a detune in Hz by the key, times MUL. 0 = none.
    int8_t  dt1 = 0;
    uint8_t mul = 1;
    uint8_t vib = 0;   // an OPL operator's VIB: the chip's vibrato on it (its AM is `ampModSens`)

    bool operator==(const FmOperator& o) const {
        for (int i = 0; i < 4; ++i) if (rate[i] != o.rate[i] || level[i] != o.level[i]) return false;
        return out == o.out && breakPoint == o.breakPoint && leftDepth == o.leftDepth &&
               rightDepth == o.rightDepth && leftCurve == o.leftCurve && rightCurve == o.rightCurve &&
               rateScaling == o.rateScaling && ampModSens == o.ampModSens && velocitySens == o.velocitySens &&
               fixed == o.fixed && wave == o.wave && freq == o.freq && ar == o.ar && d1r == o.d1r &&
               d2r == o.d2r && rr == o.rr && sl == o.sl && ks == o.ks && ksl == o.ksl && ssg == o.ssg &&
               egShift == o.egShift && dt1 == o.dt1 && mul == o.mul && vib == o.vib;
    }
};

struct FmPatch {
    FmOperator op[FM_OPS];   // in the order the core runs them: op[0] first (the DX7's OP6), op[5] last (OP1)
    uint8_t algorithm = 0;
    uint8_t feedback  = 0;   // 0..7
    uint8_t feedback2 = 0;   // 0..7, a double voice's second pair (op[2])
    int8_t  fixedNote = -1;  // a MIDI note every key plays (a drum's), or −1
    uint8_t chip      = FM_CHIP_NONE;
    // An OPM patch's own LFO, as VOPM files it: LFRQ, AMD, PMD, WF, and AMS << 4 | PMS. All 0 = none
    // (the DX7 LFO fields then).
    uint8_t opmLfo[5] = {};
    uint8_t oplDeep   = 0;   // an OPL bank's deep tremolo (bit 0) and deep vibrato (bit 1)
    // An OPL rhythm-mode drum (FmRhythm): the chip makes it from its two operators, op[4] and op[5].
    uint8_t rhythm    = 0;
    uint8_t pitchRate[4]  = {99, 99, 99, 99};   // the DX7's pitch envelope; level 50 = no change
    uint8_t pitchLevel[4] = {50, 50, 50, 50};
    // The DX7's LFO, 0..99 but `lfoWave` (0 TRI, 1 SAW DOWN, 2 SAW UP, 3 SQUARE, 4 SINE, 5 S/H) and
    // `lfoPms` (0..7).
    uint8_t lfoSpeed = 35, lfoDelay = 0, lfoPmd = 0, lfoAmd = 0, lfoSync = 1, lfoWave = 0, lfoPms = 3;
    int8_t  transpose = 0;   // semitones
    uint8_t outAtten  = 0;   // 0.75 dB steps off the sum: a chip patch's 6 dB of extra depth taken back

    bool operator==(const FmPatch& o) const {
        for (int k = 0; k < FM_OPS; ++k) if (!(op[k] == o.op[k])) return false;
        for (int i = 0; i < 4; ++i)
            if (pitchRate[i] != o.pitchRate[i] || pitchLevel[i] != o.pitchLevel[i]) return false;
        return algorithm == o.algorithm && feedback == o.feedback && feedback2 == o.feedback2 &&
               fixedNote == o.fixedNote && chip == o.chip && opmLfo[0] == o.opmLfo[0] &&
               opmLfo[1] == o.opmLfo[1] && opmLfo[2] == o.opmLfo[2] && opmLfo[3] == o.opmLfo[3] &&
               opmLfo[4] == o.opmLfo[4] && oplDeep == o.oplDeep && rhythm == o.rhythm && lfoSpeed == o.lfoSpeed &&
               lfoDelay == o.lfoDelay && lfoPmd == o.lfoPmd && lfoAmd == o.lfoAmd && lfoSync == o.lfoSync &&
               lfoWave == o.lfoWave && lfoPms == o.lfoPms && transpose == o.transpose && outAtten == o.outAtten;
    }
};

// The tremolo at full swing by the DX7's AMD 0..99, in dB — measured on a TX7 (from DXconvert, GPL-3).
inline constexpr float FM_AMD_DB[100] = {
    0.00f, 0.02f, 0.03f, 0.05f, 0.10f, 0.20f, 0.30f, 0.40f, 0.50f, 0.60f,
    0.70f, 0.80f, 0.90f, 1.00f, 1.10f, 1.20f, 1.30f, 1.40f, 1.50f, 1.60f,
    1.70f, 1.90f, 2.00f, 2.10f, 2.20f, 2.40f, 2.50f, 2.60f, 2.70f, 2.80f,
    2.90f, 3.00f, 3.10f, 3.20f, 3.30f, 3.50f, 3.80f, 3.90f, 4.00f, 4.20f,
    4.30f, 4.50f, 4.60f, 4.70f, 4.90f, 5.15f, 5.20f, 5.30f, 5.40f, 5.60f,
    5.80f, 6.00f, 6.20f, 6.40f, 6.50f, 6.70f, 6.90f, 7.10f, 7.30f, 7.70f,
    7.90f, 8.10f, 8.20f, 8.40f, 8.80f, 9.00f, 9.20f, 9.40f, 9.80f, 9.90f,
    10.30f, 10.70f, 10.90f, 11.20f, 11.40f, 12.00f, 12.20f, 12.60f, 13.10f, 13.30f,
    13.80f, 14.30f, 14.80f, 15.10f, 15.70f, 16.40f, 16.80f, 17.50f, 18.10f, 19.10f,
    20.10f, 20.80f, 21.90f, 22.90f, 24.40f, 25.70f, 27.90f, 31.10f, 33.90f, 41.40f};

// Each operator's share of it by its AMS 0..3.
inline constexpr float FM_AMS_SHARE[4] = {0.0f, 0.259f, 0.427f, 1.0f};

// The DX7's own output-level curve: 0..99 to 0.75 dB steps, 99 → 127.
inline int fm_dx7_out(int ol) {
    static constexpr uint8_t LOW[20] = {0, 5, 9, 13, 17, 20, 23, 25, 27, 29, 31, 33, 35, 37, 39, 41, 42, 43, 45, 46};
    ol = ol < 0 ? 0 : (ol > 99 ? 99 : ol);
    return ol >= 20 ? 28 + ol : LOW[ol];
}

// Whether the patch answers a note's velocity itself — an operator of its algorithm with a velocity
// sensitivity, as a DX7 or a DX21 voice may have. A chip's never does: it answers with loudness.
inline bool fm_takes_velocity(const FmPatch& p) {
    const int alg = p.algorithm < FM_ALGORITHMS ? p.algorithm : 0;
    for (int k = FM_OPS - fm_algorithm_ops(alg); k < FM_OPS; ++k)
        if (p.op[k].out > 0 && p.op[k].velocitySens > 0) return true;
    return false;
}

// A plain sine on the last operator: what a fresh FM instrument plays, in a mode's own algorithm.
inline FmPatch fm_init_patch(int ops) {
    FmPatch p;
    p.algorithm = ops == 2 ? FM_ALG_2OP : ops == 4 ? FM_ALG_4OP : FM_ALG_DX7;
    p.op[FM_OPS - 1].out = static_cast<uint8_t>(fm_dx7_out(99));
    return p;
}

}  // namespace songcore

#endif  // POCKETTRACKER_SONGCORE_FM_PATCH_H
