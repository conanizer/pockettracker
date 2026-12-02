#pragma once
// An EQ band's numbers, shared by the engine and the EQ editor's curve, so the picture is the sound.
#include <cmath>
#include <complex>
#include "../cell-curves.h"

// A band's type. ⚠️ Saved in projects as the number: append, never insert.
enum EqBandType : int { EQ_OFF, EQ_LOW_SHELF, EQ_LOW_CUT, EQ_BELL, EQ_HIGH_SHELF, EQ_HIGH_CUT };

inline bool eqIsCut(int type) { return type == EQ_LOW_CUT || type == EQ_HIGH_CUT; }

// Authored bytes → Hz, dB, Q. ⚠️ A table morph interpolates the bytes, so this is the one mapping.
inline float eqFreqHzFromHex(int hex) { return cutoff_hz(hex); }
inline float eqGainDbFromHex(int hex) { return hex / 10.0f - 12.0f; }   // 0..240 = −12.0..+12.0 dB
// The bell: 0.1–10. The cuts and shelves: 80 is the smooth curve (Q 0.707); below it the slope gets
// gentler, above it a bump grows at FREQ (cuts to Q 10, shelves to Q 4).
inline float eqQFromHex(int type, int hex) {
    if (type != EQ_LOW_SHELF && type != EQ_HIGH_SHELF && !eqIsCut(type))
        return 0.1f * powf(100.0f, hex / 255.0f);
    const float smooth = 0.70710678f;
    const float lo = eqIsCut(type) ? 0.5f : 0.35f, hi = eqIsCut(type) ? 10.0f : 4.0f;
    return hex <= 0x80 ? lo * powf(smooth / lo, hex / 128.0f)
                       : smooth * powf(hi / smooth, (hex - 0x80) / 127.0f);
}

// A shelf or bell band's biquad: y = b0·x + b1·x₁ + b2·x₂ − a1·y₁ − a2·y₂.
struct EqBiquadCoeffs {
    float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
};

// GAIN 0 is flat at any Q, and a cut is the mirror of the boost of the same size. A shelf's
// half-way point sits on FREQ whatever its gain.
inline EqBiquadCoeffs eqBiquadCoeffs(int type, float sr, float freqHz, float gainDb, float q) {
    const double w0 = 6.283185307179586 * std::fmin(freqHz, sr * 0.49f) / sr;
    double b0, b1, b2, a0, a1, a2;
    if (type == EQ_LOW_SHELF || type == EQ_HIGH_SHELF) {
        const double A = std::pow(10.0, gainDb / 40.0), c = std::cos(w0);
        const double s = 2.0 * std::sqrt(A) * std::sin(w0) / (2.0 * q);
        const double sg = (type == EQ_LOW_SHELF) ? 1.0 : -1.0;   // the high shelf mirrors cos
        b0 = A * ((A + 1) - sg * (A - 1) * c + s);
        b1 = sg * 2 * A * ((A - 1) - sg * (A + 1) * c);
        b2 = A * ((A + 1) - sg * (A - 1) * c - s);
        a0 = (A + 1) + sg * (A - 1) * c + s;
        a1 = -sg * 2 * ((A - 1) + sg * (A + 1) * c);
        a2 = (A + 1) + sg * (A - 1) * c - s;
    } else {
        // The boost's width is set by Q; a cut divides by the boost it mirrors.
        const double V = std::pow(10.0, std::fabs(gainDb) / 20.0), k = std::tan(w0 * 0.5), kk = k * k;
        const double wide = V * k / q, narrow = k / q;
        const double nk = gainDb >= 0 ? wide : narrow, dk = gainDb >= 0 ? narrow : wide;
        b0 = 1 + nk + kk; b1 = 2 * (kk - 1); b2 = 1 - nk + kk;
        a0 = 1 + dk + kk; a1 = 2 * (kk - 1); a2 = 1 - dk + kk;
    }
    EqBiquadCoeffs r;
    r.b0 = static_cast<float>(b0 / a0); r.b1 = static_cast<float>(b1 / a0); r.b2 = static_cast<float>(b2 / a0);
    r.a1 = static_cast<float>(a1 / a0); r.a2 = static_cast<float>(a2 / a0);
    return r;
}

// A shelf or bell band's gain at `atHz`, in dB, from the coefficients the engine runs.
inline double eqBiquadGainDb(int type, float freqHz, float gainDb, float q, float sr, float atHz) {
    const EqBiquadCoeffs p = eqBiquadCoeffs(type, sr, freqHz, gainDb, q);
    const std::complex<double> zi = std::polar(1.0, -6.283185307179586 * atHz / sr);
    const std::complex<double> num = (static_cast<double>(p.b2) * zi + static_cast<double>(p.b1)) * zi + static_cast<double>(p.b0);
    const std::complex<double> den = (static_cast<double>(p.a2) * zi + static_cast<double>(p.a1)) * zi + 1.0;
    return 10.0 * std::log10(std::norm(num) / (std::norm(den) + 1e-30) + 1e-30);
}

// A LOWCUT or HICUT band: a two-pole state-variable filter solved without a unit delay in its loop,
// so the cutoff lands where it is set all the way up to 20 kHz, at any Q.
struct EqCutFilter {
    float k = 2.0f, a1 = 0.0f, a2 = 0.0f, a3 = 0.0f;
    float ic1 = 0.0f, ic2 = 0.0f;   // the two integrators' state

    // tan(π·fc/sr) runs to infinity at Nyquist, so fc stays just under it.
    static float warp(float sr, float freqHz) { return tanf(3.14159265f * fminf(freqHz, sr * 0.49f) / sr); }

    void set(float sr, float freqHz, float q) {
        const float g = warp(sr, freqHz);
        k  = 1.0f / q;
        a1 = 1.0f / (1.0f + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
    }
    void clear() { ic1 = ic2 = 0.0f; }

    inline float process(float in, bool high) {
        const float v3 = in - ic2;
        const float v1 = a1 * ic1 + a2 * v3;   // band
        const float v2 = ic2 + a2 * ic1 + a3 * v3;   // low
        ic1 = 2.0f * v1 - ic1;
        ic2 = 2.0f * v2 - ic2;
        return high ? in - k * v1 - v2 : v2;
    }
};

// A LOWCUT or HICUT band's gain at `atHz`, in dB. The filter above is the analog two-pole mapped
// onto the sample rate with its cutoff pre-warped, so this is exact for it.
inline double eqCutGainDb(int type, float freqHz, float q, float sr, float atHz) {
    const double w = static_cast<double>(tanf(3.14159265f * fminf(atHz, sr * 0.4999f) / sr)) /
                     EqCutFilter::warp(sr, freqHz);
    const std::complex<double> den(1.0 - w * w, w / q);
    const double num = (type == EQ_HIGH_CUT) ? 1.0 : w * w;
    return 10.0 * std::log10(num * num / std::norm(den) + 1e-30);
}
