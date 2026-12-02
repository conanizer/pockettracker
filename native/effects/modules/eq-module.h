#pragma once
#include <cmath>
#include "eq-band-math.h"
#include "../glide.h"

// The 3-band parametric EQ; band types are `EqBandType`. Frequency 20 Hz–20 kHz, gain ±12 dB (not for the cuts).

// A shelf or bell band's biquad state, one side.
struct EqBiquadState {
    float x1 = 0.0f, x2 = 0.0f, y1 = 0.0f, y2 = 0.0f;

    inline float process(const EqBiquadCoeffs& c, float in) {
        const float y = c.b0 * in + c.b1 * x1 + c.b2 * x2 - c.a1 * y1 - c.a2 * y2;
        x2 = x1; x1 = in;
        y2 = y1; y1 = y;
        return y;
    }
};

// One band's filter: a biquad for shelves and bell, EqCutFilter for the cuts.
struct EqBandFilter {
    float sr = 48000.0f;
    EqBiquadCoeffs coeffs;
    EqBiquadState  bqL, bqR;
    bool bypass   = true;
    bool useHpLp  = false;  // the cuts
    int  hpLpType = 0;      // EQ_LOW_CUT runs the high-pass, EQ_HIGH_CUT the low-pass
    EqCutFilter cutL, cutR;

    void reset(float sampleRate) {
        sr = sampleRate;
        bqL = bqR = EqBiquadState{};
        cutL.clear();
        cutR.clear();
        bypass = true; useHpLp = false; hpLpType = 0;
    }

    // A filter coming back after the other kind ran starts from silence, not from its stale state.
    void set(int type, float freqHz, float gainDb, float q) {
        const bool wasOn = !bypass, wasHpLp = useHpLp;
        bypass  = (type == EQ_OFF);
        if (bypass) return;

        useHpLp  = eqIsCut(type);
        hpLpType = type;
        const bool cold = !wasOn || wasHpLp != useHpLp;

        if (useHpLp) {
            if (cold) { cutL.clear(); cutR.clear(); }
            cutL.set(sr, freqHz, q);
            cutR.set(sr, freqHz, q);
        } else {
            if (cold) bqL = bqR = EqBiquadState{};
            coeffs = eqBiquadCoeffs(type, sr, freqHz, gainDb, q);
        }
    }

    inline float processMono(float in) {
        if (bypass) return in;
        if (useHpLp) return cutL.process(in, hpLpType == EQ_LOW_CUT);
        return bqL.process(coeffs, in);
    }

    inline void processStereo(float& L, float& R) {
        if (bypass) return;
        if (useHpLp) {
            const bool high = (hpLpType == EQ_LOW_CUT);
            L = cutL.process(L, high);
            R = cutR.process(R, high);
            return;
        }
        L = bqL.process(coeffs, L);
        R = bqR.process(coeffs, R);
    }
};

// One band. The glide rule (glide.h) as a crossfade from the old settings' output; the same settings
// sent again change nothing.
struct EqBandModule {
    EqBandFilter now;
    EqBandFilter was;      // the settings fading out
    Ramp  oldShare;        // was's share of the output, 1 to 0
    int   type   = EQ_OFF;
    float freqHz = 0.f, gainDb = 0.f, q = 0.f;

    void reset(float sr) {
        now.reset(sr);
        oldShare = Ramp{};
        type = EQ_OFF;
    }

    // Filtering, or fading out.
    bool on() const { return type != EQ_OFF || oldShare.moving(); }

    void setParams(int t, float hz, float db, float qq, bool sounding) {
        if (t == type && (t == EQ_OFF || (hz == freqHz && db == gainDb && qq == q))) return;
        if (sounding) {
            was = now;
            oldShare.start(1.0f, 0.0f, GLIDE_SAMPLES);
        }
        now.set(t, hz, db, qq);
        type = t; freqHz = hz; gainDb = db; q = qq;
    }

    inline float processMono(float in) {
        float out = now.processMono(in);
        if (oldShare.moving()) {
            const float k = oldShare.next();
            out = was.processMono(in) * k + out * (1.0f - k);
        }
        return out;
    }

    inline void processStereo(float& L, float& R) {
        if (!oldShare.moving()) { now.processStereo(L, R); return; }
        float oL = L, oR = R;
        now.processStereo(L, R);
        was.processStereo(oL, oR);
        const float k = oldShare.next();
        L = oL * k + L * (1.0f - k);
        R = oR * k + R * (1.0f - k);
    }
};

struct EqModule {
    EqBandModule bands[3];
    bool fresh = true;   // until sound has passed: a band set lands at once

    void reset(float sr) {
        for (auto& b : bands) b.reset(sr);
        fresh = true;
    }

    // Some band on or fading: off, a sample through costs nothing.
    bool active() const { return bands[0].on() || bands[1].on() || bands[2].on(); }

    void setBand(int i, int type, float freqHz, float gainDb, float q) {
        bands[i].setParams(type, freqHz, gainDb, q, !fresh);
    }

    inline float processMono(float in) {
        fresh = false;
        if (!active()) return in;
        in = bands[0].processMono(in);
        in = bands[1].processMono(in);
        return bands[2].processMono(in);
    }

    inline void processStereo(float& L, float& R) {
        fresh = false;
        if (!active()) return;
        bands[0].processStereo(L, R);
        bands[1].processStereo(L, R);
        bands[2].processStereo(L, R);
    }
};
