#pragma once
#include <cmath>
#include <cstdint>
#include <algorithm>
#include "rng.h"
#include "mods/mod-system.h"
#include "effects/instrument-chain.h"
#include "table-lanes.h"
#include "instrument-params.h"
#include "synths/fm.h"
#include "synths/pitch.h"

// START and END are two free 0-255 cells, so an inverted pair is typeable. It means "from START to
// the end of the sample". ⚠️ Derived in ONE place: the window is computed at note-on and again every
// piece, and two repairs that disagree give a note that starts by one and stops by the other.
// The result is never empty, which the loop bounds and the mix loop assume. In frames.
inline void derive_sample_window_frames(double startFrame, double endFrame, int length,
                                        int& outStart, int& outEnd) {
    if (length < 2) { outStart = 0; outEnd = std::max(0, length - 1); return; }
    int s = (int)startFrame;
    int e = (int)endFrame;
    s = std::max(0, std::min(s, length - 2));
    e = std::min(e, length - 1);
    if (e <= s) e = length - 1;
    outStart = s;
    outEnd   = e;
}

// double: the endpoints carry a modulation offset, and float loses whole frames past 2^24.
inline void derive_sample_window(float startNorm, float endNorm, int length,
                                 int& outStart, int& outEnd) {
    derive_sample_window_frames((double)startNorm * (double)length / 255.0,
                                (double)endNorm   * (double)length / 255.0, length, outStart, outEnd);
}

// A slice's window: its markers' frames, moved by START/END mods in 255ths of the sample.
// `sliceEnd` -1 = the END value instead (a TRU slice plays on to it).
inline void derive_slice_window(int sliceStart, int sliceEnd, float startMod, float endMod,
                                float endNorm, int length, int& outStart, int& outEnd) {
    const double unit = (double)length / 255.0;
    const double s = (double)sliceStart + (double)startMod * unit;
    const double e = (sliceEnd >= 0) ? (double)sliceEnd + (double)endMod * unit
                                     : ((double)endNorm + (double)endMod) * unit;
    derive_sample_window_frames(s, e, length, outStart, outEnd);
}

// Where one note is in its sample and how it moves on. ⚠️ A copy, not a view: the mix loop fills
// one with `playheadOf`, runs a piece on it and writes `position` and `loopingBack` back.
struct Playhead {
    enum Motion { FORWARD, BACKWARD, PING_PONG };

    const float* left;
    const float* right;      // null = mono
    double position;
    float  rate;             // frames per output sample, already modulated
    int    start, end;
    int    loopStart, loopEnd;
    Motion motion;
    bool   wraps;            // FORWARD / BACKWARD: the far end jumps to loopStart; false = the note ends there
    bool   loopingBack;      // PING_PONG: on the way down
    bool   oneShot;          // no loop mode: the last frames before the end fade
    bool   reverse;          // the instrument's direction — not always the motion, see playheadOf

    // The read at `idx` + `frac`. At `ds` > 0 the ADDRESS is quantized to 2^ds frames — the
    // sampler's downsample, a different sound from decimating the result.
    static inline float read(const float* data, int idx, float frac, int ds) {
        float a, b;
        if (ds > 0) {
            const int f = 1 << ds;
            a = b = data[(idx / f) * f];
        } else {
            a = data[idx];
            b = data[idx + 1];
        }
        return a + (b - a) * frac;
    }

    // A one-shot's distance to the frame it stops on.
    inline float framesLeft() const {
        return (float)(reverse ? (position - (double)start) : ((double)end - position));
    }

    // One output sample on. False when the note ran out, `position` parked on its last frame.
    inline bool advance() {
        switch (motion) {
            case PING_PONG:
                if (loopingBack) {
                    position -= rate;
                    if (position <= loopStart) {
                        loopingBack = false;
                        position = (double)loopStart;
                    }
                } else {
                    position += rate;
                    if (position >= loopEnd) {
                        loopingBack = true;
                        position = (double)loopEnd;
                    }
                }
                return true;
            case BACKWARD:
                position -= rate;
                if (position <= start) {
                    if (!wraps) {
                        position = (double)start;
                        return false;
                    }
                    position = (double)loopStart;
                }
                return true;
            default:
                position += rate;
                if (position >= (wraps ? loopEnd : end)) {
                    if (!wraps) {
                        position = (double)(end - 1);
                        return false;
                    }
                    position = (double)loopStart;
                }
                return true;
        }
    }
};

// A strummed chord note's gain for one output sample, counting its wait down: 0 until it starts, then
// up to 1 over DECLICK_SAMPLES.
inline float strumGain(int& wait) {
    if (wait <= -DECLICK_SAMPLES) return 1.0f;
    const int w = wait--;
    return w > 0 ? 0.0f : (float)(-w) / (float)DECLICK_SAMPLES;
}

// One output sample's anti-click gain: the fade-in every note starts with (advanced here) and a
// one-shot's fade into its last frames.
inline float antiClickGain(Ramp& fadeIn, const Playhead& ph) {
    float fade = fadeIn.next();
    if (ph.oneShot) {
        const float remaining = ph.framesLeft();
        if (remaining >= 0.0f && remaining < (float)DECLICK_SAMPLES)
            fade *= remaining / (float)DECLICK_SAMPLES;
    }
    return fade;
}

struct Voice : public IAudioVoice {
    bool isActive = false;
    // A synth note: its sound is made instead of read from a sample, and it sounds until its envelopes,
    // an OFF, a KIL or the next note end it, as a looping sample does.
    bool isSynth = false;
    int8_t synthType = 0;               // the ProgramType of a synth note
    synth::FmVoice fm;
    bool synthDone = false;             // the synth's own envelopes have ended the note
    Ramp fadeIn;                       // 0 to 1 over DECLICK_SAMPLES from the note's start
    float* sampleData = nullptr;
    float* sampleDataRight = nullptr;  // null = mono
    int sampleLength = 0;
    // double: float spacing reaches 1.0 at 2^24 frames (~6 min), where interpolation collapses.
    double position = 0;
    int trackId = -1;
    int instrId = -1;                  // = sampleId; names the instrument for its spectrum
    uint32_t sampleGen = 0;            // AudioEngine::sampleGen[instrId] when triggered; the mix ends a stale one
    float playbackRate = 1.0f;
    float basePlaybackRate = 1.0f;     // without table transpose
    float volume = 1.0f;
    // The channel gains, and what they were when the piece began: the mix ramps between the two.
    float panLeft = 0.707f, panRight = 0.707f;
    float prevPanLeft = 0.707f, prevPanRight = 0.707f;

    // The window and the loop, in frames.
    int actualStart = 0, actualEnd = 0;
    int actualLoopStart = 0, actualLoopEnd = 0;
    int loopEndNorm = 255;             // the instrument's 0-255 value; actualLoopEnd is re-derived per piece
    // The exact-frame window this note was triggered with, or -1/-1. ⚠️ Carried, because the mix
    // loop re-derives actualStart/End from the 0-255 pair, which cannot express it.
    int windowStartFrame = -1, windowEndFrame = -1;
    // A slice's markers in frames (-1 = not a slice; end -1 = the END value). The mix loop derives
    // the window from these, not from the 0-255 override, which can start a slice early.
    int sliceStartFrame = -1, sliceEndFrame = -1;
    // ⚠️ LPO's position is a running COUNT of sixteenths of the loop's own length; the bounds above
    // are frames. The frame offset is derived from the count every piece, so sixteen steps of `01`
    // land where one step of `10` does. Clamped: the window stops at the sample's ends.
    int loopSlideSixteenths = 0;
    int loopSlideFrames = 0;           // the offset last applied: the playhead moves by the difference
    // The frequency a `playbackRate` of 1.0 sounds at. ⚠️ Read only by oscillator mode, and a
    // required argument of trigger() because forgetting it is silent in every other mode.
    float baseFrequency = 0.0f;
    bool reverse = false;
    int loopMode = 0;                  // 0=off, 1=forward, 2=ping-pong, 3=oscillator (instrument-params.h)
    bool loopingBack = false;          // ping-pong: on the way down
    // An ADSR release began on a looping voice: the loop is abandoned and the tail plays out.
    bool loopReleasing = false;

    // A chord (CHD): its other notes as more playheads in this one voice, summed before the one chain.
    // The voice's own playhead plays the LOWEST note, so a one-shot's higher notes run out first and
    // the voice ends with the last of them. ⚠️ Whatever moves `position` moves these too
    // (`chordFollow`).
    static constexpr int CHORD_EXTRA = 3;
    int    chordExtra = 0;                    // 0 = a single note
    int    chordLow   = 0;                    // the lowest note, semitones from the note: already in the rate
    float  chordRatio[CHORD_EXTRA] = {};      // each one's rate against the voice's own, >= 1
    // LEG onto another chord: each note's own slide, in semitones off its ratio, running out to 0.
    // Read through chordRatioNow().
    float  chordGlide[CHORD_EXTRA]     = {};
    float  chordGlideRate[CHORD_EXTRA] = {};  // semitones a frame
    // AUS/AUF over CHD: the lowest note's own bend, semitones on the rate, gliding to `chordBendTo`.
    // A LEG folds it into the new note.
    float  chordBend = 0.0f, chordBendTo = 0.0f, chordBendRate = 0.0f;
    double chordPos[CHORD_EXTRA]   = {};
    bool   chordBack[CHORD_EXTRA]  = {};      // ping-pong: on the way down
    bool   chordDone[CHORD_EXTRA]  = {};      // a one-shot's note that ran out
    // A strum: frames until each playhead starts, the voice's own first (`strumGain`).
    int    chordWait[1 + CHORD_EXTRA] = {};
    // The sum goes into the chain at 1/n, so drive and filter are hit no harder than by one note,
    // and comes out at √n: a chord is as loud as one note in power, not n times.
    float  chordIn = 1.0f, chordOut = 1.0f;

    InstrumentChain chain;

    int tableId = -1;                  // -1 = no table
    // One cursor and one rate PER FX COLUMN — see table-lanes.h.
    TableLane lanes[TABLE_LANES];
    float tableTranspose = 0.0f;       // semitones
    float tableVolume = 1.0f;
    // Picked up passing through INS rows; every table pitch / volume write adds / multiplies it.
    float carrySemitones = 0.0f;
    float carryVolume    = 1.0f;
    // A table PAN glides to its value over PAN_GLIDE_SAMPLES…
    Ramp  panGlide;
    // …and a table VOL blends from the gain the last sample used: `volGlide` is that gain's share.
    float volRouteLast = 0.0f;
    float volGlideFrom = 0.0f;
    Ramp  volGlide;
    // A note on its way out keeps the track fader it had when a VTR on the next note changed it.
    bool  faderHeld      = false;
    float faderHeldStart = 1.0f, faderHeldEnd = 1.0f;
    // The sampler's downsample is a quantized read, not a chain module: a change on a sounding note
    // blends the old read into the new one (glide.h).
    int   dsLast = 0;
    int   dsPrev = 0;
    Ramp  dsFade;                      // the old read's share, 1 to 0

    // The note, for the note monitor: octave 0-9 (-1 = none) and pitch 0-11, C = 0.
    int noteOctave = -1, notePitch = 0;
    // The note TICFC / TICFE place a cursor from — the voice's, so every lane reads the same one.
    int triggerOctave = 4, triggerPitch = 0;

    // PSL / PBN: semitones off the base pitch, sliding toward the target at a rate per sample.
    float pitchOffset = 0.0f;
    float pitchSlideTarget = 0.0f;
    float pitchSlideRate = 0.0f;
    bool pitchSliding = false;

    // PVB / PVX: phase 0 to 2π, speed in Hz, depth in semitones.
    float vibratoPhase = 0.0f;
    float vibratoSpeed = 0.0f;
    float vibratoDepth = 0.0f;
    bool vibratoActive = false;

    // Mod sources fixed at note-on.
    float noteVelocity = 0.0f;  // 0.0–1.0 (note volume proxies velocity)
    float noteKeytrack = 0.0f;  // (midiNote − 60) / 12.0, bipolar
    float noteRandom   = 0.0f;  // random 0.0–1.0

    // Fade-out instead of a hard cut: DECLICK_SAMPLES for a steal, KILL_FADE_SAMPLES for a kill.
    Ramp fadeOut;
    bool isFadingOut = false;

    // The frame of the block a note dispatched mid-block starts at. The mix loop skips to it, then
    // zeroes it.
    int startDelayFrames = 0;
    // The fade's twin: a KIL, note-off or steal dispatched at frame f starts fading at f. The
    // engine zeroes it after every block.
    int fadeStartFrame = 0;

    // A looping sample or a synth: nothing ends it but its envelopes, an OFF or a KIL.
    bool sustains() const { return loopMode != 0 || isSynth; }
    int macroModel = -1;   // the model a MACRO note plays
    // A MACRO note's DC blocker: its last input and output sample.
    float macroDcIn = 0.0f, macroDcOut = 0.0f;

    // Still holding its note — not fading, not released: what a LEG note can take over.
    bool holdsNote() const {
        if (!isActive || isFadingOut || loopReleasing) return false;
        for (const VoiceModSlot& m : voiceMods)
            if (m.dest == ModDest::VOLUME && env_releasing(m)) return false;
        return true;
    }

    // Constant-power pan gains: 0 = left, 0.5 = centre, 1 = right.
    void setPanGains(float pan) {
        const float angle = pan * (float)M_PI * 0.5f;
        panLeft  = cosf(angle);
        panRight = sinf(angle);
    }

    // The frame a note starts on. Reverse starts at end - 1: the read needs idx + 1.
    double firstFrame() const {
        return (double)(reverse && actualEnd > actualStart ? actualEnd - 1 : actualStart);
    }

    void trigger(float* sample, float* sampleRight, int length, int track, float rate, float baseFreq,
                 float instrVol, float phraseVol, float pan,
                 const InstrumentParams& instrParams, float sampleRate, int startPointOverride = -1,
                 int endPointOverride = -1,
                 int sliceStart = -1, int sliceEnd = -1,
                 int tblId = -1,
                 const int (&tblTicRates)[TABLE_LANES] = TABLE_TICS_DEFAULT,
                 int octave = 4, int pitch = 0,
                 const int (&startRows)[TABLE_LANES] = TABLE_ROWS_TOP) {
        sampleData = sample;
        sampleDataRight = sampleRight;
        sampleLength = length;
        macroModel = -1;
        macroDcIn = macroDcOut = 0.0f;
        trackId = track;
        playbackRate = rate;
        basePlaybackRate = rate;
        // Neutral: instrVol (the velocity) is PARAM_VOL's base, phraseVol (the instrument's VOL) the
        // source of PARAM_INSTR_VOL.
        volume = 1.0f;

        setPan(pan);
        volGlide = Ramp{};
        dsFade = Ramp{};

        // An override is an Offset effect or a slice start.
        int effectiveStartPoint = (startPointOverride >= 0) ? startPointOverride : instrParams.startPoint;
        int effectiveEndPoint   = (endPointOverride   >= 0) ? endPointOverride   : instrParams.endPoint;
        sliceStartFrame = sliceStart;
        sliceEndFrame   = (sliceStart >= 0) ? sliceEnd : -1;
        if (sliceStartFrame >= 0)
            derive_slice_window(sliceStartFrame, sliceEndFrame, 0.0f, 0.0f,
                                (float)effectiveEndPoint, length, actualStart, actualEnd);
        else
            derive_sample_window((float)effectiveStartPoint, (float)effectiveEndPoint, length,
                                 actualStart, actualEnd);
        // The exact-frame window replaces the pair when armed — unless this NOTE carries an override.
        const bool frameWindow = (startPointOverride < 0 && endPointOverride < 0 &&
                                  length >= 2 &&
                                  instrParams.startFrame >= 0 &&
                                  instrParams.endFrame > instrParams.startFrame);
        if (frameWindow) {
            actualStart = std::max(0, std::min(instrParams.startFrame, length - 2));
            actualEnd   = std::max(actualStart + 1, std::min(instrParams.endFrame, length - 1));
        }
        actualLoopStart = (int)(((int64_t)instrParams.loopStart * length) / 255);
        actualLoopEnd   = (int)(((int64_t)instrParams.loopEnd   * length) / 255);

        windowStartFrame = frameWindow ? actualStart : -1;
        windowEndFrame   = frameWindow ? actualEnd   : -1;

        // loopStart ∈ [start, end-1], loopEnd ∈ [loopStart+1, end]: never an empty loop.
        actualLoopStart = std::max(actualStart, std::min(actualLoopStart, actualEnd - 1));
        actualLoopEnd   = std::max(actualLoopStart + 1, std::min(actualLoopEnd, actualEnd));
        loopEndNorm     = instrParams.loopEnd;
        loopReleasing   = false;
        chordExtra      = 0;
        chordLow        = 0;
        chordIn         = 1.0f;
        chordOut        = 1.0f;
        // The loop slide resets on every note: one LPO cell colours that note only.
        loopSlideSixteenths = 0;
        loopSlideFrames     = 0;
        baseFrequency       = baseFreq;

        reverse = instrParams.reverse;
        // A slice plays once to its boundary: no looping.
        loopMode = (endPointOverride >= 0) ? 0 : instrParams.loopMode;
        loopingBack = false;

        chain.reset(sampleRate);
        chain.filter.setParams(instrParams.filterType, instrParams.filterCut,
                               instrParams.filterRes, instrParams.filterDrive, sampleRate);
        chain.filter.snapshotCoeffs();   // or the first piece would ramp from the reset defaults
        if (instrParams.eqActive) {
            for (int i = 0; i < 3; i++) {
                chain.eq.setBand(i, instrParams.eqBands[i].type, instrParams.eqBands[i].freqHz,
                                 instrParams.eqBands[i].gainDb, instrParams.eqBands[i].q);
            }
        }

        reverbSend.set(instrParams.reverbSend, false);
        delaySend.set(instrParams.delaySend, false);

        tableId = tblId;
        tableTranspose = 0.0f;
        tableVolume = 1.0f;
        carrySemitones = 0.0f;
        carryVolume    = 1.0f;
        // The lanes themselves are placed below, once the note they may be mapped from is known.

        // A new note clears PSL, PBN, PVB, PVX and the MIDI wheel.
        midiWheel = 0.0f;
        pitchOffset = 0.0f;
        pitchSlideTarget = 0.0f;
        pitchSlideRate = 0.0f;
        pitchSliding = false;
        vibratoPhase = 0.0f;
        vibratoSpeed = 0.0f;
        vibratoDepth = 0.0f;
        vibratoActive = false;
        params.setBase(PARAM_VOL,          instrVol);
        params.setBase(PARAM_PAN,          pan);
        params.setBase(PARAM_PITCH,        0.0f);
        params.setBase(PARAM_FILTER_CUT,   (float)instrParams.filterCut);
        params.setBase(PARAM_FILTER_RES,   (float)instrParams.filterRes);
        params.setBase(PARAM_DRIVE,        (float)instrParams.drive);
        params.setBase(PARAM_CRUSH,        (float)instrParams.crush);
        params.setBase(PARAM_DOWNSAMPLE,   (float)instrParams.downsample);
        params.setBase(PARAM_SAMPLE_START, (float)effectiveStartPoint);
        params.setBase(PARAM_SAMPLE_END,   (float)effectiveEndPoint);
        params.setBase(PARAM_LOOP_START,   (float)instrParams.loopStart);
        params.resetMods();

        noteVelocity  = instrVol;
        int midiNote  = (octave + 1) * 12 + pitch;
        noteKeytrack  = (float)(midiNote - 60) / 12.0f;
        // xorshift, not rand(): this is the audio callback, and glibc's rand() takes a lock.
        static thread_local uint32_t noteRngState = 0x6E624EB7u;
        noteRandom    = xorshift32Unit(noteRngState);

        memset(modSourceValues, 0, sizeof(modSourceValues));
        modSourceValues[MOD_SRC_VELOCITY]  = noteVelocity;
        modSourceValues[MOD_SRC_KEYTRACK]  = noteKeytrack;
        modSourceValues[MOD_SRC_RANDOM]    = noteRandom;
        modSourceValues[MOD_SRC_TABLE_VOL]  = 1.0f;
        modSourceValues[MOD_SRC_PHRASE_VOL] = phraseVol;
        // ⚠️ MOD_SRC_NONE must stay 0: processRoutes' via=NONE path reads it.

        memset(modDestValues,     0, sizeof(modDestValues));
        memset(prevModDestValues, 0, sizeof(prevModDestValues));

        // Seeded, so the first piece ramps from the note's own level rather than from 0.
        modDestValues[PARAM_VOL]           = instrVol;
        prevModDestValues[PARAM_VOL]       = instrVol;
        modDestValues[PARAM_INSTR_VOL]     = phraseVol;
        prevModDestValues[PARAM_INSTR_VOL] = phraseVol;

        noteOctave = std::max(0, std::min(octave, 9));
        notePitch  = std::max(0, std::min(pitch, 11));
        triggerOctave = noteOctave;
        triggerPitch  = notePitch;

        reset_table_lanes(lanes, tblTicRates, startRows, triggerOctave, triggerPitch);

        position = firstFrame();

        fadeIn.start(0.0f, 1.0f, DECLICK_SAMPLES);
        isFadingOut = false;
        startDelayFrames = 0;   // the dispatch loop sets the real offset after trigger()
        fadeStartFrame = 0;
        isActive = true;
    }

    // The chord's notes in semitones from the note, ascending (0 or 1 of them = a single note);
    // `wait` = frames until each one starts. After trigger(), and again only before the note sounds.
    void setChord(const int* semis, int count, const int* wait) {
        const int low = count > 0 ? semis[0] : 0;
        if (low != chordLow) {
            const float k = powf(2.0f, (float)(low - chordLow) / 12.0f);
            basePlaybackRate *= k;
            playbackRate     *= k;
            chordLow = low;
        }
        chordExtra = std::max(0, std::min(count - 1, CHORD_EXTRA));
        for (int k = 0; k < chordExtra; ++k) {
            chordRatio[k] = powf(2.0f, (float)(semis[k + 1] - low) / 12.0f);
            chordGlide[k] = chordGlideRate[k] = 0.0f;
        }
        chordBend = chordBendTo = chordBendRate = 0.0f;
        // The first to sound starts under the note's own fade-in; a later one ramps in by itself.
        for (int k = 0; k <= chordExtra; ++k) chordWait[k] = wait[k] > 0 ? wait[k] : -DECLICK_SAMPLES;
        chordFollow();
        chordIn  = 1.0f / (float)(chordExtra + 1);
        chordOut = sqrtf((float)(chordExtra + 1));
    }

    // LEG onto another chord, `semis` from the new note, ascending: note k goes to the new chord's note
    // k, lowest to lowest, and a note the new chord lacks joins its top one. Each slides from where it
    // sounds now over `frames`, 0 = at once. The lowest is the voice's own rate, which the caller moves.
    void legatoChord(const int8_t* semis, int count, float frames) {
        for (int k = 0; k < chordExtra; ++k)
            glideChordNote(k, (float)(semis[std::min(k + 1, count - 1)] - semis[0]), frames);
    }

    // AUS/AUF over CHD: the chord's notes to `semis` from the note, lowest first, over `frames`. A
    // single note is left alone.
    void chordGlideTo(const float semis[4], float frames) {
        if (chordExtra == 0) return;
        chordBendTo   = semis[0] - (float)chordLow;
        chordBendRate = frames > 0.0f ? (chordBendTo - chordBend) / frames : 0.0f;
        if (frames <= 0.0f) chordBend = chordBendTo;
        for (int k = 0; k < chordExtra; ++k) glideChordNote(k, semis[k + 1] - semis[0], frames);
    }

    // Chord note k (above the lowest) to `to` semitones above the lowest, from where it sounds now.
    void glideChordNote(int k, float to, float frames) {
        const float was = 12.0f * log2f(chordRatioNow(k));
        chordRatio[k]     = powf(2.0f, to / 12.0f);
        chordGlide[k]     = frames > 0.0f ? was - to : 0.0f;
        chordGlideRate[k] = frames > 0.0f ? -chordGlide[k] / frames : 0.0f;
    }

    float chordRatioNow(int k) const {
        return chordGlide[k] == 0.0f ? chordRatio[k] : chordRatio[k] * powf(2.0f, chordGlide[k] / 12.0f);
    }

    void advanceChordGlide(int numFrames) {
        if (chordBend != chordBendTo) {
            const float step = chordBendRate * (float)numFrames;
            chordBend = fabsf(step) >= fabsf(chordBendTo - chordBend) ? chordBendTo : chordBend + step;
        }
        for (int k = 0; k < chordExtra; ++k) {
            if (chordGlide[k] == 0.0f) continue;
            const float step = chordGlideRate[k] * (float)numFrames;
            chordGlide[k] = fabsf(step) >= fabsf(chordGlide[k]) ? 0.0f : chordGlide[k] + step;
        }
    }

    // Every chord playhead to where the voice's own is: a new start, an OFFSET, a restart.
    void chordFollow() {
        for (int k = 0; k < chordExtra; ++k) {
            chordPos[k]  = position;
            chordBack[k] = loopingBack;
            chordDone[k] = false;
        }
    }

    // The window and the loop again, so a mod route can move them while the note rings, then LPO's
    // slide on top. ⚠️ An exact-frame window is not re-derived: the 0-255 pair cannot express it.
    void followWindow() {
        const int sl = sampleLength;
        if (windowStartFrame >= 0) {
            actualStart = std::max(0, std::min(windowStartFrame, sl - 2));
            actualEnd   = std::max(actualStart + 1, std::min(windowEndFrame, sl - 1));
        } else if (sliceStartFrame >= 0) {
            derive_slice_window(sliceStartFrame, sliceEndFrame, modDestValues[PARAM_SAMPLE_START],
                                modDestValues[PARAM_SAMPLE_END], params.base[PARAM_SAMPLE_END], sl,
                                actualStart, actualEnd);
        } else {
            const float rawStart = params.base[PARAM_SAMPLE_START] + modDestValues[PARAM_SAMPLE_START];
            const float rawEnd   = params.base[PARAM_SAMPLE_END]   + modDestValues[PARAM_SAMPLE_END];
            derive_sample_window(rawStart, rawEnd, sl, actualStart, actualEnd);
        }
        const float rawLoop = params.base[PARAM_LOOP_START] + modDestValues[PARAM_LOOP_START];
        actualLoopStart = std::max(actualStart, std::min((int)(rawLoop * sl / 255.0f), actualEnd - 1));
        actualLoopEnd   = std::max(actualLoopStart + 1, std::min((int)((float)loopEndNorm * sl / 255.0f), actualEnd));
        slideLoop();
    }

    // LPO moves both loop bounds alike (the length is the pitch), from the running count of
    // sixteenths, clamped to the sample. ⚠️ The playhead moves too, or a step is heard a loop late.
    void slideLoop() {
        const int len = actualLoopEnd - actualLoopStart;
        int       off = 0;
        if (loopSlideSixteenths != 0 && len > 0) {
            const int maxSixteenths = (int)(((int64_t)(actualEnd - actualLoopEnd) * 16) / len);
            const int minSixteenths = (int)(((int64_t)(actualStart - actualLoopStart) * 16) / len);
            loopSlideSixteenths = std::max(minSixteenths, std::min(loopSlideSixteenths, maxSixteenths));
            off = (int)(((int64_t)loopSlideSixteenths * len) / 16);
        }
        if (off != loopSlideFrames) {
            // ⚠️ Only while the playhead is inside the loop: the intro before the first wrap and
            // a released note's tail are not positions the window owns.
            const int wasStart = actualLoopStart + loopSlideFrames;
            const int wasEnd   = actualLoopEnd   + loopSlideFrames;
            if (position >= (double)wasStart && position < (double)wasEnd)
                position += (double)(off - loopSlideFrames);
            for (int k = 0; k < chordExtra; ++k)
                if (chordPos[k] >= (double)wasStart && chordPos[k] < (double)wasEnd)
                    chordPos[k] += (double)(off - loopSlideFrames);
            loopSlideFrames = off;
        }
        actualLoopStart += off;
        actualLoopEnd   += off;
    }

    void stop() {
        isActive = false;
        isFadingOut = false;
        startDelayFrames = 0;
        fadeStartFrame = 0;
    }

    // Fade out from `atFrame` of the current block instead of stopping. ⚠️ isActive and trackId
    // stay: the slot is reserved for the fade, and the allocator recycles it for the same track.
    void startFadeOut(int fadeSamples = DECLICK_SAMPLES, int atFrame = 0) {
        if (isFadingOut) return;
        fadeStartFrame = atFrame;
        fadeOut.start(1.0f, 0.0f, fadeSamples > 0 ? fadeSamples : 1);
        isFadingOut = true;
    }

    // Ends this voice because a new note started on its track (one note per track). A synth or a looping
    // sample fades over 256 samples, anything else over 64.
    // ⚠️ 64 is too short for a sound that is still at full level: it clicks when the new note starts quietly.
    void stealFadeOut(int atFrame = 0) {
        startFadeOut(sustains() ? KILL_FADE_SAMPLES : DECLICK_SAMPLES, atFrame);
    }

    // ── IAudioVoice implementation ──────────────────────────────────────────

    bool active()      const override { return isActive; }
    int  getTrackId()  const override { return trackId; }

    void hardStop() override { stop(); }

    // Every live ADSR or ENV mod to its release stage. True when a VOL one has a release to run.
    bool releaseVolMods() {
        release_non_vol_envelopes(voiceMods);
        bool hasRelease = false;
        for (int m = 0; m < 4; m++) {
            VoiceModSlot& vmod = voiceMods[m];
            if (vmod.dest != ModDest::VOLUME || !mod_has_release(vmod.type)) continue;
            if (env_before_release(vmod) && vmod.releaseSamples > 0) {
                enter_release(vmod);
                hasRelease = true;
            } else if (env_releasing(vmod)) {
                hasRelease = true;
            }
        }
        // A looping voice abandons its loop and runs out into the tail.
        if (hasRelease && loopMode != 0) loopReleasing = true;
        return hasRelease;
    }

    void noteOff() override { noteOffAt(0); }

    // What an OFF note calls: ADSR and ENV VOL mods with a release go to their release stage; with
    // none, the declicked kill fade from `atFrame`. A release begins on a block edge.
    void noteOffAt(int atFrame) {
        if (releasesItself()) return;
        if (!releaseVolMods()) startFadeOut(KILL_FADE_SAMPLES, atFrame);
    }

    // An AHD on VOL: an envelope that runs out by itself and takes a sustaining voice with it.
    bool volEnvelopeEndsNote() const {
        for (const VoiceModSlot& m : voiceMods)
            if (m.dest == ModDest::VOLUME && m.type == ModType::AHD) return true;
        return false;
    }

    // An FM note lets its own envelopes go, and its VOL envelopes too; it ends when they have.
    bool releasesItself() {
        if (!(isSynth && synthType == songcore::PROGRAM_FM)) return false;
        fm.key_up();
        releaseVolMods();
        return true;
    }

    // A live key was let go of. ⚠️ An OFF in every arm but two: with no release envelope a looping
    // voice still gets the kill fade (nothing else would end it), but a one-shot plays out — and so
    // does a MACRO note an envelope will end, which is how a drum hit outlasts a tapped key.
    void keyRelease(int atFrame = 0) {
        if (releasesItself()) return;
        if (releaseVolMods() || !sustains()) return;
        if (isSynth && synthType == songcore::PROGRAM_MACRO && volEnvelopeEndsNote()) return;
        startFadeOut(KILL_FADE_SAMPLES, atFrame);
    }

    void setVolume(float v) override { volume = v; params.setBase(PARAM_VOL, v); }

    void setPan(float pan) override {
        params.setBase(PARAM_PAN, pan);
        panGlide.set(pan, false);
        setPanGains(pan);
        prevPanLeft  = panLeft;
        prevPanRight = panRight;
    }

    void retrigger(int startPoint) override {
        if (isActive && isSynth) {   // no place to go back to: the note starts over
            fm.start();
            synthDone = false;
            fadeIn.start(0.0f, 1.0f, DECLICK_SAMPLES);
            return;
        }
        if (!isActive || !sampleData) return;
        if (startPoint >= 0 && startPoint <= 255 && sampleLength > 0) {
            // int64: the product overflows an int on a long sample
            position = (double)(((int64_t)startPoint * sampleLength) / 255);
            position = std::max((double)actualStart, std::min(position, (double)(actualEnd - 1)));
        } else {
            position = (double)actualStart;
        }
        chordFollow();
        fadeIn.start(0.0f, 1.0f, DECLICK_SAMPLES);
    }

    void setMidiNote(int midiNote) override {
        // Relative to the note it was triggered at, taken from noteOctave / notePitch.
        int originalMidi = (noteOctave + 1) * 12 + notePitch;
        float semitones = (float)(midiNote - originalMidi);
        playbackRate = basePlaybackRate * powf(2.0f, semitones / 12.0f);
    }

    // Unused: the engine mixes sampler voices inline.
    float render(float* /*buf*/, int /*numFrames*/) override { return 0.0f; }

    // ── Pitch effect interface (IAudioVoice) ────────────────────────────────
    void setPitchBendRaw(float ratePerFrame) override {
        if (fabsf(ratePerFrame) < 0.000001f) {
            pitchSliding   = false;
            pitchSlideRate = 0.0f;
        } else {
            pitchSlideRate   = ratePerFrame;
            pitchSlideTarget = (ratePerFrame > 0) ? 127.0f : -127.0f;
            pitchSliding     = true;
        }
    }
    void setVibratoRaw(float speed, float depth) override {
        if (depth < 0.01f) {
            vibratoActive = false;
            vibratoDepth  = 0.0f;
        } else {
            vibratoSpeed  = speed;
            vibratoDepth  = depth;
            vibratoActive = true;
        }
    }
    // ── end IAudioVoice ─────────────────────────────────────────────────────
};

// The voice's playhead for one piece, moving at `rate`. Once loopReleasing is set the loop is
// abandoned: every mode runs FORWARD to `end`, so the tail plays out under the release.
inline Playhead playheadOf(const Voice& v, float rate) {
    Playhead ph;
    ph.left        = v.sampleData;
    ph.right       = v.sampleDataRight;
    ph.position    = v.position;
    ph.rate        = rate;
    ph.start       = v.actualStart;
    ph.end         = v.actualEnd;
    ph.loopStart   = v.actualLoopStart;
    ph.loopEnd     = v.actualLoopEnd;
    ph.loopingBack = v.loopingBack;
    ph.oneShot     = v.loopMode == 0;
    ph.reverse     = v.reverse;
    if (v.loopMode == LOOP_MODE_PINGPONG && !v.loopReleasing) {
        ph.motion = Playhead::PING_PONG;
        ph.wraps  = true;
    } else if (v.reverse && !v.loopReleasing) {
        ph.motion = Playhead::BACKWARD;
        ph.wraps  = isForwardLoopMode(v.loopMode);
    } else {
        ph.motion = Playhead::FORWARD;
        ph.wraps  = isForwardLoopMode(v.loopMode) && !v.loopReleasing;
    }
    return ph;
}
