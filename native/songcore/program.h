#ifndef POCKETTRACKER_SONGCORE_PROGRAM_H
#define POCKETTRACKER_SONGCORE_PROGRAM_H

// An instrument as plain scalars (`Program`), so notes can be derived on the audio thread.
// ⚠️ Keep this header POD and arithmetic only — model.h here would put it out of the engine's reach.

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "event.h"
#include "fm_patch.h"
#include "note_tables.h"
#include "voice_codes.h"   // CURVE_*

namespace songcore {

// Tics per phrase step — never hardcode 12 elsewhere. Here, not in timing.h, because that header
// needs the model and this one must not.
constexpr int TICS_PER_STEP = 12;

// Here so the derivation need not include the sequencer.
inline int   clampi(int v, int lo, int hi)        { return v < lo ? lo : (v > hi ? hi : v); }
inline float clampf(float v, float lo, float hi)  { return v < lo ? lo : (v > hi ? hi : v); }

// Reference C-4 for slice mode. ⚠️ Not note_hz(60): the goldens were rendered with 261.63.
constexpr float C4_HZ = 261.63f;

// Instrument kinds as numbers, in InstrumentType's order. ⚠️ A number is an identity: append only.
enum ProgramType : int8_t {
    PROGRAM_SAMPLER = 0, PROGRAM_SOUNDFONT = 1, PROGRAM_EXTERNAL = 2, PROGRAM_MACRO = 3, PROGRAM_FM = 4,
    PROGRAM_VST3 = 5
};

// A synth plays as a sampler note whose source is made, not read: the voice's tables, mods, chord, chain
// and sends are the sampler's.
inline bool program_is_synth(int8_t type) {
    return type == PROGRAM_FM || type == PROGRAM_MACRO;
}

/** A hosted plug-in: its notes are MIDI events into the instance, not a voice of ours. */
inline bool program_is_vst(int8_t type) { return type == PROGRAM_VST3; }

// ─── A synth's settings as the engine reads them ─────────────────────────────────────────────────
struct SynthParams {
    FmPatch fm;
    int     fmBright = 0x80;   // FmSettings::bright, 0-255
    int     fmEnv    = 0x80;   // FmSettings::env, 0-255
};

// One instrument, flattened by make_program() (voice_derive.h) with the loaders' rate ratio and slot.
// ⚠️ `sliceMarkers` is a VIEW into caller-owned memory that must outlive the Program.
struct Program {
    int8_t  type           = PROGRAM_SAMPLER;
    bool    hasSample      = false;   // sampleFilePath is set — THE empty-slot test
    bool    hasSoundfont   = false;   // soundfontPath is set
    int32_t sampleId       = -1;
    int32_t rootMidi       = 60;      // note_to_midi(root); -1 for an empty note
    int32_t detune         = 0x80;
    float   sampleRateRatio = 1.0f;   // deviceRate / fileRate; 1.0 = no correction (or unloaded)
    int32_t sfSlot         = -1;      // -1 = the SF2 never loaded → the note is dropped
    int32_t vstSlot        = -1;      // -1 = the VST3 never loaded → the note is dropped
    int32_t sfBank         = 0;
    int32_t sfPreset       = 0;
    int32_t tableTicRate   = 6;
    int32_t slicingMode    = 0;       // 0 off, 1 CUT, 2 TRU
    // PROGRAM_MACRO only: the model (an index into MACRO_MODEL_NAMES), TIMBRE and COLOR (00-FF).
    int32_t macroModel     = 0;
    int32_t macroTimbre    = 0x80;
    int32_t macroColor     = 0x80;

    const int64_t* sliceMarkers = nullptr;
    int32_t        sliceCount   = 0;
};

// ─── ProgramTable: the engine's own copy, written by the UI thread, read at note trigger ─────────

constexpr int PROGRAM_SLOTS = 128;   // instrument ids; static_asserted against POOL_INSTRUMENTS

// The slice a note can select is at most 199 (note 131 − 128 transpose − 60) and an SLI byte at most
// 255, so markers past 256 are unreachable and truncating them changes no sound.
constexpr int PROGRAM_SLICE_MARKERS = 256;

struct ProgramTable {
    Program programs[PROGRAM_SLOTS];
    int64_t markers[PROGRAM_SLOTS][PROGRAM_SLICE_MARKERS];

    /** Replace one instrument's row. `src`/`count` are copied in; anything past the cap is dropped. */
    void set(int id, const Program& p, const int64_t* src, int count) {
        if (id < 0 || id >= PROGRAM_SLOTS) return;
        programs[id] = p;
        const int n = (count < 0) ? 0
                    : (count > PROGRAM_SLICE_MARKERS ? PROGRAM_SLICE_MARKERS : count);
        for (int i = 0; i < n; ++i) markers[id][i] = src[i];
        programs[id].sliceCount   = n;
        programs[id].sliceMarkers = nullptr;   // view() re-points it
    }

    // ⚠️ The stored row's `sliceMarkers` is null (it would dangle on copy); re-pointed here.
    Program view(int id) const {
        if (id < 0 || id >= PROGRAM_SLOTS) return Program{};
        Program p = programs[id];
        p.sliceMarkers = markers[id];
        return p;
    }
};

// A MACRO program plays in a sampler voice with no sample behind it: its sound is the oscillator's.
inline bool program_is_macro(const Program& p) { return p.type == PROGRAM_MACRO; }

// Nothing to play: an empty sampler slot, or a SoundFont instrument that names no file.
inline bool program_is_empty(const Program& p) {
    if (p.type == PROGRAM_VST3) return p.vstSlot < 0;
    return !p.hasSample && !p.hasSoundfont && !program_is_synth(p.type);
}

// ⚠️ Must agree with model.h's note_selects_slice(), which the scale quantizer asks.
inline bool program_selects_slice(const Program& p, int sliceOverride) {
    return (p.slicingMode != 0 || sliceOverride >= 0) && p.sliceCount > 0;
}

// ─── the engine's argument lists, as data ────────────────────────────────────────────────────────

// AudioEngine::scheduleNote's arguments (the sampler path).
struct SamplerNoteArgs {
    int64_t frame = 0;
    int   sampleId = 0;
    int   trackId = 0;
    float frequency = 0.0f;
    float baseFrequency = 0.0f;
    float volume = 1.0f;        // engine arg `volume`    — the velocity curve (velGain)
    float phraseVolume = 1.0f;  // engine arg `phraseVol` — instrument vol | Vxx (volGain)
    float pan = 0.5f;
    int   startPointOverride = -1;
    int   endPointOverride = -1;
    int   sliceStartFrame = -1;  // a slice's window in frames; -1 = none. End -1 = the END cell's
    int   sliceEndFrame = -1;
    int   tableId = -1;
    int   tableTicRate = 6;
    int   noteOctave = 4;
    int   notePitch = 0;
    float pslInitialOffset = 0.0f;
    float pslDuration = 0.0f;   // frames
    float pbnRate = 0.0f;       // per frame
    float vibratoSpeed = 0.0f;
    float vibratoDepth = 0.0f;
    int   tableStartRow = -1;
    float legatoFrames = -1.0f; // LEG: the slide's length in frames, 0 = at once; -1 = a plain note
    bool  valid = false;        // false = the note is dropped (empty slot)
};

// The SoundFont note's arguments.
struct SoundfontNoteArgs {
    int64_t frame = 0;
    int   trackId = 0;
    int   sfSlot = -1;
    int   midiNote = 60;
    int   midiVelocity = 100;
    float vol = 1.0f;
    float pan = 0.5f;
    int   bank = 0;
    int   preset = 0;
    float pslInitialOffset = 0.0f;
    float pslDuration = 0.0f;
    float pbnRate = 0.0f;
    float vibratoSpeed = 0.0f;
    float vibratoDepth = 0.0f;
    float phraseVol = 1.0f;
    int   sampleId = -1;        // the INSTRUMENT id on this path, not a sample
    int   tableId = -1;
    int   tableTicRate = 6;
    int   noteOctave = 4;
    int   notePitch = 0;
    int   tableStartRow = -1;
    float legatoFrames = -1.0f;   // as SamplerNoteArgs
    float detuneSemitones = 0.0f;
    bool  valid = false;        // false = dropped (no soundfontPath, or the SF2 never loaded)
};

// A hosted VST3 note's arguments: one MIDI event into the instrument's plug-in instance.
struct VstNoteArgs {
    int64_t frame = 0;
    int   trackId = 0;
    int   instrumentId = -1;
    int   vstSlot = -1;         // into the engine's VST3 slots
    int   midiNote = 60;
    int   midiVelocity = 100;
    float pan = 0.5f;
    float phraseVol = 1.0f;
    int   tableId = -1;
    int   tableTicRate = 6;
    int   noteOctave = 4;
    int   notePitch = 0;
    int   tableStartRow = -1;
    bool  valid = false;        // false = dropped (no plug-in loaded)
};

// ⚠️ Keep each operation order: a 1-ULP drift in the pitch math changes every rendered byte.

// (d − 0x80) / 128: one semitone either way.
inline float detune_semitones(int detune) {
    return static_cast<float>(detune - 0x80) / 128.0f;
}

inline float frames_per_tic_f(int tempo, int sampleRate) {
    return static_cast<float>(sampleRate) / (tempo / 60.0f * 4.0f * TICS_PER_STEP);
}

// How long `tics` last at `tempo`, in ms, on a step of `tics_per_step` — 12 for every effect, a
// groove's own ruler for its steps. For the screens; the engine counts frames.
inline double tics_ms(int tics, int tempo, int tics_per_step = TICS_PER_STEP) {
    return tics * 60000.0 / (tempo * 4.0 * tics_per_step);
}

// FAST's bend: e^(k·v) − 1 scaled to the 1 ms..10 s span, k chosen so 80 lands on 250 ms.
constexpr double ENV_FAST_BEND = 0.02888436996792483;

// An envelope time (the ATK, HOLD, DEC and REL rows): 00 is 1 ms — never 0, which clicks — and FF is
// 10 s, whatever the tempo. The slot's CRV decides how the values between spread, so 80 is about 5 s on
// LINEAR, 2.5 s on ANALOG and 250 ms on FAST. ENV_SCALE_LOG (voice_codes.h) is the ENV type's: 00 is
// instant, 01 = 1 ms, each step about 3.7% longer.
// ⚠️ The digit's meaning depends on the scale — a file stores it beside its curve, never alone.
inline double env_ms(int v, int scale) {
    const double x = std::clamp(v, 0, 255) / 255.0;
    switch (scale) {
        case CURVE_LINEAR: return 1.0 + 9999.0 * x;
        case CURVE_ANALOG: return 1.0 + 9999.0 * x * x;
        case CURVE_FAST:   return 1.0 + 9999.0 * std::expm1(ENV_FAST_BEND * 255.0 * x) / std::expm1(ENV_FAST_BEND * 255.0);
        default:           return v <= 0 ? 0.0 : std::pow(10000.0, (std::min(v, 255) - 1.0) / 254.0);
    }
}

// The envelope time nearest `ms` on `scale`.
inline int env_value_from_ms(double ms, int scale) {
    const double f = std::max(0.0, (ms - 1.0) / 9999.0);   // 0..1 across the curves' span
    double x;
    switch (scale) {
        case CURVE_LINEAR: x = f * 255.0; break;
        case CURVE_ANALOG: x = std::sqrt(f) * 255.0; break;
        case CURVE_FAST:   x = std::log1p(f * std::expm1(ENV_FAST_BEND * 255.0)) / ENV_FAST_BEND; break;
        default:
            if (ms <= 0.0) return 0;
            return std::clamp(1 + static_cast<int>(std::lround(63.5 * std::log10(ms))), 1, 255);
    }
    // Of the two values either side, the one nearer in ms — rounding x would favour the longer one.
    const int lo = std::clamp(static_cast<int>(std::floor(x)), 0, 254), hi = lo + 1;
    return std::fabs(env_ms(hi, scale) - ms) < std::fabs(env_ms(lo, scale) - ms) ? hi : lo;
}

// An older file's envelope time, counted in tics, as it was heard at `tempo`.
inline int env_value_from_tics(int tics, int tempo, int scale) {
    return tics <= 0 ? 0 : env_value_from_ms(tics_ms(tics, std::max(1, tempo)), scale);   // a hand-edited 0
}

// The other way, for a build that still counts tics: the nearest count, 1 at the least, FF at most.
inline int env_tics_from_ms(double ms, int tempo) {
    const long t = std::lround(ms / tics_ms(1, std::max(1, tempo)));
    return static_cast<int>(std::clamp(t, 1L, 255L));
}
inline int env_tics_from_value(int v, int tempo, int scale) {
    return v <= 0 ? 0 : env_tics_from_ms(env_ms(v, scale), tempo);
}

// An LFO's FREQ: 0.08 Hz at 00 to 20 Hz at FF, in even steps.
inline float lfo_hz(int freq) { return (freq + 1) * 20.0f / 256.0f; }

// Truncates toward zero, then floors at 0.
inline int tics_to_frames(int tics, float framesPerTic) {
    const int frames = static_cast<int>(tics * framesPerTic);
    return frames < 0 ? 0 : frames;
}

// ROOT × sampleRateRatio ÷ detune. ⚠️ Detune DIVIDES — playback rate is noteFreq/baseFreq, so a
// sharper detune must LOWER baseFreq to raise the pitch.
inline float program_base_frequency(const Program& p) {
    return note_hz(p.rootMidi) * p.sampleRateRatio / detune_multiplier(p.detune);
}

// Shift a (pitch, octave) pair by semitones, clamped to the MIDI range.
inline void shift_note(int& pitch, int& octave, int semitones) {
    const int midi = clampi((octave + 1) * 12 + pitch + semitones, 0, 127);
    pitch  = midi % 12;
    octave = midi / 12 - 1;
}

// `sampleLength` is the engine's, asked by the caller so this stays pure.
inline SamplerNoteArgs derive_sampler_note(const NoteOnPayload& n, int64_t frame, int trackId,
                                           int instrumentId, const Program& p,
                                           int tempo, int sampleRate, int64_t sampleLength) {
    SamplerNoteArgs a;
    // ⚠️ An empty slot is "no sample FILE", nothing else — or stale engine PCM would sound for an
    // instrument the UI shows as empty. A synth needs none.
    const bool synth = program_is_synth(p.type);
    if (!p.hasSample && !synth) return a;   // valid = false → dropped

    // Recover (pitch, octave) by the raw formula; a 0..127 guard would empty an authored B-9 (131).
    int notePitch  = n.note % 12;
    int noteOctave = n.note / 12 - 1;

    float baseFreq = program_base_frequency(p);
    int   effStart = n.start;
    int   effEnd   = -1;

    // Slice playback (CUT/TRU or an explicit SLI): the phrase note only selects the slice; pitch is
    // ROOT + chain/song transpose. PIT shifts pitch afterwards without changing the selection.
    if (!synth && program_selects_slice(p, n.slice)) {
        const int markerCount = p.sliceCount;

        // SLI wins; otherwise derive from the raw phrase note before transpose (C-4 = slice 0).
        const int sliceIndex = (n.slice >= 0) ? std::min(n.slice, markerCount)
                                              : clampi(n.note - n.transpose - 60, 0, markerCount);

        if (sampleLength > 0) {
            const int64_t sliceStart = (sliceIndex == 0) ? 0 : p.sliceMarkers[sliceIndex - 1];
            effStart = clampi(static_cast<int>((sliceStart * 255LL) / sampleLength), 0, 255);
            a.sliceStartFrame = static_cast<int>(sliceStart);

            const int rootMidi = clampi(p.rootMidi + n.transpose, 0, 127);
            notePitch  = rootMidi % 12;
            noteOctave = rootMidi / 12 - 1;

            // The note here is ROOT-derived and baseFreq normally bakes ROOT in, so the ratio would
            // cancel ROOT out. baseFreq carries only sampleRateRatio ÷ detune instead.
            baseFreq = C4_HZ * p.sampleRateRatio / detune_multiplier(p.detune);

            // CUT bounds the slice end; OFF+SLI and TRU play on to the sample end.
            if (p.slicingMode == 1) {
                const int64_t sliceEnd = (sliceIndex < markerCount) ? p.sliceMarkers[sliceIndex]
                                                                    : sampleLength;
                effEnd = clampi(static_cast<int>((sliceEnd * 255LL) / sampleLength), 0, 255);
                a.sliceEndFrame = static_cast<int>(sliceEnd);
            }
        }
    }

    // PIT after slice selection; ARP after that (pitch only — the slice is already resolved).
    if (n.pit != 0) shift_note(notePitch, noteOctave, n.pit);
    if (n.arp != 0) shift_note(notePitch, noteOctave, n.arp);

    const float framesPerTic  = frames_per_tic_f(tempo, sampleRate);
    const float framesPerStep = framesPerTic * TICS_PER_STEP;
    const float pslDur        = f32_from_bits(n.pslDurBits);
    const float pbnRate       = f32_from_bits(n.pbnRateBits);

    a.frame              = frame;
    a.sampleId           = p.sampleId;
    a.trackId            = trackId;
    a.frequency          = note_hz((noteOctave + 1) * 12 + notePitch);
    a.baseFrequency      = baseFreq;
    a.volume             = f32_from_bits(n.velGainBits);
    a.phraseVolume       = f32_from_bits(n.volGainBits);
    a.pan                = f32_from_bits(n.panBits);
    a.startPointOverride = effStart;
    a.endPointOverride   = effEnd;
    a.tableId            = (n.tableId >= 0) ? n.tableId : instrumentId;
    a.tableTicRate       = p.tableTicRate;
    a.noteOctave         = noteOctave;
    a.notePitch          = notePitch;
    a.pslInitialOffset   = f32_from_bits(n.pslOffBits);
    a.pslDuration        = (pslDur  > 0.0f) ? pslDur * framesPerTic  : 0.0f;
    a.pbnRate            = (pbnRate != 0.0f) ? pbnRate / framesPerStep : 0.0f;
    a.vibratoSpeed       = f32_from_bits(n.vibSpdBits);
    a.vibratoDepth       = f32_from_bits(n.vibDepBits);
    a.tableStartRow      = n.tableRow;
    a.legatoFrames       = n.legato ? n.legatoTicks * framesPerTic : -1.0f;
    a.valid              = true;
    return a;
}

// ─── the SoundFont note ──────────────────────────────────────────────────────────────────────────
inline SoundfontNoteArgs derive_soundfont_note(const NoteOnPayload& n, int64_t frame, int trackId,
                                               int instrumentId, const Program& p,
                                               int tempo, int sampleRate,
                                               bool rootAudition = false) {
    SoundfontNoteArgs a;
    if (!p.hasSoundfont) return a;   // valid = false → dropped
    if (p.sfSlot < 0) return a;

    const int notePitch  = n.note % 12;
    const int noteOctave = n.note / 12 - 1;

    const int baseMidi = n.note + n.pit + n.arp;
    // ROOT acts as a transpose. ⚠️ Not for a root audition, which plays note == root.
    const int transpose = rootAudition ? 0 : 60 - p.rootMidi;

    // TSF applies its own velocity curve, so the note's gain stays 1.0 and VOL arrives via phraseVol.
    const int   velocity  = clampi(static_cast<int>(note_velocity_unit(n) * 127.0f + 0.5f), 1, 127);
    const float sfNoteVol = 1.0f;

    const float framesPerTic  = frames_per_tic_f(tempo, sampleRate);
    const float framesPerStep = framesPerTic * TICS_PER_STEP;
    const float pslDur        = f32_from_bits(n.pslDurBits);
    const float pbnRate       = f32_from_bits(n.pbnRateBits);

    a.frame            = frame;
    a.trackId          = trackId;
    a.sfSlot           = p.sfSlot;
    a.midiNote         = clampi(baseMidi + transpose, 0, 127);
    a.midiVelocity     = velocity;
    a.vol              = sfNoteVol;
    a.pan              = f32_from_bits(n.panBits);
    a.bank             = p.sfBank;
    a.preset           = p.sfPreset;
    a.pslInitialOffset = f32_from_bits(n.pslOffBits);
    a.pslDuration      = (pslDur  > 0.0f) ? pslDur * framesPerTic  : 0.0f;
    a.pbnRate          = (pbnRate != 0.0f) ? pbnRate / framesPerStep : 0.0f;
    a.vibratoSpeed     = f32_from_bits(n.vibSpdBits);
    a.vibratoDepth     = f32_from_bits(n.vibDepBits);
    a.phraseVol        = f32_from_bits(n.volGainBits);
    a.sampleId         = instrumentId;   // the SF path carries the instrument id here
    a.tableId          = (n.tableId >= 0) ? n.tableId : instrumentId;
    a.tableTicRate     = p.tableTicRate;
    a.noteOctave       = noteOctave;
    a.notePitch        = notePitch;
    a.tableStartRow    = n.tableRow;
    a.legatoFrames     = n.legato ? n.legatoTicks * framesPerTic : -1.0f;
    // Detune reaches the SF voice as a fractional pitch-wheel offset (the sampler bakes it into
    // baseFreq).
    a.detuneSemitones  = detune_semitones(p.detune);
    a.valid            = true;
    return a;
}

// ─── the VST3 note ──────────────────────────────────────────────────────────────────────────────
// The plug-in is polyphonic, so this is just its MIDI event: pitch, velocity and the track it came
// from (a note-off and a KIL release that track's notes). ROOT acts as a transpose, as on a SoundFont.
inline VstNoteArgs derive_vst3_note(const NoteOnPayload& n, int64_t frame, int trackId,
                                    int instrumentId, const Program& p, bool rootAudition = false) {
    VstNoteArgs a;
    if (p.vstSlot < 0) return a;   // valid = false → dropped

    const int transpose = rootAudition ? 0 : 60 - p.rootMidi;
    a.frame          = frame;
    a.trackId        = trackId;
    a.instrumentId   = instrumentId;
    a.vstSlot        = p.vstSlot;
    a.midiNote       = clampi(n.note + n.pit + n.arp + transpose, 0, 127);
    a.midiVelocity   = clampi(static_cast<int>(note_velocity_unit(n) * 127.0f + 0.5f), 1, 127);
    a.pan            = f32_from_bits(n.panBits);
    a.phraseVol      = f32_from_bits(n.volGainBits);
    a.tableId        = (n.tableId >= 0) ? n.tableId : instrumentId;
    a.tableTicRate   = p.tableTicRate;
    a.noteOctave     = n.note / 12 - 1;
    a.notePitch      = n.note % 12;
    a.tableStartRow  = n.tableRow;
    a.valid          = true;
    return a;
}

// One note, either kind — the Program decides, so the sequencer and the audio thread agree.
struct DerivedNote {
    bool isSoundfont = false;
    bool isVst3      = false;
    SamplerNoteArgs   sampler;
    SoundfontNoteArgs soundfont;
    VstNoteArgs       vst;
    bool valid = false;   // false = dropped: an empty slot, or an SF2 that never loaded
};

inline DerivedNote derive_note(const NoteOnPayload& n, int64_t frame, int trackId, int instrumentId,
                               const Program& p, int tempo, int sampleRate, int64_t sampleLength,
                               bool rootAudition = false) {
    DerivedNote d;
    if (p.type == PROGRAM_SOUNDFONT) {
        d.isSoundfont = true;
        d.soundfont = derive_soundfont_note(n, frame, trackId, instrumentId, p, tempo, sampleRate,
                                            rootAudition);
        d.valid = d.soundfont.valid;
    } else if (p.type == PROGRAM_VST3) {
        d.isVst3 = true;
        d.vst    = derive_vst3_note(n, frame, trackId, instrumentId, p, rootAudition);
        d.valid  = d.vst.valid;
    } else {
        d.sampler = derive_sampler_note(n, frame, trackId, instrumentId, p, tempo, sampleRate,
                                        sampleLength);
        d.valid = d.sampler.valid;
    }
    return d;
}

}  // namespace songcore

#endif  // POCKETTRACKER_SONGCORE_PROGRAM_H
