#ifndef POCKETTRACKER_SONGCORE_FM_FORMATS_H
#define POCKETTRACKER_SONGCORE_FM_FORMATS_H

// FM patch files read into FmPatch. Six operators: the DX7's .syx (a bank or one voice). Four: the
// DX21 / DX27 / DX100 / TX81Z .syx, VOPM's .opm, TFM Music Maker's .tfi, DefleMask's .dmp, the OPL3's
// four-operator .sbi and .wopl. Two: the OPL's .sbi, .ibk, DMX's .op2 and .wopl.
// Every four- and two-operator format is played as its chip plays it (FmPatch::chip): the DX21 family
// by the OPM's envelope, its levels, pitches and LFO by DXconvert's tables (fm_tables_4op.h).

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

#include "fm_patch.h"
#include "fm_tables_4op.h"

namespace songcore {

struct FmFileVoice {
    std::string name;
    FmPatch     patch;
    int         ops = 6;   // the mode it plays in: 6, 4 or 2 operators
};

// Every file FM reads, of any mode.
inline const std::vector<std::string>& fm_extensions() {
    static const std::vector<std::string> ALL = {"syx", "opm", "tfi", "dmp", "sbi", "wopl", "ibk", "op2"};
    return ALL;
}

namespace fm_detail {

using Bytes = std::vector<uint8_t>;

inline int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

inline std::string text_name(const uint8_t* p, size_t n) {
    std::string s;
    for (size_t i = 0; i < n && p[i] != 0; ++i) s += (p[i] >= 32 && p[i] < 127) ? static_cast<char>(p[i]) : ' ';
    while (!s.empty() && s.back() == ' ') s.pop_back();
    while (!s.empty() && s.front() == ' ') s.erase(s.begin());
    return s;
}

inline int32_t log2_q24(double ratio) { return static_cast<int32_t>(std::lround(std::log2(ratio) * 16777216.0)); }

// The DX7's detune: 7 is none, a step about a cent.
inline int32_t dx7_detune(int steps) { return 12606 * steps; }

// 0.75 dB steps of an output level the DX7 counts 0..99 but a 4-op voice may pass (OUT 99 = DX7 106).
inline uint8_t scaled_out(int dx7ol) {
    return static_cast<uint8_t>(dx7ol >= 20 ? clampi(28 + dx7ol, 0, 135) : fm_dx7_out(dx7ol));
}

// The DX7 LFO speed (0..99) nearest `hz`, by MSFA's formula for it.
inline uint8_t dx7_lfs(double hz) {
    int best = 0;
    double bestErr = 1e9;
    for (int r = 0; r < 100; ++r) {
        int sr = r == 0 ? 1 : (165 * r) >> 6;
        sr *= sr < 160 ? 11 : (11 + ((sr - 160) >> 4));
        const double f   = sr * 25190424.0 / 4294967296.0;
        const double err = std::fabs(std::log(f / (hz > 1e-4 ? hz : 1e-4)));
        if (err < bestErr) { bestErr = err; best = r; }
    }
    return static_cast<uint8_t>(best);
}

// The DX7 LFO delay (0..99) nearest `seconds`.
inline uint8_t dx7_lfd(double seconds) {
    if (seconds <= 0.0) return 0;
    return static_cast<uint8_t>(clampi(static_cast<int>(std::lround(std::log(seconds / 0.0346823) / std::log(1.0448752))), 0, 99));
}

// The DX7 AMD whose tremolo is nearest `db`.
inline uint8_t dx7_amd(double db) {
    int best = 0;
    for (int i = 1; i < 100; ++i)
        if (std::fabs(FM_AMD_DB[i] - db) < std::fabs(FM_AMD_DB[best] - db)) best = i;
    return static_cast<uint8_t>(best);
}

// ─── DX7 ─────────────────────────────────────────────────────────────────────────────────────────

// One voice in the 155-byte single-voice layout, operators OP6 first — the core's order.
inline FmFileVoice dx7_voice(const uint8_t* v) {
    FmFileVoice out;
    FmPatch& p = out.patch;
    for (int k = 0; k < FM_OPS; ++k) {
        const uint8_t* o = v + 21 * k;
        FmOperator& op = p.op[k];
        for (int i = 0; i < 4; ++i) {
            op.rate[i]  = static_cast<uint8_t>(clampi(o[i], 0, 99));
            op.level[i] = static_cast<uint8_t>(clampi(o[4 + i], 0, 99));
        }
        op.breakPoint   = static_cast<uint8_t>(clampi(o[8], 0, 99));
        op.leftDepth    = static_cast<uint8_t>(clampi(o[9], 0, 99));
        op.rightDepth   = static_cast<uint8_t>(clampi(o[10], 0, 99));
        op.leftCurve    = o[11] & 3;
        op.rightCurve   = o[12] & 3;
        op.rateScaling  = o[13] & 7;
        op.ampModSens   = o[14] & 3;
        op.velocitySens = o[15] & 7;
        op.out          = static_cast<uint8_t>(fm_dx7_out(o[16]));
        op.fixed        = o[17] & 1;
        const int coarse = o[18] & 31, fine = clampi(o[19], 0, 99), detune = clampi(o[20], 0, 14);
        // MSFA's own arithmetic (osc_freq), less the note.
        if (!op.fixed) {
            int32_t f = coarse == 0 ? -16777216 : log2_q24(coarse);
            if (fine) f += static_cast<int32_t>(std::floor(24204406.323123 * std::log(1 + 0.01 * fine) + 0.5));
            op.freq = f + dx7_detune(detune - 7);
        } else {
            op.freq = (4458616 * ((coarse & 3) * 100 + fine)) >> 3;
            op.freq += detune > 7 ? 13457 * (detune - 7) : 0;
        }
    }
    for (int i = 0; i < 4; ++i) {
        p.pitchRate[i]  = static_cast<uint8_t>(clampi(v[126 + i], 0, 99));
        p.pitchLevel[i] = static_cast<uint8_t>(clampi(v[130 + i], 0, 99));
    }
    p.algorithm = static_cast<uint8_t>(FM_ALG_DX7 + (v[134] & 31));
    p.feedback  = v[135] & 7;
    p.lfoSpeed  = static_cast<uint8_t>(clampi(v[137], 0, 99));
    p.lfoDelay  = static_cast<uint8_t>(clampi(v[138], 0, 99));
    p.lfoPmd    = static_cast<uint8_t>(clampi(v[139], 0, 99));
    p.lfoAmd    = static_cast<uint8_t>(clampi(v[140], 0, 99));
    p.lfoSync   = v[141] & 1;
    p.lfoWave   = static_cast<uint8_t>(clampi(v[142], 0, 5));
    p.lfoPms    = v[143] & 7;
    p.transpose = static_cast<int8_t>(clampi(v[144], 0, 48) - 24);
    out.name    = text_name(v + 145, 10);
    return out;
}

// A bank voice: 128 packed bytes into the 155-byte layout.
inline void dx7_unpack(const uint8_t* b, uint8_t* v) {
    for (int k = 0; k < 6; ++k) {
        const uint8_t* o = b + 17 * k;
        uint8_t*       u = v + 21 * k;
        for (int i = 0; i < 11; ++i) u[i] = o[i] & 127;
        u[11] = o[11] & 3;
        u[12] = (o[11] >> 2) & 3;
        u[13] = o[12] & 7;
        u[20] = (o[12] >> 3) & 15;
        u[14] = o[13] & 3;
        u[15] = (o[13] >> 2) & 7;
        u[16] = o[14] & 127;
        u[17] = o[15] & 1;
        u[18] = (o[15] >> 1) & 31;
        u[19] = o[16] & 127;
    }
    for (int i = 0; i < 9; ++i) v[126 + i] = b[102 + i] & 127;   // pitch envelope, algorithm
    v[135] = b[111] & 7;
    v[136] = (b[111] >> 3) & 1;
    for (int i = 0; i < 4; ++i) v[137 + i] = b[112 + i] & 127;
    v[141] = b[116] & 1;
    v[142] = (b[116] >> 1) & 7;
    v[143] = (b[116] >> 4) & 7;
    for (int i = 0; i < 11; ++i) v[144 + i] = b[117 + i] & 127;   // transpose, name
}

// Yamaha's sysex: F0 43 0n <format> <count hi> <count lo> <data> <sum> F7. Calls `each` with the format
// and the data of every message in the file, where the whole message is there.
template <typename Each>
void each_yamaha_message(const Bytes& f, Each each) {
    for (size_t i = 0; i + 6 <= f.size(); ++i) {
        if (f[i] != 0xF0 || f[i + 1] != 0x43 || (f[i + 2] & 0xF0) != 0x00) continue;
        const int    format = f[i + 3];
        const size_t count  = (static_cast<size_t>(f[i + 4] & 127) << 7) | (f[i + 5] & 127);
        if (i + 6 + count > f.size()) continue;
        each(format, &f[i + 6], count);
        i += 5 + count;
    }
}

inline std::vector<FmFileVoice> read_dx7(const Bytes& f) {
    std::vector<FmFileVoice> out;
    uint8_t v[155];
    auto bank = [&](const uint8_t* d) {
        for (int n = 0; n < 32; ++n) {
            dx7_unpack(d + 128 * n, v);
            out.push_back(dx7_voice(v));
        }
    };
    each_yamaha_message(f, [&](int format, const uint8_t* d, size_t count) {
        if (format == 0x09 && count == 4096) bank(d);
        if (format == 0x00 && count == 155) out.push_back(dx7_voice(d));
    });
    // A bank with no sysex around it.
    if (out.empty() && f.size() == 4096) bank(f.data());
    return out;
}

// ─── The four-operator family ────────────────────────────────────────────────────────────────────

// One operator of a four-operator voice, as the chip's registers hold it: every format of this family
// is played by the chip's own envelope (synths/fm.cpp). AR D1R D2R 0..31, RR and SL 0..15 (SL 0 = the
// top), KS 0..3; an OPL's rates are 0..15 and its KS its KSR bit.
struct FourOp {
    int ar = 31, d1r = 0, d2r = 0, rr = 15, sl = 0, ks = 0;
    int ksl = 0;                 // an OPL's KSL register, 0..3
    int ssg = 0;                 // the OPN's SSG-EG: bit 3 on, bits 0..2 the shape
    int egShift = 0;             // the TX81Z's EG SHIFT 0..3
    int dt1 = 0, mul = 1;        // a chip's DT1 (−3..3) and MUL, played in Hz by the key
    int vib = 0;                 // an OPL operator's VIB
    int ls = 0, kvs = 0, ame = 0;   // a DX21's level scaling and velocity sensitivity; AM sensitivity
    int out = 0;                 // a DX21's OUT 0..99, or −1 when `outScaled` is set (a chip's TL)
    int outScaled = 0;
    bool silent = false;         // a chip's AR 0: it never starts
    double ratio = 1.0;          // or the Hz, when fixed
    bool fixed = false;
    int wave = FM_SINE;
};

inline FmOperator four_op(const FourOp& s) {
    namespace t = fm_4op;
    FmOperator o;
    o.breakPoint   = 15;   // C1
    o.rightDepth   = static_cast<uint8_t>(clampi(s.ls, 0, 99));
    o.rightCurve   = 1;    // −EXP
    o.ampModSens   = static_cast<uint8_t>(s.ame);
    o.velocitySens = static_cast<uint8_t>(clampi(s.kvs, 0, 7));
    if (s.silent) o.out = 0;
    else if (s.out >= 0) o.out = scaled_out(s.out < 92 ? t::OUT_4OP[clampi(s.out, 0, 127)] : s.out + 7);
    else o.out = static_cast<uint8_t>(clampi(s.outScaled, 0, 135));
    o.fixed = s.fixed ? 1 : 0;
    o.freq  = log2_q24(s.ratio > 0.0 ? s.ratio : 0.5);
    o.wave  = static_cast<uint8_t>(s.wave);
    o.ar  = static_cast<uint8_t>(s.ar);  o.d1r = static_cast<uint8_t>(s.d1r); o.d2r = static_cast<uint8_t>(s.d2r);
    o.rr  = static_cast<uint8_t>(s.rr);  o.sl  = static_cast<uint8_t>(s.sl);  o.ks  = static_cast<uint8_t>(s.ks);
    o.ksl = static_cast<uint8_t>(s.ksl); o.ssg = static_cast<uint8_t>(s.ssg);
    o.egShift = static_cast<uint8_t>(s.egShift & 3);
    o.dt1 = static_cast<int8_t>(clampi(s.dt1, -3, 3));
    o.mul = static_cast<uint8_t>(clampi(s.mul, 0, 15));
    o.vib = static_cast<uint8_t>(s.vib ? 1 : 0);
    return o;
}

// A 4-op voice: the operators in M1 C1 M2 C2 order (the DX21's OP4 OP3 OP2 OP1) into slots 2..5.
inline void place_four(FmPatch& p, const FourOp (&ops)[4], FmChip chip) {
    for (int k = 0; k < 4; ++k) p.op[2 + k] = four_op(ops[k]);
    p.outAtten = 8;
    p.chip     = chip;
}

// The chip's MUL under a DX21 coarse ratio, which is MUL (0 = ×0.5) times one of the DT2 steps; DT1 is
// scaled by MUL alone.
inline int dx21_mul(double ratio) {
    static constexpr double DT2[4] = {1.0, 1.414, 1.57, 1.73};
    int    best = 1;
    double err  = 1e9;
    for (double f : DT2) {
        const double m = ratio / f, whole = m < 0.75 ? 0.5 : std::round(m), e = std::fabs(m - whole) / whole;
        if (e < err) { err = e; best = whole < 1.0 ? 0 : static_cast<int>(whole); }
    }
    return clampi(best, 0, 15);
}

// The DX21 family's voice in its 128-byte bank layout (with the TX81Z's extra bytes), as DXconvert reads it.
inline FmFileVoice dx21_voice(const uint8_t* m) {
    namespace t = fm_4op;
    FmFileVoice out;
    FmPatch& p = out.patch;
    // VMEM order OP4 OP2 OP3 OP1 to M1 C1 M2 C2.
    static constexpr int SLOT[4] = {0, 2, 1, 3};
    static constexpr int TX_WAVE[8] = {FM_SINE, FM_SQ_SINE, FM_HALF, FM_SQ_HALF, FM_ALT, FM_SQ_ALT, FM_CAMEL, FM_SQ_CAMEL};
    const int ams = (m[45] >> 2) & 3;
    FourOp ops[4];
    for (int n = 0; n < 4; ++n) {
        const uint8_t* o = m + 10 * n;
        FourOp& s = ops[SLOT[n]];
        s.ar  = o[0] & 31;
        s.d1r = o[1] & 31;
        s.d2r = o[2] & 31;
        s.rr  = o[3] & 15;
        s.sl  = 15 - (o[4] & 15);   // D1L counts up from the bottom, SL down
        s.ls  = o[5] & 127;
        s.ame = ((o[6] >> 6) & 1) * ams;
        s.kvs = ((o[9] >> 5) & 1) ? 0 : (o[6] & 7);   // a reversed KVS (V50) plays as none
        s.out = o[7] & 127;
        s.ks  = (o[9] >> 3) & 3;
        s.dt1 = clampi(o[9] & 7, 0, 6) - 3;   // DET is the chip's DT1
        const uint8_t a = m[73 + 2 * n], b = m[74 + 2 * n];
        s.egShift = (a >> 4) & 3;
        s.wave    = TX_WAVE[(b >> 4) & 7];
        const int crs = o[8] & 63, fine = b & 15;
        s.fixed = (a >> 3) & 1;
        if (s.fixed) {
            const double base = (crs >> 2) == 0 ? 0.5 : (crs >> 2);
            s.ratio = (base * 16 + fine) * std::pow(2.0, a & 7) / (((a >> 6) & 1) ? 300.0 : 1.0);
        } else {
            s.ratio = t::FREQ_4OP_X100[16 * crs + fine] / 100.0;
            s.mul   = dx21_mul(t::FREQ_4OP_X100[16 * crs] / 100.0);
        }
    }
    place_four(p, ops, FM_CHIP_OPM);
    p.algorithm = static_cast<uint8_t>(FM_ALG_4OP + (m[40] & 7));
    p.feedback  = (m[40] >> 3) & 7;
    p.lfoSync   = (m[40] >> 6) & 1;
    p.lfoSpeed  = dx7_lfs(t::LFS_4OP_HZ[clampi(m[41], 0, 99)]);
    p.lfoDelay  = dx7_lfd(t::lfd_seconds_4op(clampi(m[42], 0, 99)));
    p.lfoPms    = (m[45] >> 4) & 7;
    p.lfoPmd    = static_cast<uint8_t>(clampi(static_cast<int>(clampi(m[43], 0, 99) * t::PMS_FACTOR_4OP[p.lfoPms]), 0, 99));
    p.lfoAmd    = dx7_amd(t::AMD_4OP_DB[clampi(m[44], 0, 99)]);
    static constexpr int LFW[4] = {2, 3, 0, 5};   // saw up, square, triangle, S/H
    p.lfoWave   = static_cast<uint8_t>(LFW[m[45] & 3]);
    p.transpose = static_cast<int8_t>(clampi(m[46], 0, 48) - 24);
    out.name    = text_name(m + 57, 10);
    // The DX21's pitch envelope; a TX81Z has none and may leave the bytes at 0 — kept flat then.
    if (m[70] | m[71] | m[72]) {
        p.pitchRate[0]  = t::PR_4OP[m[67] & 127];
        p.pitchRate[1]  = static_cast<uint8_t>(t::PR_4OP[m[68] & 127] > 98 ? 98 : t::PR_4OP[m[68] & 127]);
        p.pitchRate[2]  = 99;
        p.pitchRate[3]  = t::PR_4OP[m[69] & 127];
        p.pitchLevel[0] = static_cast<uint8_t>(clampi(m[70], 0, 99));
        p.pitchLevel[1] = static_cast<uint8_t>(clampi(m[71], 0, 99));
        p.pitchLevel[2] = static_cast<uint8_t>(clampi(m[71], 0, 99));
        p.pitchLevel[3] = static_cast<uint8_t>(clampi(m[72], 0, 99));
    }
    return out;
}

// A single voice (VCED, 93 bytes) and the TX81Z's extra (ACED, 23 bytes, or none) into the bank layout.
inline void dx21_pack(const uint8_t* vc, const uint8_t* ac, uint8_t* m) {
    for (int i = 0; i < 128; ++i) m[i] = 0;
    for (int n = 0; n < 4; ++n) {
        const uint8_t* o = vc + 13 * n;
        uint8_t*       b = m + 10 * n;
        for (int i = 0; i < 5; ++i) b[i] = o[i];
        b[5] = o[5] & 127;
        b[6] = static_cast<uint8_t>(((o[8] & 1) << 6) | ((o[7] & 7) << 3) | (o[9] & 7));
        b[7] = o[10];
        b[8] = o[11];
        b[9] = static_cast<uint8_t>(((o[9] >> 3) & 1) << 5 | ((o[6] & 3) << 3) | (o[12] & 7));
        if (ac) {
            const uint8_t* x = ac + 5 * n;
            m[73 + 2 * n] = static_cast<uint8_t>(((x[4] & 3) << 4) | ((x[0] & 1) << 3) | (x[1] & 7));
            m[74 + 2 * n] = static_cast<uint8_t>(((x[3] & 7) << 4) | (x[2] & 15));
        }
    }
    m[40] = static_cast<uint8_t>(((vc[58] & 1) << 6) | ((vc[53] & 7) << 3) | (vc[52] & 7));
    for (int i = 0; i < 4; ++i) m[41 + i] = vc[54 + i] & 127;
    m[45] = static_cast<uint8_t>(((vc[60] & 7) << 4) | ((vc[61] & 3) << 2) | (vc[59] & 3));
    m[46] = vc[62] & 63;
    for (int i = 0; i < 10; ++i) m[57 + i] = vc[77 + i];
    for (int i = 0; i < 6; ++i) m[67 + i] = vc[87 + i];
}

inline std::vector<FmFileVoice> read_dx21(const Bytes& f) {
    std::vector<FmFileVoice> out;
    const uint8_t* aced = nullptr;
    uint8_t m[128];
    each_yamaha_message(f, [&](int format, const uint8_t* d, size_t count) {
        if (format == 0x04 && count == 4096) {
            for (int n = 0; n < 32; ++n) out.push_back(dx21_voice(d + 128 * n));
        } else if (format == 0x7E && count == 33 && d[4] == '8' && d[5] == '9' && d[6] == '7' && d[7] == '6' &&
                   d[8] == 'A' && d[9] == 'E') {
            aced = d + 10;   // the next VCED's
        } else if (format == 0x03 && count == 93) {
            dx21_pack(d, aced, m);
            out.push_back(dx21_voice(m));
            aced = nullptr;
        }
    });
    return out;
}

// ─── OPM / OPN registers ─────────────────────────────────────────────────────────────────────────

// An OPM or OPN operator's registers. `dt` is signed (−3..+3); `mul` 0 is ×0.5; `dt2` 0..3 (OPM only).
struct ChipOp {
    int ar = 31, d1r = 0, d2r = 0, rr = 15, sl = 0, tl = 127, ks = 0, mul = 1, dt = 0, dt2 = 0, am = 0;
    int ssg = 0;   // the OPN's SSG-EG: bit 3 on, bits 0..2 the shape
};

inline FourOp chip_four_op(const ChipOp& c) {
    static constexpr double DT2_CENTS[4] = {0.0, 600.0, 781.0, 950.0};
    FourOp s;
    s.ar  = clampi(c.ar, 0, 31); s.d1r = clampi(c.d1r, 0, 31); s.d2r = clampi(c.d2r, 0, 31);
    s.rr  = clampi(c.rr, 0, 15); s.sl  = clampi(c.sl, 0, 15);   s.ks  = clampi(c.ks, 0, 3);
    s.ssg = c.ssg & 15;
    s.silent = c.ar == 0;
    s.out = -1;
    s.outScaled = 134 - clampi(c.tl, 0, 127);
    s.ame = c.am ? 3 : 0;
    s.ratio = (c.mul == 0 ? 0.5 : c.mul) * std::pow(2.0, DT2_CENTS[clampi(c.dt2, 0, 3)] / 1200.0);
    s.dt1 = clampi(c.dt, -3, 3);
    s.mul = clampi(c.mul, 0, 15);
    return s;
}

// The chip's register order (M1 M2 C1 C2; the OPN's S1 S3 S2 S4) into M1 C1 M2 C2. The chip's LFO is
// not the DX7's: an OPM file's own runs from `opmLfo`; the OPN's is the song's, off as a song starts.
inline void place_chip(FmPatch& p, const ChipOp (&regs)[4], int alg, int fb, FmChip chip) {
    FourOp ops[4];
    static constexpr int SLOT[4] = {0, 2, 1, 3};
    for (int n = 0; n < 4; ++n) ops[SLOT[n]] = chip_four_op(regs[n]);
    place_four(p, ops, chip);
    p.algorithm = static_cast<uint8_t>(FM_ALG_4OP + (alg & 7));
    p.feedback  = static_cast<uint8_t>(fb & 7);
}

// TFM Music Maker: 42 bytes, registers in the OPN's order.
inline std::vector<FmFileVoice> read_tfi(const Bytes& f, const std::string& name) {
    if (f.size() != 42) return {};
    FmFileVoice v;
    ChipOp r[4];
    for (int n = 0; n < 4; ++n) {
        const uint8_t* o = &f[2 + 10 * n];
        r[n].mul = o[0] & 15; r[n].dt = clampi(o[1], 0, 6) - 3; r[n].tl = o[2] & 127; r[n].ks = o[3] & 3;
        r[n].ar = o[4] & 31; r[n].d1r = o[5] & 31; r[n].d2r = o[6] & 31; r[n].rr = o[7] & 15; r[n].sl = o[8] & 15;
        r[n].ssg = o[9] & 15;
    }
    place_chip(v.patch, r, f[0], f[1], FM_CHIP_OPN);
    v.name = name;
    return {v};
}

// DefleMask's instrument file, FM kind, versions up to 11. Follows Furnace's `loadDMP` (GPL-2.0-or-later,
// see THIRD-PARTY-NOTICES), including its guess at the operator count from the file's size.
inline std::vector<FmFileVoice> read_dmp(const Bytes& f, const std::string& name) {
    size_t i = 0;
    bool   cut = false;   // the file ended early
    auto next = [&]() -> int {
        if (i < f.size()) return f[i++];
        cut = true;
        return 0;
    };
    const int version = next();
    if (version > 11 || f.empty()) return {};
    int system = 2;
    if (version >= 11) system = next();
    if (system != 2 && system != 8 && system != 9) return {};   // the OPN and OPM machines only
    if (version > 1 && next() != 1) return {};                  // 1 = FM
    int ops = 4;
    if (version < 10) {
        if (version > 1) ops = (f.size() == 51) ? (next(), 4) : (next() ? 4 : 2);
        else             ops = (f.size() == 49) ? (next(), 4) : (next() ? 2 : 4);
    }
    if (ops != 4) return {};
    if (version > 1) next();   // FMS: the depth of the chip's LFO, which the song switches on
    const int fb  = next();
    const int alg = next();
    next();                    // AMS, the same
    ChipOp r[4];
    for (int n = 0; n < 4; ++n) {
        r[n].mul = next() & 15; r[n].tl = next() & 127; r[n].ar = next() & 31; r[n].d1r = next() & 31;
        r[n].sl = next() & 15;  r[n].rr = next() & 15;  r[n].am = next() & 1;  r[n].ks = next() & 3;
        const int dt = next();
        r[n].dt  = clampi(dt & 15, 0, 6) - 3;
        r[n].dt2 = (dt >> 4) & 3;
        r[n].d2r = next() & 31;
        r[n].ssg = next() & 15;
    }
    if (cut) return {};
    FmFileVoice v;
    place_chip(v.patch, r, alg, fb, system == 2 ? FM_CHIP_OPN : FM_CHIP_OPM);
    v.name = name;
    return {v};
}

// The OPM's noise rate at NFRQ 0..31: its shift register runs at twice its 55.9 kHz sample rate and is
// read every (NFRQ ^ 31) + 1 steps.
inline double opm_noise_hz(int nfrq) { return 3579545.0 / 32.0 / (((nfrq & 31) ^ 31) + 1); }

// VOPM's text: "@:n name", "LFO: LFRQ AMD PMD WF NFRQ", "CH: PAN FL CON AMS PMS SLOT NE", and
// "M1: / C1: / M2: / C2: AR D1R D2R RR D1L TL KS MUL DT1 DT2 AMS-EN".
inline std::vector<FmFileVoice> read_opm(const Bytes& f) {
    std::vector<FmFileVoice> out;
    const std::string text(f.begin(), f.end());
    std::string name;
    int lfo[5] = {}, ch[7] = {};
    ChipOp r[4];
    int seen = 0;
    // VOPM saves all 128 slots of a bank; one never edited is "no Name" with these values, and is skipped.
    static const std::vector<int> BLANK_LFO = {0, 0, 0, 0, 0}, BLANK_CH = {64, 0, 0, 0, 0, 64, 0},
                                  BLANK_OP = {31, 0, 0, 4, 0, 0, 0, 1, 0, 0, 0};
    bool blank = true;
    auto finish = [&]() {
        if ((seen & 0x3F) != 0x3F) return;   // name, CH and the four operators at least
        if (blank && name == "no Name") return;
        FmFileVoice v;
        place_chip(v.patch, r, ch[2], ch[1], FM_CHIP_OPM);
        const uint8_t lfoSet[5] = {static_cast<uint8_t>(clampi(lfo[0], 0, 255)), static_cast<uint8_t>(clampi(lfo[1], 0, 127)),
                                   static_cast<uint8_t>(clampi(lfo[2], 0, 127)), static_cast<uint8_t>(lfo[3] & 3),
                                   static_cast<uint8_t>(((ch[3] & 3) << 4) | (ch[4] & 7))};
        for (int i = 0; i < 5; ++i) v.patch.opmLfo[i] = lfoSet[i];
        // CH's SLOT mask switches operators off: bit 3 M1, 4 C1, 5 M2, 6 C2.
        static constexpr int MASK_SLOT[4] = {2, 3, 4, 5};
        for (int n = 0; n < 4 && (ch[5] & 0x78); ++n)
            if (!((ch[5] >> (3 + n)) & 1)) v.patch.op[MASK_SLOT[n]].out = 0;
        // NE: C2 sounds the chip's noise, at NFRQ's rate.
        if (ch[6]) {
            FmOperator& c2 = v.patch.op[5];
            c2.wave  = FM_NOISE;
            c2.fixed = 1;
            c2.freq  = log2_q24(opm_noise_hz(lfo[4]));
        }
        v.name = name;
        out.push_back(v);
    };
    size_t pos = 0;
    while (pos < text.size()) {
        size_t end = text.find('\n', pos);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(pos, end - pos);
        pos = end + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.pop_back();
        if (line.size() < 2 || line.compare(0, 2, "//") == 0) continue;
        const size_t colon = line.find(':');
        if (colon == std::string::npos) continue;
        const std::string key = line.substr(0, colon);
        std::vector<int> nums;
        {
            const char* s = line.c_str() + colon + 1;
            while (*s) {
                char* e = nullptr;
                const long n = std::strtol(s, &e, 10);
                if (e == s) { ++s; continue; }
                nums.push_back(static_cast<int>(n));
                s = e;
            }
        }
        if (key == "@") {
            finish();
            seen  = 1;
            blank = true;
            const std::string rest = line.substr(colon + 1);
            const size_t sp = rest.find_first_not_of(" \t0123456789");
            name = sp == std::string::npos ? "" : rest.substr(sp);
            while (!name.empty() && name.front() == ' ') name.erase(name.begin());
            for (int& x : lfo) x = 0;
        } else if (key == "LFO") {
            for (size_t k = 0; k < 5 && k < nums.size(); ++k) lfo[k] = nums[k];
            blank = blank && nums == BLANK_LFO;
        } else if (key == "CH" && nums.size() >= 6) {
            for (size_t k = 0; k < 7 && k < nums.size(); ++k) ch[k] = nums[k];
            seen |= 2;
            blank = blank && nums == BLANK_CH;
        } else if ((key == "M1" || key == "C1" || key == "M2" || key == "C2") && nums.size() >= 11) {
            // Register order M1 M2 C1 C2, as place_chip takes it.
            const int n = key == "M1" ? 0 : key == "M2" ? 1 : key == "C1" ? 2 : 3;
            blank = blank && nums == BLANK_OP;
            ChipOp& o = r[n];
            o.ar = nums[0]; o.d1r = nums[1]; o.d2r = nums[2]; o.rr = nums[3]; o.sl = nums[4]; o.tl = nums[5];
            o.ks = nums[6]; o.mul = nums[7] & 15;
            static constexpr int DT1[8] = {0, 1, 2, 3, 0, -1, -2, -3};
            o.dt = DT1[nums[8] & 7]; o.dt2 = nums[9] & 3; o.am = nums[10] > 0;
            seen |= 4 << n;
        }
    }
    finish();
    return out;
}

// ─── OPL ─────────────────────────────────────────────────────────────────────────────────────────

// One OPL operator as its five registers: 20 (AM VIB EGT KSR MULT), 40 (KSL TL), 60 (AR DR), 80 (SL RR), E0.
struct OplOp {
    uint8_t chr = 0, scale = 0, ad = 0, sr = 0, wave = 0;
};

inline FourOp opl_four_op(const OplOp& r) {
    static constexpr double MULT[16] = {0.5, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 10, 12, 12, 15, 15};
    FourOp s;
    s.ar  = r.ad >> 4;
    s.d1r = r.ad & 15;
    s.sl  = r.sr >> 4;
    s.rr  = r.sr & 15;
    // A sustaining operator (EGT) holds at SL; the other decays on at its release rate.
    s.d2r = (r.chr & 0x20) ? 0 : s.rr;
    s.ks  = (r.chr & 0x10) ? 1 : 0;
    s.ksl = r.scale >> 6;
    s.vib = (r.chr & 0x40) ? 1 : 0;
    s.mul = r.chr & 15;
    s.silent = s.ar == 0;
    s.out = -1;
    s.outScaled = 134 - (r.scale & 63);
    s.ame = (r.chr & 0x80) ? 3 : 0;
    s.ratio = MULT[r.chr & 15];
    s.wave = r.wave & 7;
    return s;
}

// The chip's tremolo and vibrato depths: a bank may switch the deep ones on for every voice.
struct OplDepth {
    bool deepAm = false, deepVib = false;
};

// A two-operator voice (modulator, carrier), a four-operator one (OPL3 operators 1..4), or two
// two-operator voices sounding at once — `count` 4 with `twoVoices`: ops 0-1 the first voice, 2-3 the
// second, which plays `secondSemis` above the first (its own note offset and detune).
inline FmFileVoice opl_voice(const OplOp* ops, int count, int fbConn1, int fbConn2, int noteOffset,
                             const std::string& name, OplDepth depth = {}, bool twoVoices = false,
                             double secondSemis = 0.0) {
    FmFileVoice v;
    FmPatch& p = v.patch;
    FourOp s[4];
    for (int n = 0; n < count; ++n) s[n] = opl_four_op(ops[n]);
    for (int n = 0; n < count; ++n) {
        FmOperator o = four_op(s[n]);
        // Two voices: the second pair in slots 2-3, the first in 4-5, where the 2-op algorithms play.
        const int slot = twoVoices ? (n < 2 ? 4 + n : n) : FM_OPS - count + n;
        if (twoVoices && n >= 2) o.freq += log2_q24(std::pow(2.0, secondSemis / 12.0));
        p.op[slot] = o;
    }
    p.outAtten  = 8;
    p.chip      = FM_CHIP_OPL;   // its tremolo and vibrato are the chip's own, per operator
    p.feedback  = static_cast<uint8_t>((fbConn1 >> 1) & 7);
    if (twoVoices) p.feedback2 = static_cast<uint8_t>((fbConn2 >> 1) & 7);
    const int conns = (fbConn1 & 1) | ((fbConn2 & 1) << 1);
    p.algorithm = static_cast<uint8_t>(count == 2 ? FM_ALG_2OP + (fbConn1 & 1)
                                                  : (twoVoices ? FM_ALG_DOUBLE : FM_ALG_OPL4) + conns);
    p.oplDeep   = static_cast<uint8_t>((depth.deepAm ? 1 : 0) | (depth.deepVib ? 2 : 0));
    p.transpose = static_cast<int8_t>(clampi(noteOffset, -48, 48));
    v.name      = name;
    return v;
}

// 11 bytes, the SBI order: chars, scales, ADs, SRs, waves (modulator then carrier), then FB/CONN.
inline void sbi_pair(const uint8_t* d, OplOp& mod, OplOp& car) {
    mod.chr = d[0]; car.chr = d[1]; mod.scale = d[2]; car.scale = d[3]; mod.ad = d[4]; car.ad = d[5];
    mod.sr = d[6]; car.sr = d[7]; mod.wave = d[8]; car.wave = d[9];
}

inline std::vector<FmFileVoice> read_sbi(const Bytes& f, int ops, const std::string& fallback) {
    if (f.size() < 4 + 32 + 11) return {};
    const bool two  = (f[0] == 'S' && f[1] == 'B' && f[2] == 'I') || (f[0] == '2' && f[1] == 'O' && f[2] == 'P');
    const bool four = f[0] == '4' && f[1] == 'O' && f[2] == 'P';
    if (f[3] != 0x1A || (ops == 2 && !two) || (ops == 4 && !four)) return {};
    std::string name = text_name(&f[4], 32);
    if (name.empty()) name = fallback;
    OplOp o[4];
    if (two) {
        sbi_pair(&f[36], o[0], o[1]);
        return {opl_voice(o, 2, f[46], 0, 0, name)};
    }
    if (f.size() < 4 + 32 + 22) return {};
    sbi_pair(&f[36], o[0], o[1]);
    sbi_pair(&f[47], o[2], o[3]);
    return {opl_voice(o, 4, f[46], f[57], 0, name)};
}

// 128 SBI bodies of 16 bytes, then 128 names of 9.
inline std::vector<FmFileVoice> read_ibk(const Bytes& f, const std::string& fallback) {
    if (f.size() < 4 + 128 * 16 || f[0] != 'I' || f[1] != 'B' || f[2] != 'K' || f[3] != 0x1A) return {};
    std::vector<FmFileVoice> out;
    for (int n = 0; n < 128; ++n) {
        const uint8_t* d = &f[4 + 16 * n];
        bool any = false;
        for (int i = 0; i < 11; ++i) any = any || d[i];
        if (!any) continue;
        const size_t at = 4 + 128 * 16 + 9 * static_cast<size_t>(n);
        std::string name = at + 9 <= f.size() ? text_name(&f[at], 9) : "";
        if (name.empty()) name = fallback + " " + std::to_string(n + 1);
        OplOp o[2];
        sbi_pair(d, o[0], o[1]);
        out.push_back(opl_voice(o, 2, d[10], 0, 0, name));
    }
    return out;
}

// DMX's GENMIDI: 175 instruments of 36 bytes, then 175 names of 32. An instrument: flags (1 a fixed
// note, 4 two voices), the second voice's detune (128 none, a step 1/64 semitone), the fixed note, then
// two 16-byte voices.
inline std::vector<FmFileVoice> read_op2(const Bytes& f) {
    static const char MAGIC[] = "#OPL_II#";
    if (f.size() < 8 + 175 * 36) return {};
    for (int i = 0; i < 8; ++i) if (f[i] != static_cast<uint8_t>(MAGIC[i])) return {};
    std::vector<FmFileVoice> out;
    for (int n = 0; n < 175; ++n) {
        const uint8_t* d = &f[8 + 36 * n];
        const int flags = d[0] | (d[1] << 8);
        // Each operator: 20, 60, 80, E0, then KSL (40's top bits, in place) and TL apart.
        auto voice = [](const uint8_t* v, OplOp* o) {
            o[0].chr = v[0]; o[0].ad = v[1]; o[0].sr = v[2]; o[0].wave = v[3];
            o[0].scale = static_cast<uint8_t>((v[4] & 0xC0) | (v[5] & 63));
            o[1].chr = v[7]; o[1].ad = v[8]; o[1].sr = v[9]; o[1].wave = v[10];
            o[1].scale = static_cast<uint8_t>((v[11] & 0xC0) | (v[12] & 63));
            return static_cast<int>(static_cast<int16_t>(v[14] | (v[15] << 8)));   // the note offset
        };
        OplOp o[4];
        const int offset1 = voice(d + 4, o);
        const int offset2 = voice(d + 20, o + 2);
        const size_t at = 8 + 175 * 36 + 32 * static_cast<size_t>(n);
        std::string name = at + 32 <= f.size() ? text_name(&f[at], 32) : "";
        if (name.empty()) name = "GENMIDI " + std::to_string(n + 1);
        const bool two = flags & 4;
        out.push_back(opl_voice(o, two ? 4 : 2, d[4 + 6], d[20 + 6], offset1, name, {}, two,
                                offset2 - offset1 + (d[2] - 128) / 64.0));
        if (flags & 1) out.back().patch.fixedNote = static_cast<int8_t>(clampi(d[3], 0, 127));
    }
    return out;
}

// libADLMIDI's bank: "WOPL3-BANK", melodic then percussion banks of 128. Operators in each instrument as
// carrier 1, modulator 1, carrier 2, modulator 2. `ops` 0 reads the voices of both modes.
inline std::vector<FmFileVoice> read_wopl(const Bytes& f, int ops, const std::string& fallback) {
    static const char MAGIC[] = "WOPL3-BANK";
    if (f.size() < 19) return {};
    for (int i = 0; i < 10; ++i) if (f[i] != static_cast<uint8_t>(MAGIC[i])) return {};
    const int version = f[11] | (f[12] << 8);
    const int melodic = (f[13] << 8) | f[14], percussion = (f[15] << 8) | f[16];
    const OplDepth depth{(f[17] & 1) != 0, (f[17] & 2) != 0};
    size_t i = 19;
    if (version >= 2) i += 34 * static_cast<size_t>(melodic + percussion);
    const size_t size = version >= 3 ? 66 : 62;
    std::vector<FmFileVoice> out;
    for (int n = 0; n < 128 * (melodic + percussion) && i + size <= f.size(); ++n, i += size) {
        const uint8_t* d = &f[i];
        const int flags = d[39];
        const bool four = (flags & 1) && !(flags & 2);
        const bool two  = (flags & 3) == 3;   // two 2-op voices at once
        if ((flags & 4) || (ops != 0 && (ops == 4) != four)) continue;   // blank, or the other mode's
        bool any = false;
        for (int k = 42; k < 62; ++k) any = any || d[k];
        if (!any) continue;
        auto op = [&](int k) {
            const uint8_t* r = d + 42 + 5 * k;
            OplOp o;
            o.chr = r[0]; o.scale = r[1]; o.ad = r[2]; o.sr = r[3]; o.wave = r[4];
            return o;
        };
        std::string name = text_name(d, 32);
        if (name.empty()) name = fallback + " " + std::to_string(n + 1);
        const int noteOffset  = static_cast<int16_t>((d[32] << 8) | d[33]);
        const int noteOffset2 = static_cast<int16_t>((d[34] << 8) | d[35]);
        if (four || two) {
            const OplOp o[4] = {op(1), op(0), op(3), op(2)};
            // The second voice's detune, in the spec's words: ((X + 128) >> 1) − 64, over 32 semitones.
            const double detune = ((((static_cast<int8_t>(d[37]) + 128) >> 1) - 64) / 32.0);
            out.push_back(opl_voice(o, 4, d[40], d[41], noteOffset, name, depth, two,
                                    noteOffset2 - noteOffset + detune));
        } else {
            const OplOp o[2] = {op(1), op(0)};
            out.push_back(opl_voice(o, 2, d[40], 0, noteOffset, name, depth));
        }
        out.back().ops = four ? 4 : 2;
        // A rhythm-mode drum: the chip's own drum from the two operators (op[4] the modulator, op[5]
        // the carrier). Its channel sounds twice as loud. The bass drum with AM leaves its first
        // operator out; the tom is its modulator alone.
        if (const int drum = (flags >> 3) & 7; !four && !two && drum >= FM_RHYTHM_BD && drum <= FM_RHYTHM_HH) {
            FmPatch& p = out.back().patch;
            p.rhythm   = static_cast<uint8_t>(drum);
            p.outAtten = 0;
            if (drum == FM_RHYTHM_BD && (d[40] & 1)) {
                p.algorithm = FM_ALG_2OP;
                p.op[4].out = 0;
            } else if (drum == FM_RHYTHM_TT) {
                p.op[5]     = p.op[4];
                p.op[4].out = 0;
                p.algorithm = FM_ALG_2OP;
                p.feedback  = 0;
            }
        }
        // A percussion bank's instruments, and any marked so, play their own key.
        if ((n >= 128 * melodic && d[38] > 0) || (flags & 0x40))
            out.back().patch.fixedNote = static_cast<int8_t>(clampi(d[38], 0, 127));
    }
    return out;
}

}  // namespace fm_detail

// Every voice of an `ops`-operator mode in a file, by its extension (lower case). `fallback` names a
// voice the file leaves unnamed. Empty when the file holds none for that mode.
inline std::vector<FmFileVoice> fm_read_voices(const std::vector<uint8_t>& bytes, const std::string& ext, int ops,
                                               const std::string& fallback) {
    using namespace fm_detail;
    if (ext == "syx") return ops == 6 ? read_dx7(bytes) : ops == 4 ? read_dx21(bytes) : std::vector<FmFileVoice>{};
    if (ops == 4) {
        if (ext == "opm") return read_opm(bytes);
        if (ext == "tfi") return read_tfi(bytes, fallback);
        if (ext == "dmp") return read_dmp(bytes, fallback);
    }
    if (ext == "sbi" && ops != 6) return read_sbi(bytes, ops, fallback);
    if (ext == "wopl" && ops != 6) return read_wopl(bytes, ops, fallback);
    if (ops == 2) {
        if (ext == "ibk") return read_ibk(bytes, fallback);
        if (ext == "op2") return read_op2(bytes);
    }
    return {};
}

// Every voice of a file, of whichever mode, each marked with it. Only a .wopl bank mixes modes; its
// voices keep the bank's order.
inline std::vector<FmFileVoice> fm_read_voices(const std::vector<uint8_t>& bytes, const std::string& ext,
                                               const std::string& fallback) {
    if (ext == "wopl") return fm_detail::read_wopl(bytes, 0, fallback);
    for (int ops : {6, 4, 2}) {
        std::vector<FmFileVoice> out = fm_read_voices(bytes, ext, ops, fallback);
        if (out.empty()) continue;
        for (FmFileVoice& v : out) v.ops = ops;
        return out;
    }
    return {};
}

}  // namespace songcore

#endif  // POCKETTRACKER_SONGCORE_FM_FORMATS_H
