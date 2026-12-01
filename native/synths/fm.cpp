#include "fm.h"

#include <algorithm>
#include <cmath>
#include <cstring>

// MSFA's headers are vendored: their warnings are not ours.
#if defined(_MSC_VER)
#pragma warning(push, 0)
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wextra"
#pragma GCC diagnostic ignored "-Wshadow"
#endif
#include "msfa/synth.h"
#include "msfa/dx7_scaling.h"
#include "msfa/exp2.h"
#include "msfa/fm_op_kernel.h"
#include "msfa/sin.h"
#if defined(_MSC_VER)
#pragma warning(pop)
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace synth {
namespace {

using songcore::FM_OPS;

// The core's sine and exponent tables: built once, before any audio thread runs.
struct Tables {
    Tables() {
        msfa::Sin::init();
        msfa::Exp2::init();
    }
};
const Tables TABLES;

constexpr int   LEVEL_THRESH = 1120;   // the core's: an operator below this gain is skipped
constexpr float Q24 = 16777216.0f;
// The OPM's noise register steps twice per chip sample: its 3.58 MHz clock over 32.
constexpr double OPM_NOISE_STEPS_HZ = 3579545.0 / 32.0;
// BRIGHT's reach: ±16 output-level steps (≈ ±12 dB) on every modulator; one step is 32 microsteps.
constexpr int   BRIGHT_STEPS = 16;
// ENV's reach: every envelope 16× faster at 00, ~16× slower at FF.
constexpr float ENV_OCTAVES = 4.0f;

int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

// ── The chips' envelope generator (as ymfm runs it; see THIRD-PARTY-NOTICES) ─────────────────────

// The 4-bit step for a 6-bit rate at a 3-bit point of the counter.
uint32_t attenuation_increment(uint32_t rate, uint32_t index) {
    static const uint32_t TABLE[64] = {
        0x00000000, 0x00000000, 0x10101010, 0x10101010, 0x10101010, 0x10101010, 0x11101110, 0x11101110,
        0x10101010, 0x10111010, 0x11101110, 0x11111110, 0x10101010, 0x10111010, 0x11101110, 0x11111110,
        0x10101010, 0x10111010, 0x11101110, 0x11111110, 0x10101010, 0x10111010, 0x11101110, 0x11111110,
        0x10101010, 0x10111010, 0x11101110, 0x11111110, 0x10101010, 0x10111010, 0x11101110, 0x11111110,
        0x10101010, 0x10111010, 0x11101110, 0x11111110, 0x10101010, 0x10111010, 0x11101110, 0x11111110,
        0x10101010, 0x10111010, 0x11101110, 0x11111110, 0x10101010, 0x10111010, 0x11101110, 0x11111110,
        0x11111111, 0x21112111, 0x21212121, 0x22212221, 0x22222222, 0x42224222, 0x42424242, 0x44424442,
        0x44444444, 0x84448444, 0x84848484, 0x88848884, 0x88888888, 0x88888888, 0x88888888, 0x88888888};
    return (TABLE[rate & 63] >> (4 * index)) & 15;
}

uint8_t effective_rate(int raw, int ksr) { return static_cast<uint8_t>(raw == 0 ? 0 : std::min(raw + ksr, 63)); }

// The chips' sample rates. The envelope ticks every third sample on the OPM (and the DX21 / TX81Z
// family's) and the OPN, every sample on the OPL; SSG-EG is looked at every sample.
double chip_sample_hz(int chip) {
    switch (chip) {
        case songcore::FM_CHIP_OPN: return 7670453.0 / 144.0;
        case songcore::FM_CHIP_OPL: return 14318180.0 / 288.0;
        default:                    return 3579545.0 / 64.0;
    }
}
int chip_env_divider(int chip) { return chip == songcore::FM_CHIP_OPL ? 1 : 3; }

// The OPN's and the OPL's pitch registers for `hz`: an octave block and a frequency number in it (the
// OPN's 11 bits, the OPL's 10), the lowest block that holds it. `scale` turns Hz into the number.
struct ChipFnum { int block = 0, fnum = 0; double scale = 1.0; };
ChipFnum chip_fnum(bool opl, double hz) {
    const int top = opl ? 1024 : 2048, bits = opl ? 20 : 21;
    ChipFnum r;
    for (r.block = 0; r.block < 8; ++r.block) {
        r.scale = std::exp2(bits - r.block) / chip_sample_hz(opl ? songcore::FM_CHIP_OPL : songcore::FM_CHIP_OPN);
        r.fnum  = static_cast<int>(std::lround(hz * r.scale));
        if (r.fnum < top) break;
    }
    r.block = std::min(r.block, 7);
    r.fnum  = std::min(r.fnum, top - 1);
    return r;
}

// The chip's keycode for a note at `hz`, which the rates' key scaling reads; and for the OPL, the
// block and the top of its frequency number, which its KSL reads.
struct ChipKey { int keycode = 0, block = 0, fnum = 0; };
ChipKey chip_key(int chip, double hz) {
    ChipKey k;
    if (chip == songcore::FM_CHIP_OPN || chip == songcore::FM_CHIP_OPL) {
        const bool opl = chip == songcore::FM_CHIP_OPL;
        const ChipFnum f = chip_fnum(opl, hz);
        k.block = f.block;
        k.fnum  = f.fnum;
        if (opl) {
            k.keycode = (k.block << 1) | ((k.fnum >> 9) & 1);
        } else {
            const int bf = (k.block << 11) | k.fnum;
            k.keycode = (((bf >> 10) & 15) << 1) | ((0xfe80 >> ((bf >> 7) & 15)) & 1);
        }
        return k;
    }
    // OPM: octaves start on C#; the keycode is the octave and which quarter of it.
    static const int CODE[12] = {0, 1, 2, 4, 5, 6, 8, 9, 10, 12, 13, 14};
    const int midi = static_cast<int>(std::lround(69.0 + 12.0 * std::log2(hz > 1.0 ? hz / 440.0 : 1.0 / 440.0)));
    const int n = midi - 61, oct = 4 + (n >= 0 ? n / 12 : -((11 - n) / 12));
    k.keycode = (clampi(oct, 0, 7) << 2) | (CODE[((n % 12) + 12) % 12] >> 2);
    return k;
}

// DT1's step by the keycode, in the chips' phase units (1/2^20 of a cycle a chip sample).
int detune_steps(int keycode, int dt) {
    static const uint8_t TABLE[32][4] = {
        {0, 0, 1, 2},  {0, 0, 1, 2},  {0, 0, 1, 2},  {0, 0, 1, 2},  {0, 1, 2, 2},  {0, 1, 2, 3},  {0, 1, 2, 3},
        {0, 1, 2, 3},  {0, 1, 2, 4},  {0, 1, 3, 4},  {0, 1, 3, 4},  {0, 1, 3, 5},  {0, 2, 4, 5},  {0, 2, 4, 6},
        {0, 2, 4, 6},  {0, 2, 5, 7},  {0, 2, 5, 8},  {0, 3, 6, 8},  {0, 3, 6, 9},  {0, 3, 7, 10}, {0, 4, 8, 11},
        {0, 4, 8, 12}, {0, 4, 9, 13}, {0, 5, 10, 14}, {0, 5, 11, 16}, {0, 6, 12, 17}, {0, 6, 13, 19},
        {0, 7, 14, 20}, {0, 8, 16, 22}, {0, 8, 16, 22}, {0, 8, 16, 22}, {0, 8, 16, 22}};
    const int s = TABLE[keycode & 31][std::min(dt < 0 ? -dt : dt, 3)];
    return dt < 0 ? -s : s;
}

// The OPM LFO's waveforms at `index` 0..255: AM 0..255, PM −128..127 (saw, square, triangle, noise).
void opm_lfo_wave(int wf, int index, int noise, int& am, int& pm) {
    uint8_t a = 0, p = 0;
    switch (wf & 3) {
        case 0: a = static_cast<uint8_t>(index ^ 0xff); p = static_cast<uint8_t>(index); break;
        case 1: a = (index & 0x80) ? 0 : 0xff; p = static_cast<uint8_t>(a ^ 0x80); break;
        case 2:
            a = static_cast<uint8_t>((index & 0x80) ? (index << 1) : ((index ^ 0xff) << 1));
            p = (index & 0x40) ? a : static_cast<uint8_t>(~a);
            break;
        default: a = p = static_cast<uint8_t>(noise); break;
    }
    am = a;
    pm = static_cast<int8_t>(p);
}

// `hz` on the chip's own frequency grid: the OPL's 10-bit and the OPN's 11-bit frequency number in
// its octave block, the OPM's key code in 1/64 semitones.
double chip_grid_hz(int chip, double hz) {
    if (hz <= 0.0) return hz;
    if (chip == songcore::FM_CHIP_OPM) return 440.0 * std::exp2(std::round(std::log2(hz / 440.0) * 768.0) / 768.0);
    const ChipFnum f = chip_fnum(chip == songcore::FM_CHIP_OPL, hz);
    return f.fnum / f.scale;
}

// The OPL's key scale level at 6 dB an octave, in 0.75 dB steps.
int opl_ksl(int block, int fnum) {
    static const uint8_t ATTEN[16] = {0, 24, 32, 37, 40, 43, 45, 47, 48, 50, 51, 52, 53, 54, 55, 56};
    return std::max(0, ATTEN[(fnum >> 6) & 15] - 8 * (block ^ 7));
}

}  // namespace

void ChipEnv::key_on() {
    state    = ATTACK;
    inverted = (ssg & 8) && (ssg & 4);
    if (rate[ATTACK] >= 62) att = 0;
}

void ChipEnv::key_off() {
    if (state == RELEASE) return;
    state = RELEASE;
    if (inverted) att = static_cast<uint16_t>((0x200 - att) & 0x3ff);
    inverted = false;
}

// Past the midpoint a shape holds, or repeats — turned over in the alternating shapes, and from phase 0
// in the others.
bool ChipEnv::ssg_state() {
    if (!(ssg & 8) || !(att & 0x200)) return false;
    const int mode  = ssg & 7;
    bool      reset = false;
    if (mode & 1) {
        inverted = ((mode >> 2) ^ (mode >> 1)) & 1;
        if (state != ATTACK) att = inverted ? 0x200 : 0x3ff;
    } else {
        inverted ^= (mode >> 1) & 1;
        if (state == DECAY || state == SUSTAIN) {
            // A restart, as a key-on: an attack rate of 62 or 63 is at the top at once.
            state = ATTACK;
            if (rate[ATTACK] >= 62) att = 0;
        }
        reset = !((mode >> 1) & 1);
    }
    if (state == RELEASE) att = 0x3ff;
    return reset;
}

void ChipEnv::clock(uint32_t counter) {
    if (state == ATTACK && att == 0) state = DECAY;
    if (state == DECAY && att >= sustain) state = SUSTAIN;
    const uint32_t r = rate[state], rs = r >> 2, c = counter << rs;
    if (c & 0x7ff) return;
    const uint32_t inc = attenuation_increment(r, (c >> (rs <= 11 ? 11 : rs)) & 7);
    if (state == ATTACK) {
        // ⚠️ The chip's ~att, as a positive count: att falls by ceil((att + 1) · inc / 16).
        if (r < 62) att = static_cast<uint16_t>(att - std::min<uint32_t>(att, ((att + 1u) * inc + 15u) >> 4));
    } else {
        uint32_t a = att;
        if (!(ssg & 8))       a += inc;
        else if (a < 0x200)   a += 4 * inc;
        att = static_cast<uint16_t>(a >= 0x400 ? 0x3ff : a);
    }
}

void ChipEnv::run(uint32_t counter, uint32_t n) {
    while (n > 0) {
        if (state == ATTACK && att == 0) state = DECAY;
        if (state == DECAY && att >= sustain) state = SUSTAIN;
        const uint32_t r = rate[state];
        if (r == 0) return;   // nothing moves until a key changes the state
        // The rate steps on the ticks where counter << (r / 4) has 11 zero bits.
        const uint32_t rs = r >> 2, period = rs >= 11 ? 1u : 1u << (11 - rs);
        const uint32_t next = period - (counter % period);
        if (next > n) return;
        counter += next;
        n -= next;
        clock(counter);
    }
}

uint32_t ChipEnv::output() const {
    uint32_t a = att >> shift;
    if (inverted) a = (0x200 - a) & 0x3ff;
    return a;
}

void FmNote::start(const songcore::FmPatch& p, float hz, int velocity, float sampleRate, int brightKnob, int envKnob) {
    transpose = exp2f(static_cast<float>(p.transpose) / 12.0f);
    fixedHz   = p.fixedNote >= 0 ? 440.0f * exp2f((static_cast<float>(p.fixedNote) - 69.0f) / 12.0f) : 0.0f;
    if (fixedHz > 0.0f) hz = fixedHz;
    const float f        = hz * transpose;
    const int   midinote = clampi(static_cast<int>(lrintf(69.0f + 12.0f * log2f(f > 1.0f ? f / 440.0f : 1.0f / 440.0f))), 0, 127);
    const int   alg      = p.algorithm < songcore::FM_ALGORITHMS ? p.algorithm : 0;
    algorithm = alg;
    chip      = p.chip;
    chipSsg   = false;
    const int   first    = FM_OPS - songcore::fm_algorithm_ops(alg);
    // In microsteps; past the DX7's top by as much as it raises, so a full modulator still brightens.
    const int   brightUp = (brightKnob - 0x80) * BRIGHT_STEPS * 32 / 0x80;
    const double speed   = envKnob == 0x80 ? 1.0 : std::exp2(ENV_OCTAVES * (0x80 - envKnob) / 128.0);
    const int   speedQ16 = static_cast<int>(lrint(65536.0 * speed));

    opmLfo.start(p.opmLfo, chip == songcore::FM_CHIP_OPM);
    oplLfo      = OplLfo{};
    oplLfo.deep = p.oplDeep;
    rhythm      = OplRhythm{};
    rhythm.drum = chip == songcore::FM_CHIP_OPL ? p.rhythm : 0;

    for (int k = 0; k < FM_OPS; ++k) {
        const songcore::FmOperator& o = p.op[k];
        live[k]    = k >= first && o.out > 0;
        carrier[k] = live[k] && msfa::FmCore::carrier(alg, k);
        waves[k]   = o.wave < songcore::FM_WAVE_COUNT ? o.wave : 0;
        freq[k]    = o.freq;
        fixed[k]   = o.fixed != 0;
        ampShare[k] = songcore::FM_AMS_SHARE[o.ampModSens & 3];

        if (chip == songcore::FM_CHIP_NONE) {
            int rates[4], levels[4];
            for (int i = 0; i < 4; ++i) {
                rates[i]  = o.rate[i] > 99 ? 99 : o.rate[i];
                levels[i] = o.level[i] > 99 ? 99 : o.level[i];
            }
            int out = o.out + msfa::ScaleLevel(midinote, o.breakPoint, o.leftDepth, o.rightDepth,
                                               o.leftCurve & 3, o.rightCurve & 3);
            // The DX7 stops at its own top; a 4-op patch saved before chips had their own envelope may
            // sit above it.
            out = clampi(out, 0, o.out > 127 ? o.out : 127) << 5;
            out = out + msfa::ScaleVelocity(velocity, o.velocitySens & 7);
            if (live[k] && !carrier[k]) out += brightUp;
            env[k].init(rates, levels, out < 0 ? 0 : out, msfa::ScaleRate(midinote, o.rateScaling & 7), speedQ16);
        } else {
            start_chip_operator(k, p, f, midinote, velocity, brightUp);
        }

        ops[k].phase   = 0;
        ops[k].freq    = 0;
        ops[k].gain[0] = ops[k].gain[1] = 0;
        // The chip's state at power-on, every note, so a render repeats.
        ops[k].gains        = nullptr;
        ops[k].phase_resets = 0;
        ops[k].noise        = 1;
        ops[k].noise_count  = 0;
        ops[k].noise_out    = 0;
        ops[k].noise_period = static_cast<uint16_t>(clampi(static_cast<int>(lrint(
                                  OPM_NOISE_STEPS_HZ / exp2(static_cast<double>(o.freq) / Q24))), 1, 32));
    }

    chipCounter   = 0;
    chipTicks     = 0.0;
    chipPerSample = chip_sample_hz(chip) / static_cast<double>(sampleRate) * speed;

    int rates[4], levels[4];
    for (int i = 0; i < 4; ++i) {
        rates[i]  = p.pitchRate[i] > 99 ? 99 : p.pitchRate[i];
        levels[i] = p.pitchLevel[i] > 99 ? 99 : p.pitchLevel[i];
    }
    pitchEnv.set(rates, levels, sampleRate, speed);

    const char lfoParams[6] = {static_cast<char>(p.lfoSpeed > 99 ? 99 : p.lfoSpeed),
                               static_cast<char>(p.lfoDelay > 99 ? 99 : p.lfoDelay), 0, 0,
                               static_cast<char>(p.lfoSync), static_cast<char>(p.lfoWave > 5 ? 0 : p.lfoWave)};
    lfo.reset(lfoParams, sampleRate);
    lfo.keydown();

    fbShift       = p.feedback != 0 ? 8 - (p.feedback > 7 ? 7 : p.feedback) : 16;
    fbShift2      = p.feedback2 != 0 ? 8 - (p.feedback2 > 7 ? 7 : p.feedback2) : 16;
    fbBuf[0]      = fbBuf[1] = fbBuf[2] = fbBuf[3] = 0;
    pitchModDepth = ((p.lfoPmd > 99 ? 99 : p.lfoPmd) * 165) >> 6;
    pitchModSens  = msfa::pitchmodsenstab[p.lfoPms & 7];
    ampModDb      = songcore::FM_AMD_DB[p.lfoAmd > 99 ? 99 : p.lfoAmd];
    // One carrier at full level reaches half of full scale, as one of ANALOG's oscillators does.
    outGain = (1.0f / 67108864.0f) * powf(10.0f, -0.75f * static_cast<float>(p.outAtten) / 20.0f);
    left    = 0;
}

// A chip operator: its envelope from the registers, and its level in attenuation steps (8 to a 0.75 dB
// TL step; a chip operator's TL 0 is out 134). Velocity and BRIGHT as the DX7's, a microstep being 1/4 step.
void FmNote::start_chip_operator(int k, const songcore::FmPatch& p, float f, int midinote, int velocity, int brightUp) {
    const songcore::FmOperator& o = p.op[k];
    const bool    opl = p.chip == songcore::FM_CHIP_OPL;
    const ChipKey key = chip_key(p.chip, f);
    const int     ksr = opl ? key.keycode >> (2 * ((o.ks & 1) ^ 1)) : key.keycode >> ((o.ks & 3) ^ 3);
    ChipEnv& e = chipEnv[k];
    e = ChipEnv{};
    if (opl) {
        e.rate[ChipEnv::ATTACK]  = effective_rate(o.ar * 4, ksr);
        e.rate[ChipEnv::DECAY]   = effective_rate(o.d1r * 4, ksr);
        e.rate[ChipEnv::SUSTAIN] = o.d2r ? effective_rate(o.d2r * 4, ksr) : 0;
        e.rate[ChipEnv::RELEASE] = effective_rate(o.rr * 4, ksr);
    } else {
        e.rate[ChipEnv::ATTACK]  = effective_rate(o.ar * 2, ksr);
        e.rate[ChipEnv::DECAY]   = effective_rate(o.d1r * 2, ksr);
        e.rate[ChipEnv::SUSTAIN] = effective_rate(o.d2r * 2, ksr);
        e.rate[ChipEnv::RELEASE] = effective_rate(o.rr * 4 + 2, ksr);
    }
    const int sl = o.sl & 15;
    e.sustain = static_cast<uint16_t>((sl == 15 ? 31 : sl) << 5);
    e.ssg     = p.chip == songcore::FM_CHIP_OPN ? (o.ssg & 15) : 0;
    chipSsg   = chipSsg || (live[k] && (e.ssg & 8));
    e.shift   = o.egShift & 3;
    // The OPL's KSL is its own table; the others' level scaling is the DX7's (a DX21's LS).
    const int outEff = o.out + (opl ? 0 : msfa::ScaleLevel(midinote, o.breakPoint, o.leftDepth, o.rightDepth,
                                                            o.leftCurve & 3, o.rightCurve & 3));
    int level = std::max(0, 134 - outEff) * 8;
    // The KSL register's 1 is 3 dB an octave, 2 is 1.5 dB, 3 is 6 dB.
    if (opl && o.ksl) level += opl_ksl(key.block, key.fnum) << (((o.ksl >> 1) & 1) | ((o.ksl & 1) << 1));
    level -= msfa::ScaleVelocity(velocity, o.velocitySens & 7) / 4;
    if (live[k] && !carrier[k]) level -= brightUp / 4;
    chipLevel[k] = level;
    e.key_on();
    vib[k]      = opl && o.vib;
    oplLfo.fnum = key.fnum;
    static const double OPL_MULT[16] = {0.5, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 10, 12, 12, 15, 15};
    mulRatio[k] = opl ? OPL_MULT[o.mul & 15] : (o.mul == 0 ? 0.5 : o.mul);
    chanLog[k]  = static_cast<double>(o.freq) / Q24 - std::log2(mulRatio[k]);
    // DT1: a few phase steps a chip sample, by the key, before MUL.
    dtHz[k] = 0.0f;
    if (!opl && o.dt1 != 0 && !o.fixed)
        dtHz[k] = static_cast<float>(detune_steps(key.keycode, o.dt1) * chip_sample_hz(p.chip) / 1048576.0 *
                                     (o.mul == 0 ? 0.5 : o.mul));
}

void FmNote::key_up() {
    for (msfa::Env& e : env) e.keydown(false);
    for (ChipEnv& e : chipEnv) e.key_off();
    pitchEnv.keydown(false);
}

bool FmNote::finished() const {
    for (int k = 0; k < FM_OPS; ++k) {
        if (!carrier[k]) continue;
        const bool settled = chip != songcore::FM_CHIP_NONE ? chipEnv[k].quiet() : env[k].settled();
        if (!settled || ops[k].gain[1] >= LEVEL_THRESH) return false;
    }
    return true;
}

void OpmLfo::start(const uint8_t (&r)[5], bool chipIsOpm) {
    *this = OpmLfo{};
    on    = chipIsOpm && r[4] != 0 && (r[1] | r[2]);
    for (int i = 0; i < 5; ++i) regs[i] = r[i];
}

int OpmLfo::step(double chipSamples, int32_t& pitchMod) {
    owed += chipSamples;
    const int steps = static_cast<int>(owed);
    owed -= steps;
    const uint32_t rate = regs[0];
    counter += static_cast<uint32_t>(steps) * ((0x10u | (rate & 15)) << (rate >> 4));
    if ((regs[3] & 3) == 3)
        for (int n = 0; n < 2 * steps; ++n) {
            noise <<= 1;
            noise |= ((noise >> 17) ^ (noise >> 14) ^ 1) & 1;
        }
    int am = 0, pm = 0;
    opm_lfo_wave(regs[3], static_cast<int>((counter >> 22) & 0xff), static_cast<int>((noise >> 17) & 0xff), am, pm);
    const int ams = (regs[4] >> 4) & 3, pms = regs[4] & 7;
    const int amRaw = (am * regs[1]) >> 7, pmRaw = (pm * static_cast<int>(regs[2])) >> 7;
    // PM in 1/64 semitones by PMS.
    const int delta = pms == 0 ? 0 : pms < 6 ? pmRaw >> (6 - pms) : pmRaw * (1 << (pms - 5));
    pitchMod += static_cast<int32_t>(static_cast<int64_t>(delta) * (1 << 24) / 768);
    return ams ? amRaw << (ams - 1) : 0;
}

int OplLfo::step(double chipSamples, double& vibLog) {
    owed += chipSamples;
    const uint32_t steps = static_cast<uint32_t>(owed);
    owed -= steps;
    amCounter = (amCounter + steps) % (210 * 64);
    pmCounter = (pmCounter + steps) & 8191;
    const uint32_t tri = amCounter < 105 * 64 ? amCounter : 210 * 64 + 63 - amCounter;
    // The vibrato: a step of the frequency number by its top bits, in quarter steps.
    static const int PM_SCALE[8] = {8, 4, 0, -4, -8, -4, 0, 4};
    const int pm    = PM_SCALE[(pmCounter >> 10) & 7] >> ((deep >> 1 & 1) ^ 1);
    const int delta = (pm * ((fnum >> 7) & 7)) >> 1;
    if (delta != 0 && fnum > 0) vibLog = std::log2(1.0 + delta / (4.0 * fnum));
    return static_cast<int>(tri >> (9 - 2 * (deep & 1)));
}

// A chip operator's gain now: its envelope, level and tremolo summed in attenuation steps, on the same
// top as the DX7 path's (TL 0 = 1.875 octaves over MSFA's unit). The noise turns the attenuation
// straight into amplitude, as the chip does; its full noise is a quarter of its full sine.
int32_t FmNote::chip_gain(int k, float tremoloDb, int amAtt) const {
    int att = static_cast<int>(chipEnv[k].output()) + chipLevel[k];
    if (ampShare[k] > 0.0f) att += amAtt;
    if (tremoloDb > 0.0f && ampShare[k] > 0.0f) att += static_cast<int>(tremoloDb * ampShare[k] * (64.0f / 6.0206f));
    att = std::min(att, 0x3ff);
    if (waves[k] == songcore::FM_NOISE) {
        static const double FULL = 0.25 * msfa::Exp2::lookup(480 << 16);
        return static_cast<int32_t>(std::max(0, 0x3ff - att) / 1023.0 * FULL);
    }
    return msfa::Exp2::lookup(std::max(att, -512) * -(4 << 16) + (480 << 16));
}

// The OPL's rhythm drums that are not plain operators, as the chip makes them: a phase built from bits
// of operator 13's phase (op[4], its channel's note times its MUL), operator 17's (op[5]) and the noise;
// the snare and the cymbal sound op[5]'s envelope and wave, the hi-hat op[4]'s. Stepped at the chip's
// rate, and read between its samples.
void FmNote::render_rhythm(int32_t* out, double noteLog, int32_t pitchMod, float sampleRate) {
    const double chipHz = chip_sample_hz(songcore::FM_CHIP_OPL);
    const double chanHz = chip_grid_hz(songcore::FM_CHIP_OPL, std::exp2(noteLog + static_cast<double>(pitchMod) / Q24));
    const double perHz  = static_cast<double>(Q24) / chipHz;
    const uint32_t step13 = static_cast<uint32_t>(chanHz * mulRatio[4] * perHz);
    const uint32_t step17 = static_cast<uint32_t>(chanHz * mulRatio[5] * perHz);
    const int    sounding = rhythm.drum == songcore::FM_RHYTHM_HH ? 4 : 5;
    const int32_t g0 = ops[sounding].gain[0], g1 = ops[sounding].gain[1];
    const double chipPer = chipHz / static_cast<double>(sampleRate);
    auto chip_sample = [&]() {
        rhythm.noise <<= 1;
        rhythm.noise |= ((rhythm.noise >> 23) ^ (rhythm.noise >> 9) ^ (rhythm.noise >> 8) ^ (rhythm.noise >> 1)) & 1;
        const uint32_t p13 = (rhythm.phase[0] >> 14) & 1023, p17 = (rhythm.phase[1] >> 14) & 1023;
        const uint32_t noise = (rhythm.noise >> 23) & 1;
        const uint32_t sel = (((p13 >> 2) ^ (p13 >> 7)) & 1) | ((p13 >> 3) & 1) | (((p17 >> 5) ^ (p17 >> 3)) & 1);
        uint32_t phase;
        if (rhythm.drum == songcore::FM_RHYTHM_HH)      phase = (sel << 9) | (0xd0u >> (2 * (noise ^ sel)));
        else if (rhythm.drum == songcore::FM_RHYTHM_SD) phase = (0x100u << ((p13 >> 8) & 1)) ^ (noise << 8);
        else                                       phase = 0x100u | (sel << 9);
        rhythm.phase[0] += step13;
        rhythm.phase[1] += step17;
        rhythm.wave[0] = rhythm.wave[1];
        rhythm.wave[1] = msfa::FmOpKernel::wave_at(waves[sounding], static_cast<int32_t>((phase & 1023) << 14));
    };
    for (int i = 0; i < BLOCK; ++i) {
        for (rhythm.owed += chipPer; rhythm.owed >= 1.0; rhythm.owed -= 1.0) chip_sample();
        const double wave = rhythm.wave[0] + (rhythm.wave[1] - rhythm.wave[0]) * rhythm.owed;
        const int64_t gain = g0 + (static_cast<int64_t>(g1 - g0) * (i + 1)) / BLOCK;
        out[i] = static_cast<int32_t>((static_cast<int64_t>(wave) * gain) >> 24);
    }
}

// The chip's envelopes over this block's chip samples — sample by sample when an SSG-EG shape may turn
// inside it, an SSG-EG operator's gain kept for every sample and its phase restarts marked in `resets`.
void FmNote::run_chip_envelopes(float tremoloDb, int amAtt, uint64_t (&resets)[FM_OPS]) {
    const uint32_t div  = static_cast<uint32_t>(chip_env_divider(chip));
    const uint32_t from = chipCounter / div;
    if (chipSsg) {
        // SSG-EG operators sample by sample, their gain worked out again only where it moved.
        uint32_t seen[FM_OPS];
        int32_t  gain[FM_OPS] = {};
        for (int k = 0; k < FM_OPS; ++k) seen[k] = ~0u;
        for (int i = 0; i < BLOCK; ++i) {
            chipTicks += chipPerSample;
            for (int n = static_cast<int>(chipTicks); n > 0; --n) {
                ++chipCounter;
                for (int k = 0; k < FM_OPS; ++k) {
                    if (!live[k] || !(chipEnv[k].ssg & 8)) continue;
                    if (chipEnv[k].ssg_state()) resets[k] |= 1ull << i;
                    if (chipCounter % div == 0) chipEnv[k].clock(chipCounter / div);
                }
            }
            chipTicks -= std::floor(chipTicks);
            for (int k = 0; k < FM_OPS; ++k) {
                if (!live[k] || !(chipEnv[k].ssg & 8)) continue;
                const uint32_t now = chipEnv[k].output();
                if (now != seen[k]) {
                    seen[k] = now;
                    gain[k] = chip_gain(k, tremoloDb, amAtt);
                }
                chipGains[k][i] = gain[k];
            }
        }
    } else {
        chipTicks += chipPerSample * BLOCK;
        const uint32_t samples = static_cast<uint32_t>(chipTicks);
        chipTicks -= samples;
        chipCounter += samples;
    }
    // The others take the block's envelope ticks at once, each stepping only where its rate does.
    const uint32_t to = chipCounter / div;
    for (int k = 0; k < FM_OPS; ++k)
        if (live[k] && !(chipEnv[k].ssg & 8)) chipEnv[k].run(from, to - from);
}

void FmNote::dx7_operator(int k, double noteLog, int32_t pitchMod, float tremoloDb, double perHz) {
    msfa::FmOpParams& op = ops[k];
    int32_t level = env[k].getsample();
    if (!live[k]) {
        op.gain[1] = 0;
        return;
    }
    if (tremoloDb > 0.0f && ampShare[k] > 0.0f)
        level -= static_cast<int32_t>(tremoloDb * ampShare[k] * (Q24 / 6.0206f));
    int32_t x = level - (14 << 24);
    if (x < -(24 << 24)) x = -(24 << 24);   // the lookup's shift stays inside 32 bits
    op.gain[1] = msfa::Exp2::lookup(x);

    const double pitch = (fixed[k] ? 0.0 : noteLog) + static_cast<double>(freq[k] + pitchMod) / Q24;
    double inc = std::exp2(pitch) * perHz;
    if (inc > 8388607.0) inc = 8388607.0;   // half a cycle a sample
    op.freq = static_cast<int32_t>(inc);
}

void FmNote::chip_operator(int k, double noteLog, int32_t pitchMod, double vibLog, float tremoloDb, int amAtt,
                           double perHz, uint64_t resets) {
    msfa::FmOpParams& op = ops[k];
    if (waves[k] == songcore::FM_NOISE) {
        // The shift register runs at the chip's own rate; `freq` (the rate it is read at) became
        // `noise_period` at the start. No note, no pitch envelope, no vibrato moves it.
        op.gain[1] = chip_gain(k, tremoloDb, amAtt);
        op.freq    = static_cast<int32_t>(OPM_NOISE_STEPS_HZ * perHz);
        return;
    }
    if (chipEnv[k].ssg & 8) {
        // The ramp's ends stand for the block, so a silent stretch still reads as silent.
        int32_t peak = 0;
        for (int i = 0; i < BLOCK; ++i) peak = std::max(peak, chipGains[k][i]);
        op.gain[0] = op.gain[1] = peak;
        op.gains        = chipGains[k];
        op.phase_resets = resets;
    } else {
        op.gain[1] = chip_gain(k, tremoloDb, amAtt);
    }
    double hzOp;
    if (fixed[k]) {
        hzOp = std::exp2(static_cast<double>(freq[k] + pitchMod) / Q24);
    } else {
        const double chan = noteLog + chanLog[k] + static_cast<double>(pitchMod) / Q24 + (vib[k] ? vibLog : 0.0);
        hzOp = chip_grid_hz(chip, std::exp2(chan)) * mulRatio[k];
    }
    double inc = (hzOp + dtHz[k]) * perHz;
    if (inc > 8388607.0) inc = 8388607.0;   // half a cycle a sample
    op.freq = static_cast<int32_t>(inc);
}

// The chip's output stage, in its own integers (a full operator is 8192): the OPN2 keeps 9 bits of each
// channel and clips there; the OPM's DAC keeps 10 bits of mantissa.
void FmNote::chip_output_stage(const int32_t* buf) {
    static const double UNIT = msfa::Exp2::lookup(480 << 16) / 8192.0;
    for (int i = 0; i < BLOCK; ++i) {
        // ⚠️ Toward zero, as an operator's output is: a fading tail ends in 0, not in −1 step.
        int32_t v = static_cast<int32_t>(buf[i] / UNIT);
        if (chip == songcore::FM_CHIP_OPN) {
            v = std::clamp(v >> 5, -257, 256) * 32;
        } else {
            v = std::clamp(v, -32768, 32767);
            // As many low bits drop as the value has leading bits past bit 14 above 1.
            const uint32_t scan = static_cast<uint32_t>(v ^ (v >> 31));
            int top = 0;
            while (top < 15 && (scan >> (14 - top)) == 0) ++top;
            const int dropped = std::max(7 - top, 1) - 1;
            v &= ~((1 << dropped) - 1);
        }
        block[i] = static_cast<float>(v * UNIT) * outGain;
    }
}

void FmNote::compute_block(float hz, float sampleRate) {
    const int32_t lfoVal   = lfo.getsample();
    const int32_t lfoDelay = lfo.getdelay();
    int32_t pitchMod = pitchEnv.getsample();
    const uint32_t pmd     = static_cast<uint32_t>(pitchModDepth) * static_cast<uint32_t>(lfoDelay);   // Q32
    const int32_t  sensLfo = pitchModSens * (lfoVal - (1 << 23));
    pitchMod += static_cast<int32_t>((static_cast<int64_t>(pmd) * static_cast<int64_t>(sensLfo)) >> 39);
    const float tremoloDb = ampModDb * (static_cast<float>(lfoVal) / Q24) * (static_cast<float>(lfoDelay) / Q24);

    const float  f     = hz * transpose;
    const double noteLog = std::log2(f > 1.0f ? static_cast<double>(f) : 1.0);
    const double perHz = static_cast<double>(Q24) / static_cast<double>(sampleRate);

    // A chip's own LFOs, at its own rate (ENV leaves them): AM in attenuation steps on the operators
    // with AM on, PM into the pitch (the OPL's on the operators with VIB).
    int    amAtt  = 0;
    double vibLog = 0.0;
    if (opmLfo.on)
        amAtt = opmLfo.step(chip_sample_hz(songcore::FM_CHIP_OPM) / static_cast<double>(sampleRate) * BLOCK, pitchMod);
    if (chip == songcore::FM_CHIP_OPL)
        amAtt = oplLfo.step(chip_sample_hz(chip) / static_cast<double>(sampleRate) * BLOCK, vibLog);
    uint64_t resets[FM_OPS] = {};
    if (chip != songcore::FM_CHIP_NONE) run_chip_envelopes(tremoloDb, amAtt, resets);

    for (int k = 0; k < FM_OPS; ++k) {
        ops[k].gain[0] = ops[k].gain[1];
        if (chip == songcore::FM_CHIP_NONE)
            dx7_operator(k, noteLog, pitchMod, tremoloDb, perHz);
        else if (!live[k])
            ops[k].gain[1] = 0;
        else
            chip_operator(k, noteLog, pitchMod, vibLog, tremoloDb, amAtt, perHz, resets[k]);
    }

    int32_t buf[BLOCK], bus1[BLOCK], bus2[BLOCK];
    std::memset(buf, 0, sizeof(buf));
    if (rhythm.from_phase_bits()) {
        render_rhythm(buf, noteLog, pitchMod, sampleRate);
        for (int k = 0; k < FM_OPS; ++k) ops[k].phase += ops[k].freq << 6;
    } else {
        msfa::FmCore::compute(buf, ops, algorithm, waves, fbBuf, fbShift, fbShift2, bus1, bus2);
    }
    if (chip == songcore::FM_CHIP_OPN || chip == songcore::FM_CHIP_OPM)
        chip_output_stage(buf);
    else
        for (int i = 0; i < BLOCK; ++i) block[i] = static_cast<float>(buf[i]) * outGain;
    left = BLOCK;
}

void FmNote::render(float* out, int frames, float hz, float sampleRate) {
    int i = 0;
    while (i < frames) {
        if (left == 0) compute_block(fixedHz > 0.0f ? fixedHz : hz, sampleRate);
        const int n = left < frames - i ? left : frames - i;
        std::memcpy(out + i, block + (BLOCK - left), sizeof(float) * static_cast<size_t>(n));
        left -= n;
        i += n;
    }
}

}  // namespace synth
