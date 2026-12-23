#ifndef POCKETTRACKER_SONGCORE_PROJECT_IO_H
#define POCKETTRACKER_SONGCORE_PROJECT_IO_H

// .ptp / .pti: read with nlohmann/json (unknown keys ignored), written by a hand-rolled MINIFIED
// emitter — autosave rewrites the whole file every 3 s.
// ⚠️ The golden .ptp files are pretty-printed by the ORIGINAL implementation; never regenerate them
// from this emitter.
// Output: keys in declaration order (model.h); a field equal to its default is omitted, except
// fixed-size arrays and fields with no default; nulls omitted; enums by NAME; integers only.

#include "midi_map.h"
#include "model.h"
#include "program.h"   // the envelope times
#include "../vendor/nlohmann/json.hpp"

#include <algorithm>
#include <string>
#include <vector>
#include <optional>
#include <cstdio>

namespace songcore {

using nlohmann::json;

// ─── parse helpers (missing / wrong-typed key → the supplied default) ──────────────────────────

namespace detail {

inline int get_int(const json& j, const char* k, int def) {
    auto it = j.find(k);
    return (it != j.end() && it->is_number()) ? it->get<int>() : def;
}

inline bool get_bool(const json& j, const char* k, bool def) {
    auto it = j.find(k);
    return (it != j.end() && it->is_boolean()) ? it->get<bool>() : def;
}
inline std::string get_str(const json& j, const char* k, const std::string& def) {
    auto it = j.find(k);
    return (it != j.end() && it->is_string()) ? it->get<std::string>() : def;
}
// Nullable string: absent or json null → nullopt.
inline std::optional<std::string> get_opt_str(const json& j, const char* k) {
    auto it = j.find(k);
    if (it != j.end() && it->is_string()) return it->get<std::string>();
    return std::nullopt;
}

inline Note parse_note(const json& j) {
    Note n;
    n.pitch  = get_int(j, "pitch",  n.pitch);
    n.octave = get_int(j, "octave", n.octave);
    return n;
}

// The file's names for FX1..FX3.
struct FxSlotKeys { const char* type; const char* value; const char* off; };
inline constexpr FxSlotKeys FX_SLOT_KEYS[FX_SLOTS] = {
    {"fx1Type", "fx1Value", "fx1Off"}, {"fx2Type", "fx2Value", "fx2Off"}, {"fx3Type", "fx3Value", "fx3Off"}};

inline void parse_fx_slots(const json& j, FxSlots& fx) {
    for (int i = 0; i < FX_SLOTS; ++i) {
        FxSlot& f = fx[static_cast<size_t>(i)];
        f.type  = get_int(j,  FX_SLOT_KEYS[i].type,  f.type);
        f.value = get_int(j,  FX_SLOT_KEYS[i].value, f.value);
        f.off   = get_bool(j, FX_SLOT_KEYS[i].off,   f.off);
    }
}

inline PhraseStep parse_phrase_step(const json& j) {
    PhraseStep s;
    auto it = j.find("note");
    if (it != j.end() && it->is_object()) s.note = parse_note(*it);
    s.instrument = get_int(j, "instrument", s.instrument);
    s.volume     = get_int(j, "volume",     s.volume);
    parse_fx_slots(j, s.fx);
    drop_off_from_empty(s);
    return s;
}

// An array of fixed length — a phrase's steps, a table's rows, the EQ bands, the mod slots — read
// at the length `v` already has: screens index these by cursor row, and a hand-edited file can hold
// short or long ones.
template <class T, class Parse>
inline void parse_fixed_array(const json& j, const char* k, std::vector<T>& v, Parse parse) {
    auto it = j.find(k);
    if (it == j.end() || !it->is_array()) return;
    const size_t n = v.size();
    v.clear();
    for (const auto& e : *it) {
        if (v.size() == n) break;
        v.push_back(parse(e));
    }
    v.resize(n);
}

inline Phrase parse_phrase(const json& j, int index) {
    Phrase p(get_int(j, "id", index));
    parse_fixed_array(j, "steps", p.steps, parse_phrase_step);
    return p;
}

inline std::vector<int> parse_int_array(const json& j, const char* k, const std::vector<int>& def) {
    auto it = j.find(k);
    if (it == j.end() || !it->is_array()) return def;
    std::vector<int> v;
    v.reserve(it->size());
    for (const auto& e : *it) v.push_back(e.is_number() ? e.get<int>() : 0);
    return v;
}

inline Chain parse_chain(const json& j, int index) {
    Chain c(get_int(j, "id", index));
    c.phraseRefs      = parse_int_array(j, "phraseRefs",      c.phraseRefs);
    c.transposeValues = parse_int_array(j, "transposeValues", c.transposeValues);
    // ⚠️ The CHAIN editor indexes these by cursor row, and a hand-edited file can hold short ones.
    c.phraseRefs.resize(CHAIN_ROWS, -1);
    c.transposeValues.resize(CHAIN_ROWS, 0);
    return c;
}

inline TableRow parse_table_row(const json& j) {
    TableRow r;
    r.transpose = get_int(j, "transpose", r.transpose);
    r.volume    = get_int(j, "volume",    r.volume);
    parse_fx_slots(j, r.fx);
    drop_off_from_empty(r);
    return r;
}

inline Table parse_table(const json& j, int index) {
    Table t(get_int(j, "id", index));
    t.name = get_str(j, "name", t.name);
    parse_fixed_array(j, "rows", t.rows, parse_table_row);
    return t;
}

// An AHD/ADSR time onto `scale`. The value as shown is stored under `valueKey`. An older file kept it on
// the 1 ms..10 s log scale (`logKey`) or in tics (`ticsKey`), heard at `tempo`: the row takes the nearest
// value and keeps the exact time. In such a file a missing time is 0 tics, and also keeps it.
inline int parse_env_time(const json& j, const char* valueKey, const char* logKey, const char* ticsKey,
                          int tempo, int scale, bool older, KeptEnvTime& kept) {
    if (j.find(valueKey) != j.end()) return std::clamp(get_int(j, valueKey, 0), 0, 255);
    double ms;
    if (j.find(logKey) != j.end()) {
        ms = env_ms(get_int(j, logKey, 0), ENV_SCALE_LOG);
    } else {
        const int tics = get_int(j, ticsKey, 0);
        if (tics <= 0 && !older) return 0;
        ms = tics_ms(std::max(tics, 0), std::max(1, tempo));
    }
    const int v = env_value_from_ms(ms, scale);
    kept = {v, scale, static_cast<int>(std::lround(ms * 1000.0))};
    return v;
}

inline ModSlot parse_mod_slot(const json& j, int tempo) {
    ModSlot m;
    { auto it = j.find("type"); if (it != j.end() && it->is_string()) mod_type_from_name(it->get<std::string>(), m.type); }
    if (m.type == ModType::DRUM) m.type = ModType::AHD;    // they always played the same
    if (m.type == ModType::TRIG) m.type = ModType::ADSR;
    { auto it = j.find("dest"); if (it != j.end() && it->is_string()) mod_dest_from_name(it->get<std::string>(), m.dest); }
    m.amount      = get_int(j, "amount",      m.amount);
    m.curve       = std::clamp(get_int(j, "curve", m.curve), 0, 2);   // before the times: their scale
    if (m.type == ModType::AHD || m.type == ModType::ADSR) {
        const int sc = m.curve;
        bool older = j.find("exactUs") == j.end();
        for (const char* k : {"attackValue", "holdValue", "decayValue", "releaseValue",
                              "attackTime", "holdTime", "decayTime", "releaseTime"})
            older = older && j.find(k) == j.end();
        m.attack  = parse_env_time(j, "attackValue",  "attackTime",  "attack",  tempo, sc, older, m.kept[ENV_ATTACK]);
        m.hold    = parse_env_time(j, "holdValue",    "holdTime",    "hold",    tempo, sc, older, m.kept[ENV_HOLD]);
        m.decay   = parse_env_time(j, "decayValue",   "decayTime",   "decay",   tempo, sc, older, m.kept[ENV_DECAY]);
        m.release = parse_env_time(j, "releaseValue", "releaseTime", "release", tempo, sc, older, m.kept[ENV_RELEASE]);
        if (auto it = j.find("exactUs"); it != j.end() && it->is_array() && it->size() == ENV_TIME_ROWS)
            for (int r = 0; r < ENV_TIME_ROWS; ++r) {
                const json& e = (*it)[static_cast<size_t>(r)];
                if (e.is_number_integer() && e.get<int>() >= 0)
                    m.kept[r] = {env_row_value(m, static_cast<EnvTimeRow>(r)), sc, e.get<int>()};
            }
    } else {   // ENV's were always times; nothing else uses them
        m.attack  = get_int(j, "attack",  m.attack);
        m.hold    = get_int(j, "hold",    m.hold);
        m.decay   = get_int(j, "decay",   m.decay);
        m.release = get_int(j, "release", m.release);
    }
    m.sustain     = get_int(j, "sustain",     m.sustain);
    m.oscShape    = get_int(j, "oscShape",    m.oscShape);
    m.lfoTrigMode = get_int(j, "lfoTrigMode", m.lfoTrigMode);
    m.lfoPolarity = std::clamp(get_int(j, "lfoPolarity", m.lfoPolarity), 0, 2);
    m.lfoFreq     = get_int(j, "lfoFreq",     m.lfoFreq);
    return m;
}

inline Groove parse_groove(const json& j, int index) {
    Groove g(get_int(j, "id", index));
    g.name  = get_str(j, "name", g.name);
    g.steps = parse_int_array(j, "steps", g.steps);
    g.ticksPerStep = get_int(j, "ticksPerStep", g.ticksPerStep);
    // The GROOVE screen indexes all sixteen by cursor row; same repair as `parse_chain`.
    g.steps.resize(16, -1);
    return g;
}

inline Scale parse_scale(const json& j, int index) {
    Scale s(get_int(j, "id", index));
    s.name    = get_str(j, "name", s.name);
    s.enabled = parse_int_array(j, "enabled", s.enabled);
    // A hand-edited or truncated array must not leave a 12-degree consumer reading past its end.
    s.enabled.resize(12, 1);
    return s;
}

inline EqBand parse_eq_band(const json& j) {
    EqBand b;
    b.type = get_int(j, "type", b.type);
    b.freq = get_int(j, "freq", b.freq);
    b.gain = get_int(j, "gain", b.gain);
    b.q    = get_int(j, "q",    b.q);
    return b;
}

inline EqPreset parse_eq_preset(const json& j, int index) {
    EqPreset e(get_int(j, "id", index));
    parse_fixed_array(j, "bands", e.bands, parse_eq_band);
    return e;
}

inline Track parse_track(const json& j, int index) {
    Track t(get_int(j, "id", index));
    auto it = j.find("chainRefs");
    if (it != j.end() && it->is_array()) {
        t.chainRefs.clear();
        for (const auto& e : *it) t.chainRefs.push_back(e.is_number() ? e.get<int>() : 0);
    }
    t.volume = get_int(j, "volume", t.volume);
    t.mute   = get_bool(j, "mute",  t.mute);
    return t;
}

// Older files kept a SOLO beside each mute. It becomes the mutes it meant: a solo mutes the rest of
// its set, and a soloed return turns the tracks' own sound off unless a track was soloed too.
inline void fold_legacy_solo(const json& j, Project& p) {
    bool soloed[8] = {};
    bool anyTrack = false;
    auto it = j.find("tracks");
    if (it != j.end() && it->is_array())
        for (size_t i = 0; i < it->size() && i < 8; ++i)
            if ((*it)[i].is_object() && get_bool((*it)[i], "solo", false)) soloed[i] = anyTrack = true;
    if (anyTrack)
        for (size_t i = 0; i < p.tracks.size() && i < 8; ++i)
            if (!soloed[i]) p.tracks[i].mute = true;

    const bool revSolo = get_bool(j, "reverbSolo", false), dlySolo = get_bool(j, "delaySolo", false);
    if (!revSolo && !dlySolo) return;
    if (!revSolo) p.reverbMute = true;
    if (!dlySolo) p.delayMute  = true;
    if (!anyTrack) p.dryMute = true;
}

inline SFOverrides parse_sf_overrides(const json& j) {
    SFOverrides s;
    s.ampAttack  = get_int(j, "ampAttack",  s.ampAttack);
    s.ampDecay   = get_int(j, "ampDecay",   s.ampDecay);
    s.ampSustain = get_int(j, "ampSustain", s.ampSustain);
    s.ampRelease = get_int(j, "ampRelease", s.ampRelease);
    s.filterCut  = get_int(j, "filterCut",  s.filterCut);
    s.filterRes  = get_int(j, "filterRes",  s.filterRes);
    return s;
}

// FM's patch: the operators as rows of FM_OP_FIELDS numbers, in the order fm_op_row writes them.
constexpr int FM_OP_FIELDS = 20;

inline void fm_op_row(const FmOperator& o, int (&r)[FM_OP_FIELDS]) {
    const int v[FM_OP_FIELDS] = {o.rate[0], o.rate[1], o.rate[2], o.rate[3], o.level[0], o.level[1], o.level[2],
                                 o.level[3], o.out, o.breakPoint, o.leftDepth, o.rightDepth, o.leftCurve,
                                 o.rightCurve, o.rateScaling, o.ampModSens, o.velocitySens, o.fixed, o.wave,
                                 static_cast<int>(o.freq)};
    for (int k = 0; k < FM_OP_FIELDS; ++k) r[k] = v[k];
}

inline void read_fm(const json& j, FmSettings& f) {
    f.mode       = fm_mode_name(fm_mode_ops(get_str(j, "mode", f.mode)));   // an unknown mode plays as 6OP
    f.patchName  = get_str(j, "name", f.patchName);
    f.patchFile  = get_str(j, "file", f.patchFile);
    f.patchIndex = std::max(0, get_int(j, "index", f.patchIndex));
    f.bright     = std::clamp(get_int(j, "bright", f.bright), 0, 255);
    f.env        = std::clamp(get_int(j, "env", f.env), 0, 255);
    FmPatch& p = f.patch;
    auto u8 = [](const json& e, int hi) { return static_cast<uint8_t>(std::clamp(e.is_number() ? e.get<int>() : 0, 0, hi)); };
    p.algorithm = static_cast<uint8_t>(std::clamp(get_int(j, "alg", p.algorithm), 0, FM_ALGORITHMS - 1));
    p.feedback  = static_cast<uint8_t>(std::clamp(get_int(j, "fb", p.feedback), 0, 7));
    p.feedback2 = static_cast<uint8_t>(std::clamp(get_int(j, "fb2", p.feedback2), 0, 7));
    p.fixedNote = static_cast<int8_t>(std::clamp(get_int(j, "fixedNote", p.fixedNote), -1, 127));
    p.chip      = static_cast<uint8_t>(std::clamp(get_int(j, "chip", p.chip), 0, static_cast<int>(FM_CHIP_OPL)));
    // The chip's registers, a row of 12 per operator, as `chipOps` writes them.
    p.oplDeep   = static_cast<uint8_t>(std::clamp(get_int(j, "oplDeep", p.oplDeep), 0, 3));
    p.rhythm    = static_cast<uint8_t>(std::clamp(get_int(j, "rhythm", p.rhythm), 0, static_cast<int>(FM_RHYTHM_HH)));
    if (auto it = j.find("chipOps"); it != j.end() && it->is_array())
        for (size_t k = 0; k < FM_OPS && k < it->size(); ++k) {
            const json& r = (*it)[k];
            if (!r.is_array() || r.size() != 12) continue;
            FmOperator& o = p.op[k];
            o.ar = u8(r[0], 31); o.d1r = u8(r[1], 31); o.d2r = u8(r[2], 31); o.rr = u8(r[3], 15); o.sl = u8(r[4], 15);
            o.ks = u8(r[5], 3);  o.ksl = u8(r[6], 3);  o.ssg = u8(r[7], 15); o.egShift = u8(r[8], 3);
            o.dt1 = static_cast<int8_t>(std::clamp(r[9].is_number() ? r[9].get<int>() : 0, -3, 3));
            o.mul = u8(r[10], 15);
            o.vib = u8(r[11], 1);
        }
    if (auto it = j.find("opmLfo"); it != j.end() && it->is_array() && it->size() == 5) {
        static constexpr int TOP[5] = {255, 127, 127, 3, 0x37};
        for (int k = 0; k < 5; ++k) p.opmLfo[k] = u8((*it)[k], TOP[k]);
    }
    p.transpose = static_cast<int8_t>(std::clamp(get_int(j, "transpose", p.transpose), -48, 48));
    p.outAtten  = static_cast<uint8_t>(std::clamp(get_int(j, "atten", p.outAtten), 0, 64));
    if (auto it = j.find("pitch"); it != j.end() && it->is_array() && it->size() == 8)
        for (int k = 0; k < 4; ++k) { p.pitchRate[k] = u8((*it)[k], 99); p.pitchLevel[k] = u8((*it)[4 + k], 99); }
    if (auto it = j.find("lfo"); it != j.end() && it->is_array() && it->size() == 7) {
        p.lfoSpeed = u8((*it)[0], 99); p.lfoDelay = u8((*it)[1], 99); p.lfoPmd = u8((*it)[2], 99);
        p.lfoAmd = u8((*it)[3], 99); p.lfoSync = u8((*it)[4], 1); p.lfoWave = u8((*it)[5], 5); p.lfoPms = u8((*it)[6], 7);
    }
    if (auto it = j.find("ops"); it != j.end() && it->is_array())
        for (size_t k = 0; k < FM_OPS && k < it->size(); ++k) {
            const json& r = (*it)[k];
            if (!r.is_array() || r.size() != FM_OP_FIELDS) continue;
            FmOperator& o = p.op[k];
            for (int s = 0; s < 4; ++s) { o.rate[s] = u8(r[s], 99); o.level[s] = u8(r[4 + s], 99); }
            o.out = u8(r[8], 135); o.breakPoint = u8(r[9], 99); o.leftDepth = u8(r[10], 99);
            o.rightDepth = u8(r[11], 99); o.leftCurve = u8(r[12], 3); o.rightCurve = u8(r[13], 3);
            o.rateScaling = u8(r[14], 7); o.ampModSens = u8(r[15], 3); o.velocitySens = u8(r[16], 7);
            o.fixed = u8(r[17], 1); o.wave = u8(r[18], FM_WAVE_COUNT - 1);
            o.freq = r[19].is_number() ? r[19].get<int32_t>() : 0;
        }
}

inline Instrument parse_instrument(const json& j, int index, int tempo) {
    Instrument i(get_int(j, "id", index));
    i.name           = get_str(j, "name", i.name);
    i.volume         = get_int(j, "volume", i.volume);
    i.pan            = get_int(j, "pan", i.pan);
    { auto it = j.find("root"); if (it != j.end() && it->is_object()) i.root = parse_note(*it); }
    i.detune         = get_int(j, "detune", i.detune);
    i.drive          = get_int(j, "drive", i.drive);
    i.crush          = get_int(j, "crush", i.crush);
    i.downsample     = get_int(j, "downsample", i.downsample);
    i.filterType     = get_str(j, "filterType", i.filterType);
    i.filterCut      = get_int(j, "filterCut", i.filterCut);
    i.filterRes      = get_int(j, "filterRes", i.filterRes);
    i.sampleStart    = get_int(j, "sampleStart", i.sampleStart);
    i.sampleEnd      = get_int(j, "sampleEnd", i.sampleEnd);
    i.reverse        = get_bool(j, "reverse", i.reverse);
    i.loopMode       = get_str(j, "loopMode", i.loopMode);
    i.loopStart      = get_int(j, "loopStart", i.loopStart);
    i.loopEnd        = get_int(j, "loopEnd", i.loopEnd);
    i.sampleFilePath = get_opt_str(j, "sampleFilePath");
    i.tableId        = get_int(j, "tableId", i.tableId);
    i.tableTicRate   = get_int(j, "tableTicRate", i.tableTicRate);
    parse_fixed_array(j, "modSlots", i.modSlots, [tempo](const json& e) { return parse_mod_slot(e, tempo); });
    // An older file's MOD_AMT/RATE/BOTH meant the next slot; it is saved as the slot it names.
    for (int s = 0; s < static_cast<int>(i.modSlots.size()); ++s) {
        ModDest& d = i.modSlots[static_cast<size_t>(s)].dest;
        if (d == ModDest::MOD_AMT || d == ModDest::MOD_RATE || d == ModDest::MOD_BOTH) {
            const ModTarget t = mod_target(d, s);
            d = mod_target_dest(t.slot, t.part);
        }
    }
    { auto it = j.find("instrumentType"); if (it != j.end() && it->is_string()) instrument_type_from_name(it->get<std::string>(), i.instrumentType); }
    i.soundfontPath  = get_opt_str(j, "soundfontPath");
    i.sfBank         = get_int(j, "sfBank", i.sfBank);
    i.sfPreset       = get_int(j, "sfPreset", i.sfPreset);
    { auto it = j.find("sfOverrides"); if (it != j.end() && it->is_object()) i.sfOverrides = parse_sf_overrides(*it); }
    i.reverbSend     = get_int(j, "reverbSend", i.reverbSend);
    i.delaySend      = get_int(j, "delaySend", i.delaySend);
    i.eqSlot         = get_int(j, "eqSlot", i.eqSlot);
    i.slicingMode    = get_int(j, "slicingMode", i.slicingMode);
    i.transposeEnabled = get_bool(j, "transposeEnabled", i.transposeEnabled);
    { auto it = j.find("sliceMarkers");
      if (it != j.end() && it->is_array())
          for (const auto& e : *it) i.sliceMarkers.push_back(e.is_number() ? e.get<int64_t>() : 0); }
    i.midiChannel = get_int(j, "midiChannel", i.midiChannel);
    i.midiBank    = get_int(j, "midiBank", i.midiBank);
    i.midiProgram = get_int(j, "midiProgram", i.midiProgram);
    i.midiLen     = get_int(j, "midiLen", i.midiLen);
    i.midiBendRange = std::clamp(get_int(j, "midiBendRange", i.midiBendRange),
                                 MIDI_BEND_RANGE_MIN, MIDI_BEND_RANGE_MAX);
    { auto it = j.find("fm");
      if (it != j.end() && it->is_object()) read_fm(*it, i.fm); }
    { auto it = j.find("midiCC");
      if (it != j.end() && it->is_array()) {
          // Re-sized, never appended: the slot count is a UI constant, and a newer build's file must
          // not hand this one more slots than the screen can draw.
          for (size_t s = 0; s < i.midiCC.size() && s < it->size(); ++s) {
              const json& e = (*it)[s];
              if (!e.is_object()) continue;
              i.midiCC[s].cc    = get_int(e, "cc", i.midiCC[s].cc);
              i.midiCC[s].value = get_int(e, "value", i.midiCC[s].value);
          }
      } }
    // A model this build does not know plays as the default one.
    { auto it = j.find("macroModel"); if (it != j.end() && it->is_string()) macro_model_from_name(it->get<std::string>(), i.macroModel); }
    i.macroTimbre = std::clamp(get_int(j, "macroTimbre", i.macroTimbre), 0x00, 0xFF);
    i.macroColor  = std::clamp(get_int(j, "macroColor", i.macroColor), 0x00, 0xFF);
    // VST3: the plug-in, its saved state and parameters. A value is 16 hex digits of binary64 bits.
    i.vst3Path      = get_opt_str(j, "vst3Path");
    i.vst3ClassId   = get_str(j, "vst3ClassId", i.vst3ClassId);
    i.vst3Name      = get_str(j, "vst3Name", i.vst3Name);
    i.vst3State     = get_str(j, "vst3State", i.vst3State);
    i.vst3AutomationParam = get_int(j, "vst3Ausp", i.vst3AutomationParam);
    { auto it = j.find("vst3Params");
      if (it != j.end() && it->is_array()) {
          for (const auto& e : *it) {
              if (!e.is_object()) continue;
              Vst3ParamValue p;
              auto idIt = e.find("id");
              if (idIt != e.end() && idIt->is_number())
                  p.id = static_cast<uint32_t>(idIt->get<long long>());
              auto vIt = e.find("value");
              if (vIt != e.end() && vIt->is_string()) u64_from_hex(vIt->get<std::string>(), p.valueBits);
              i.vst3Params.push_back(p);
          }
      } }
    return i;
}

// ⚠️ A destination this build does not know is KEPT (greyed), so a downgrade deletes no mapping.
// Each range end is clamped separately, so an inverted range survives.
inline MidiMapping parse_midi_mapping(const json& j) {
    MidiMapping m;
    m.controller = (uint8_t)std::clamp(get_int(j, "controller", m.controller), 0, 127);
    m.dest       = (uint8_t)std::clamp(get_int(j, "dest", m.dest), 0, 255);
    m.scopeIndex = (uint8_t)std::clamp(get_int(j, "scopeIndex", m.scopeIndex), 0, 255);
    m.rangeMin   = get_int(j, "rangeMin", m.rangeMin);
    m.rangeMax   = get_int(j, "rangeMax", m.rangeMax);
    if (const MapDest* d = map_dest(m.dest)) {
        m.rangeMin = std::clamp(m.rangeMin, d->min, d->max);
        m.rangeMax = std::clamp(m.rangeMax, d->min, d->max);
    }
    // ⚠️ The scope index is not clamped: the pools are unpadded yet, and an index past the end is the
    // "destination gone" case `map_dest_present` already greys.
    return m;
}

template <class T, class F>
inline std::vector<T> parse_pool(const json& j, const char* k, F&& parse_elem) {
    std::vector<T> v;
    auto it = j.find(k);
    if (it != j.end() && it->is_array()) {
        int idx = 0;
        for (const auto& e : *it) v.push_back(parse_elem(e, idx++));
    }
    return v;  // absent/empty → normalize pads to canonical size
}

}  // namespace detail

// Parse a decoded .ptp object into a Project (field defaults for anything missing). Pools are taken
// verbatim; normalize_project() repairs their sizes.
inline Project parse_project(const json& j) {
    using namespace detail;
    Project p;  // scalar members hold their field defaults; pools start EMPTY
    p.version         = get_int(j, "version", p.version);
    p.name            = get_str(j, "name", p.name);
    p.tempo           = get_int(j, "tempo", p.tempo);
    p.transpose       = get_int(j, "transpose", p.transpose);
    p.masterVolume    = get_int(j, "masterVolume", p.masterVolume);
    p.ottDepth        = get_int(j, "ottDepth", p.ottDepth);
    p.masterBusFx     = get_int(j, "masterBusFx", p.masterBusFx);
    p.dustDepth       = get_int(j, "dustDepth", p.dustDepth);
    p.limiterPreGain  = get_int(j, "limiterPreGain", p.limiterPreGain);
    p.eqPresets       = parse_pool<EqPreset>(j, "eqPresets", parse_eq_preset);
    p.reverb.decay  = get_int(j, "reverbFeedback", p.reverb.decay);
    p.reverb.damp      = get_int(j, "reverbDamp", p.reverb.damp);
    p.reverbWet       = get_int(j, "reverbWet", p.reverbWet);
    p.reverbInputEq   = get_int(j, "reverbInputEq", p.reverbInputEq);
    p.reverb.pre  = get_int(j, "reverbPreDelay", p.reverb.pre);
    p.reverb.width     = get_int(j, "reverbWidth", p.reverb.width);
    p.reverb.mod       = get_int(j, "reverbMod", p.reverb.mod);
    p.reverb.size      = get_int(j, "reverbSize", p.reverb.size);
    p.reverb.algo      = get_int(j, "reverbAlgo", p.reverb.algo);
    p.reverbPreset    = get_str(j, "reverbPreset", p.reverbPreset);
    p.delayPreset     = get_str(j, "delayPreset", p.delayPreset);
    p.delay.time       = get_int(j, "delayTime", p.delay.time);
    p.delay.sync       = get_bool(j, "delaySync", p.delay.sync);
    p.delay.feedback   = get_int(j, "delayFeedback", p.delay.feedback);
    p.delayWet        = get_int(j, "delayWet", p.delayWet);
    p.delay.reverbSend = get_int(j, "delayReverbSend", p.delay.reverbSend);
    p.delayInputEq    = get_int(j, "delayInputEq", p.delayInputEq);
    p.delay.pong       = get_bool(j, "delayPong", p.delay.pong);
    p.delay.tone       = get_int(j, "delayTone", p.delay.tone);
    p.delay.wobble     = get_int(j, "delayWobble", p.delay.wobble);
    p.reverbMute      = get_bool(j, "reverbMute", p.reverbMute);
    p.delayMute       = get_bool(j, "delayMute", p.delayMute);
    p.dryMute         = get_bool(j, "dryMute", p.dryMute);
    p.masterEqSlot    = get_int(j, "masterEqSlot", p.masterEqSlot);
    p.phrases     = parse_pool<Phrase>(j, "phrases", parse_phrase);
    p.chains      = parse_pool<Chain>(j, "chains", parse_chain);
    p.tracks      = parse_pool<Track>(j, "tracks", parse_track);
    fold_legacy_solo(j, p);
    p.instruments = parse_pool<Instrument>(j, "instruments",
                                           [&p](const json& e, int i) { return parse_instrument(e, i, p.tempo); });
    p.tables      = parse_pool<Table>(j, "tables", parse_table);
    p.grooves     = parse_pool<Groove>(j, "grooves", parse_groove);
    p.scales      = parse_pool<Scale>(j, "scales", parse_scale);
    p.scaleKey    = get_int(j, "scaleKey", p.scaleKey);
    p.midiSyncOut           = get_int(j, "midiSyncOut", p.midiSyncOut);
    p.midiSendProgramChange = get_bool(j, "midiSendProgramChange", p.midiSendProgramChange);
    // ⚠️ Truncated at the cap: every incoming CC sweeps this list, so its length is paid on the audio
    // path. The ADD row refuses past the same number.
    { auto it = j.find("midiMappings");
      if (it != j.end() && it->is_array())
          for (const auto& e : *it) {
              if ((int)p.midiMappings.size() >= MIDI_MAP_MAX) break;
              if (e.is_object()) p.midiMappings.push_back(parse_midi_mapping(e));
          } }
    return p;
}

// Before format 2, DETUNE was (d>>4) + (d&0xF)/16 − 8 semitones; it is now one semitone either way.
// The whole semitones move into ROOT (a higher ROOT plays lower), the rest stays: the same pitch.
inline void migrate_detune_v2(Instrument& ins) {
    const int sixteenths = ins.detune - 0x80;
    const int semis = sixteenths >= 0 ? (sixteenths + 7) / 16 : -((-sixteenths + 7) / 16);  // ties to 0
    ins.detune = 0x80 + (sixteenths - semis * 16) * 8;
    if (semis != 0 && note_is_pitch(ins.root))
        ins.root = note_from_midi(std::clamp(note_to_midi(ins.root) - semis, 0, 127));
}

// `tempo`: the song it goes into — an older preset's envelope tics are read as heard there.
inline InstrumentPreset parse_instrument_preset(const json& j, int tempo = Project{}.tempo) {
    InstrumentPreset ip;
    ip.version = detail::get_int(j, "version", 1);   // no field = format 1
    auto it = j.find("instrument");
    if (it != j.end() && it->is_object()) ip.instrument = detail::parse_instrument(*it, ip.instrument.id, tempo);
    auto tr = j.find("tableRows");
    if (tr != j.end() && tr->is_array()) {
        std::vector<TableRow> rows;
        for (const auto& e : *tr) rows.push_back(detail::parse_table_row(e));
        ip.tableRows = std::move(rows);
    }
    if (ip.version < 2) migrate_detune_v2(ip.instrument);
    ip.version = PRESET_FORMAT_VERSION;
    return ip;
}

// Repair, don't reject: truncate over-long pools, pad short ones. True if anything changed.
inline bool normalize_project(Project& p) {
    if ((int)p.phrases.size() == POOL_PHRASES && (int)p.chains.size() == POOL_CHAINS &&
        (int)p.tracks.size() == POOL_TRACKS && (int)p.instruments.size() == POOL_INSTRUMENTS &&
        (int)p.tables.size() == POOL_TABLES && (int)p.grooves.size() == POOL_GROOVES &&
        (int)p.eqPresets.size() == POOL_EQPRESETS && (int)p.scales.size() == POOL_SCALES) {
        return false;
    }
    Project d = make_default_project();
    auto fix = [](auto& pool, auto& def, int n) {
        std::decay_t<decltype(pool)> out;
        out.reserve(n);
        for (int i = 0; i < n; ++i) out.push_back(i < (int)pool.size() ? pool[i] : def[i]);
        pool = std::move(out);
    };
    fix(p.phrases,     d.phrases,     POOL_PHRASES);
    fix(p.chains,      d.chains,      POOL_CHAINS);
    fix(p.tracks,      d.tracks,      POOL_TRACKS);
    fix(p.instruments, d.instruments, POOL_INSTRUMENTS);
    fix(p.tables,      d.tables,      POOL_TABLES);
    fix(p.grooves,     d.grooves,     POOL_GROOVES);
    fix(p.eqPresets,   d.eqPresets,   POOL_EQPRESETS);
    fix(p.scales,      d.scales,      POOL_SCALES);
    return true;
}

// Version 0 → 1: a table row volume of 0xFF meant "full"; it now means "no change", spelled -1.
// 1 → 2: DETUNE's new scale.
inline void migrate_project(Project& p) {
    if (p.version < 1) {
        for (auto& t : p.tables)
            for (auto& r : t.rows)
                if (r.volume == 0xFF) r.volume = -1;
        p.version = 1;
    }
    if (p.version < 2) {
        for (auto& ins : p.instruments) migrate_detune_v2(ins);
        p.version = 2;
    }
}

// The full loader tail: normalize pools, then migrate. (decode is the caller's json::parse.)
inline void normalize_and_migrate(Project& p) {
    normalize_project(p);
    migrate_project(p);
}

// ─── writer ─────────────────────────────────────────────────────────────────────────────────────

// Same schema either way. No default: MINIFIED for .ptp/.pti, PRETTY for hand-editable .ptt themes.
enum class JsonLayout { Minified, Pretty };

// ⚠️ The JSON reader refuses the WHOLE file over one ill-formed byte, so a name with half a letter
// (a cut file name, a Latin-1 card) must never reach a file. 0 = not a well-formed sequence.
inline size_t utf8_sequence_length(const char* s, size_t n) {
    const auto b = [&](size_t k) { return (unsigned char)s[k]; };
    const auto cont = [&](size_t k) { return k < n && (b(k) & 0xC0) == 0x80; };
    const unsigned char b0 = b(0);
    if (b0 >= 0xC2 && b0 <= 0xDF) return cont(1) ? 2 : 0;
    if (b0 >= 0xE0 && b0 <= 0xEF) {
        if (!cont(1) || !cont(2)) return 0;
        if (b0 == 0xE0 && b(1) < 0xA0) return 0;   // overlong
        if (b0 == 0xED && b(1) > 0x9F) return 0;   // a surrogate
        return 3;
    }
    if (b0 >= 0xF0 && b0 <= 0xF4) {
        if (!cont(1) || !cont(2) || !cont(3)) return 0;
        if (b0 == 0xF0 && b(1) < 0x90) return 0;   // overlong
        if (b0 == 0xF4 && b(1) > 0x8F) return 0;   // past U+10FFFF
        return 4;
    }
    return 0;
}

// Each byte that is not part of a whole letter becomes U+FFFD; well-formed text comes back unchanged.
inline std::string repair_utf8(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size();) {
        const auto c = (unsigned char)in[i];
        const size_t len = c < 0x80 ? 1 : utf8_sequence_length(in.data() + i, in.size() - i);
        if (len) { out.append(in, i, len); i += len; }
        else     { out += "\xEF\xBF\xBD"; ++i; }
    }
    return out;
}

class JsonWriter {
public:
    std::string out;

    explicit JsonWriter(JsonLayout layout) : pretty_(layout == JsonLayout::Pretty) {}

    void begin_object() { out += '{'; stack_.push_back(true); ++depth_; }
    void end_object()   { close('}'); }
    void begin_array()  { out += '['; stack_.push_back(true); ++depth_; }
    void end_array()    { close(']'); }

    // In an object: emit the separator + `"key":` prefix (`"key": ` when pretty). Follow with a
    // value_* call or a nested begin_object/begin_array.
    void key(const char* k) {
        separator();
        out += '"'; escape_into(k); out += pretty_ ? "\": " : "\":";
    }
    // In an array: emit the separator before an element value.
    void element() { separator(); }

    void value_int(long long v)          { out += std::to_string(v); }
    void value_bool(bool b)              { out += b ? "true" : "false"; }
    void value_string(const std::string& s) { out += '"'; escape_into(s.c_str(), s.size()); out += '"'; }

    void field_int(const char* k, long long v)          { key(k); value_int(v); }
    void field_bool(const char* k, bool v)              { key(k); value_bool(v); }
    void field_string(const char* k, const std::string& v) { key(k); value_string(v); }

private:
    std::vector<bool> stack_;  // per open container: still empty? (true = no members yet)
    int depth_ = 0;
    bool pretty_;

    // The comma before every member except a container's first, and — pretty only — the newline and
    // indent. With key()'s colon, the only places layout is emitted.
    void separator() {
        if (!stack_.back()) out += ',';
        stack_.back() = false;
        newline_indent();
    }
    // An empty container stays `{}` / `[]` on one line, with or without pretty-printing.
    void close(char brace) {
        const bool had = !stack_.back();
        stack_.pop_back();
        --depth_;
        if (had) newline_indent();
        out += brace;
    }
    void newline_indent() {
        if (!pretty_) return;
        out += '\n';
        out.append((size_t)depth_ * 4, ' ');
    }

    void escape_into(const char* s) { escape_into(s, std::char_traits<char>::length(s)); }
    void escape_into(const char* s, size_t n) {
        for (size_t i = 0; i < n; ++i) {
            unsigned char c = (unsigned char)s[i];
            switch (c) {
                case '"':  out += "\\\""; break;
                case '\\': out += "\\\\"; break;
                case '\b': out += "\\b";  break;
                case '\t': out += "\\t";  break;
                case '\n': out += "\\n";  break;
                case '\f': out += "\\f";  break;
                case '\r': out += "\\r";  break;
                default:
                    if (c < 0x20) { char buf[8]; std::snprintf(buf, sizeof buf, "\\u%04x", c); out += buf; }
                    else if (c < 0x80) out += (char)c;
                    else if (const size_t len = utf8_sequence_length(s + i, n - i)) {
                        out.append(s + i, len);
                        i += len - 1;
                    } else {
                        out += "\xEF\xBF\xBD";   // U+FFFD for a byte that is not whole UTF-8
                    }
            }
        }
    }
};

namespace detail {

inline void emit_note(JsonWriter& w, const Note& n) {
    w.begin_object();
    w.field_int("pitch",  n.pitch);
    w.field_int("octave", n.octave);
    w.end_object();
}

// Every slot's type and value, then the switches — the order the files have always had.
inline void emit_fx_slots(JsonWriter& w, const FxSlots& fx) {
    for (int i = 0; i < FX_SLOTS; ++i) {
        const FxSlot& f = fx[static_cast<size_t>(i)];
        if (f.type  != 0x00) w.field_int(FX_SLOT_KEYS[i].type,  f.type);
        if (f.value != 0x00) w.field_int(FX_SLOT_KEYS[i].value, f.value);
    }
    for (int i = 0; i < FX_SLOTS; ++i) {
        const FxSlot& f = fx[static_cast<size_t>(i)];
        if (f.off && f.type != 0x00) w.field_bool(FX_SLOT_KEYS[i].off, true);
    }
}

inline void emit_phrase_step(JsonWriter& w, const PhraseStep& s) {
    w.begin_object();
    if (s.note != Note::EMPTY())  { w.key("note"); emit_note(w, s.note); }
    if (s.instrument != 0x00)     w.field_int("instrument", s.instrument);
    if (s.volume     != 0x7F)     w.field_int("volume",     s.volume);
    emit_fx_slots(w, s.fx);
    w.end_object();
}

inline void emit_int_array(JsonWriter& w, const char* key, const std::vector<int>& a) {
    w.key(key);
    w.begin_array();
    for (int v : a) { w.element(); w.value_int(v); }
    w.end_array();
}

inline void emit_phrase(JsonWriter& w, const Phrase& p) {
    w.begin_object();
    w.field_int("id", p.id);
    w.key("steps");
    w.begin_array();
    for (const auto& s : p.steps) { w.element(); emit_phrase_step(w, s); }
    w.end_array();
    w.end_object();
}

inline void emit_chain(JsonWriter& w, const Chain& c) {
    w.begin_object();
    w.field_int("id", c.id);
    emit_int_array(w, "phraseRefs",      c.phraseRefs);
    emit_int_array(w, "transposeValues", c.transposeValues);
    w.end_object();
}

inline void emit_table_row(JsonWriter& w, const TableRow& r) {
    w.begin_object();
    if (r.transpose != 0x00) w.field_int("transpose", r.transpose);
    if (r.volume    != -1)   w.field_int("volume",    r.volume);
    emit_fx_slots(w, r.fx);
    w.end_object();
}

inline void emit_table(JsonWriter& w, const Table& t) {
    w.begin_object();
    w.field_int("id", t.id);
    if (t.name != default_table_name(t.id)) w.field_string("name", t.name);
    w.key("rows");
    w.begin_array();
    for (const auto& r : t.rows) { w.element(); emit_table_row(w, r); }
    w.end_array();
    w.end_object();
}

// AHD and ADSR times go under the `…Value` keys, and as tics at `tempo` under the old ones, for a
// build that still counts tics; `exactUs` holds the kept times, −1 where a row has none. A slot with
// neither a time nor a kept one says so with `attackValue`, or it would read as an older file's.
inline void emit_mod_slot(JsonWriter& w, const ModSlot& m, int tempo) {
    w.begin_object();
    if (m.type != ModType::NONE) w.field_string("type", mod_type_name(m.type));
    if (m.dest != ModDest::NONE) w.field_string("dest", mod_dest_name(m.dest));
    if (m.amount      != 0xFF) w.field_int("amount",      m.amount);
    const bool timed = m.type == ModType::AHD || m.type == ModType::ADSR;
    bool anyKept = false;
    for (int r = 0; r < ENV_TIME_ROWS; ++r) anyKept = anyKept || env_row_kept(m, static_cast<EnvTimeRow>(r));
    if (timed && !anyKept && !(m.attack | m.hold | m.decay | m.release)) w.field_int("attackValue", 0);
    const auto time = [&](const char* key, const char* ticsKey, EnvTimeRow r) {
        const int  v    = env_row_value(m, r);
        const bool kept = env_row_kept(m, r);
        if (v == 0x00 && !(kept && m.kept[r].us > 0)) return;
        if (timed) w.field_int(key, v);
        w.field_int(ticsKey, timed ? env_tics_from_ms(env_row_ms(m, r), tempo) : v);
    };
    time("attackValue", "attack", ENV_ATTACK);
    time("holdValue",   "hold",   ENV_HOLD);
    time("decayValue",  "decay",  ENV_DECAY);
    if (m.sustain     != 0x80) w.field_int("sustain",     m.sustain);
    time("releaseValue", "release", ENV_RELEASE);
    if (m.oscShape    != 0x00) w.field_int("oscShape",    m.oscShape);
    if (m.lfoTrigMode != 0x00) w.field_int("lfoTrigMode", m.lfoTrigMode);
    if (m.lfoPolarity != 0)    w.field_int("lfoPolarity", m.lfoPolarity);
    if (m.lfoFreq     != 0x40) w.field_int("lfoFreq",     m.lfoFreq);
    if (m.curve       != 0)    w.field_int("curve",       m.curve);
    if (anyKept) {
        w.key("exactUs");
        w.begin_array();
        for (int r = 0; r < ENV_TIME_ROWS; ++r) {
            w.element();
            w.value_int(env_row_kept(m, static_cast<EnvTimeRow>(r)) ? m.kept[r].us : -1);
        }
        w.end_array();
    }
    w.end_object();
}

inline void emit_groove(JsonWriter& w, const Groove& g) {
    w.begin_object();
    w.field_int("id", g.id);
    if (!g.name.empty()) w.field_string("name", g.name);
    // ⚠️ `steps` is never default-guarded: every project on disk writes all sixteen, so old blank
    // grooves load back blank whatever a fresh Groove is born with.
    emit_int_array(w, "steps", g.steps);
    if (g.ticksPerStep != 12) w.field_int("ticksPerStep", g.ticksPerStep);
    w.end_object();
}

inline void emit_scale(JsonWriter& w, const Scale& s) {
    w.begin_object();
    w.field_int("id", s.id);
    if (!s.name.empty()) w.field_string("name", s.name);
    if (s.enabled != std::vector<int>(12, 1)) emit_int_array(w, "enabled", s.enabled);
    w.end_object();
}

inline void emit_eq_band(JsonWriter& w, const EqBand& b) {
    w.begin_object();
    if (b.type != 0)    w.field_int("type", b.type);
    if (b.freq != 0x80) w.field_int("freq", b.freq);
    if (b.gain != 120)  w.field_int("gain", b.gain);
    if (b.q    != 0x80) w.field_int("q",    b.q);
    w.end_object();
}

inline void emit_eq_preset(JsonWriter& w, const EqPreset& e) {
    w.begin_object();
    w.field_int("id", e.id);
    w.key("bands");
    w.begin_array();
    for (const auto& b : e.bands) { w.element(); emit_eq_band(w, b); }
    w.end_array();
    w.end_object();
}

inline void emit_track(JsonWriter& w, const Track& t) {
    w.begin_object();
    w.field_int("id", t.id);
    if (!t.chainRefs.empty()) {
        w.key("chainRefs");
        w.begin_array();
        for (int v : t.chainRefs) { w.element(); w.value_int(v); }
        w.end_array();
    }
    if (t.volume != 0xFF) w.field_int("volume", t.volume);
    if (t.mute)           w.field_bool("mute", t.mute);
    w.end_object();
}

inline void emit_sf_overrides(JsonWriter& w, const SFOverrides& s) {
    w.begin_object();
    if (s.ampAttack  != -1) w.field_int("ampAttack",  s.ampAttack);
    if (s.ampDecay   != -1) w.field_int("ampDecay",   s.ampDecay);
    if (s.ampSustain != -1) w.field_int("ampSustain", s.ampSustain);
    if (s.ampRelease != -1) w.field_int("ampRelease", s.ampRelease);
    if (s.filterCut  != -1) w.field_int("filterCut",  s.filterCut);
    if (s.filterRes  != -1) w.field_int("filterRes",  s.filterRes);
    w.end_object();
}

inline void emit_instrument(JsonWriter& w, const Instrument& i, int tempo) {
    w.begin_object();
    w.field_int("id", i.id);
    if (i.name != default_instrument_name(i.id)) w.field_string("name", i.name);
    w.field_int("sampleId", i.id);   // not read back; older builds take the engine slot from it
    if (i.volume != 0xFF)   w.field_int("volume", i.volume);
    if (i.pan != 0x80)      w.field_int("pan", i.pan);
    if (i.root != Note::C4()) { w.key("root"); emit_note(w, i.root); }
    if (i.detune != 0x80)   w.field_int("detune", i.detune);
    if (i.drive != 0x00)    w.field_int("drive", i.drive);
    if (i.crush != 0x0)     w.field_int("crush", i.crush);
    if (i.downsample != 0x0) w.field_int("downsample", i.downsample);
    if (i.filterType != "off") w.field_string("filterType", i.filterType);
    if (i.filterCut != 0x00) w.field_int("filterCut", i.filterCut);
    if (i.filterRes != 0x00) w.field_int("filterRes", i.filterRes);
    if (i.sampleStart != 0x00) w.field_int("sampleStart", i.sampleStart);
    if (i.sampleEnd != 0xFF) w.field_int("sampleEnd", i.sampleEnd);
    if (i.reverse)          w.field_bool("reverse", i.reverse);
    if (i.loopMode != "off") w.field_string("loopMode", i.loopMode);
    if (i.loopStart != 0x00) w.field_int("loopStart", i.loopStart);
    if (i.loopEnd != 0xFF)  w.field_int("loopEnd", i.loopEnd);
    if (i.sampleFilePath)   w.field_string("sampleFilePath", *i.sampleFilePath);
    if (i.tableId != -1)    w.field_int("tableId", i.tableId);
    if (i.tableTicRate != 0x06) w.field_int("tableTicRate", i.tableTicRate);
    w.key("modSlots");
    w.begin_array();
    for (const auto& m : i.modSlots) { w.element(); emit_mod_slot(w, m, tempo); }
    w.end_array();
    if (i.instrumentType != InstrumentType::SAMPLER) w.field_string("instrumentType", instrument_type_name(i.instrumentType));
    if (i.soundfontPath)    w.field_string("soundfontPath", *i.soundfontPath);
    if (i.sfBank != 0)      w.field_int("sfBank", i.sfBank);
    if (i.sfPreset != 0)    w.field_int("sfPreset", i.sfPreset);
    if (i.sfOverrides != SFOverrides{}) { w.key("sfOverrides"); emit_sf_overrides(w, i.sfOverrides); }
    if (i.reverbSend != 0x00) w.field_int("reverbSend", i.reverbSend);
    if (i.delaySend != 0x00) w.field_int("delaySend", i.delaySend);
    if (i.eqSlot != -1)     w.field_int("eqSlot", i.eqSlot);
    if (i.slicingMode != 0) w.field_int("slicingMode", i.slicingMode);
    // ⚠️ Defaults to TRUE, so the guard is inverted: the field appears only once turned OFF.
    if (!i.transposeEnabled) w.field_bool("transposeEnabled", i.transposeEnabled);
    if (!i.sliceMarkers.empty()) {
        w.key("sliceMarkers");
        w.begin_array();
        for (int64_t v : i.sliceMarkers) { w.element(); w.value_int(v); }
        w.end_array();
    }
    // FM: whole-or-nothing, as `midiCC`.
    if (!(i.fm == FmSettings{})) {
        const FmSettings& f = i.fm;
        const FmPatch&    p = f.patch;
        w.key("fm");
        w.begin_object();
        w.field_string("mode", f.mode);
        w.field_string("name", f.patchName);
        if (!f.patchFile.empty()) w.field_string("file", f.patchFile);
        if (f.patchIndex != 0) w.field_int("index", f.patchIndex);
        if (f.bright != FM_KNOB_CENTRE) w.field_int("bright", f.bright);
        if (f.env != FM_KNOB_CENTRE) w.field_int("env", f.env);
        w.field_int("alg", p.algorithm);
        w.field_int("fb", p.feedback);
        if (p.feedback2 != 0) w.field_int("fb2", p.feedback2);
        if (p.fixedNote >= 0) w.field_int("fixedNote", p.fixedNote);
        if (p.chip != FM_CHIP_NONE) {
            w.field_int("chip", p.chip);
            if (p.oplDeep != 0) w.field_int("oplDeep", p.oplDeep);
            if (p.rhythm != 0) w.field_int("rhythm", p.rhythm);
            w.key("chipOps");
            w.begin_array();
            for (const FmOperator& o : p.op) {
                const int row[12] = {o.ar, o.d1r, o.d2r, o.rr, o.sl, o.ks, o.ksl, o.ssg, o.egShift, o.dt1, o.mul, o.vib};
                w.element();
                w.begin_array();
                for (int v : row) { w.element(); w.value_int(v); }
                w.end_array();
            }
            w.end_array();
            if (p.opmLfo[0] | p.opmLfo[1] | p.opmLfo[2] | p.opmLfo[3] | p.opmLfo[4]) {
                w.key("opmLfo");
                w.begin_array();
                for (uint8_t v : p.opmLfo) { w.element(); w.value_int(v); }
                w.end_array();
            }
        }
        if (p.transpose != 0) w.field_int("transpose", p.transpose);
        if (p.outAtten != 0) w.field_int("atten", p.outAtten);
        const int pitch[8] = {p.pitchRate[0], p.pitchRate[1], p.pitchRate[2], p.pitchRate[3],
                              p.pitchLevel[0], p.pitchLevel[1], p.pitchLevel[2], p.pitchLevel[3]};
        const int lfo[7] = {p.lfoSpeed, p.lfoDelay, p.lfoPmd, p.lfoAmd, p.lfoSync, p.lfoWave, p.lfoPms};
        w.key("pitch");
        w.begin_array();
        for (int v : pitch) { w.element(); w.value_int(v); }
        w.end_array();
        w.key("lfo");
        w.begin_array();
        for (int v : lfo) { w.element(); w.value_int(v); }
        w.end_array();
        w.key("ops");
        w.begin_array();
        for (const FmOperator& o : p.op) {
            int row[FM_OP_FIELDS];
            fm_op_row(o, row);
            w.element();
            w.begin_array();
            for (int v : row) { w.element(); w.value_int(v); }
            w.end_array();
        }
        w.end_array();
        w.end_object();
    }
    // EXTERNAL: every field default-guarded; `midiCC` whole-or-nothing, so others grow no "{}".
    if (i.midiChannel != 0)  w.field_int("midiChannel", i.midiChannel);
    if (i.midiBank != -1)    w.field_int("midiBank", i.midiBank);
    if (i.midiProgram != -1) w.field_int("midiProgram", i.midiProgram);
    if (i.midiLen != 0)      w.field_int("midiLen", i.midiLen);
    if (i.midiBendRange != MIDI_BEND_RANGE_DEFAULT) w.field_int("midiBendRange", i.midiBendRange);
    if (i.midiCC != std::vector<MidiCcSlot>(MIDI_CC_SLOTS)) {
        w.key("midiCC");
        w.begin_array();
        for (const auto& s : i.midiCC) {
            w.element();
            w.begin_object();
            if (s.cc != -1)    w.field_int("cc", s.cc);
            if (s.value != -1) w.field_int("value", s.value);
            w.end_object();
        }
        w.end_array();
    }
    // MACRO: default-guarded like the rest, and the model by name.
    if (i.macroModel != 0)     w.field_string("macroModel", macro_model_name(i.macroModel));
    if (i.macroTimbre != 0x80) w.field_int("macroTimbre", i.macroTimbre);
    if (i.macroColor != 0x80)  w.field_int("macroColor", i.macroColor);
    // VST3: default-guarded; parameters whole-or-nothing, each value 16 hex digits of binary64 bits.
    if (i.vst3Path)              w.field_string("vst3Path", *i.vst3Path);
    if (!i.vst3ClassId.empty())   w.field_string("vst3ClassId", i.vst3ClassId);
    if (!i.vst3Name.empty())      w.field_string("vst3Name", i.vst3Name);
    if (!i.vst3State.empty())     w.field_string("vst3State", i.vst3State);
    if (i.vst3AutomationParam >= 0) w.field_int("vst3Ausp", i.vst3AutomationParam);
    if (!i.vst3Params.empty()) {
        w.key("vst3Params");
        w.begin_array();
        for (const Vst3ParamValue& p : i.vst3Params) {
            w.element();
            w.begin_object();
            w.field_int("id", static_cast<long long>(p.id));
            w.field_string("value", hex_u64(p.valueBits));
            w.end_object();
        }
        w.end_array();
    }
    w.end_object();
}

template <class T, class F>
inline void emit_pool(JsonWriter& w, const char* key, const std::vector<T>& pool, F&& emit_elem) {
    w.key(key);
    w.begin_array();
    for (const auto& e : pool) { w.element(); emit_elem(w, e); }
    w.end_array();
}

}  // namespace detail

// Serialize a Project to its .ptp bytes (minified, no trailing newline).
inline std::string serialize_project(const Project& p) {
    using namespace detail;
    JsonWriter w{JsonLayout::Minified};
    w.begin_object();
    w.field_int("version", PROJECT_FORMAT_VERSION);   // memory is always the current format
    if (p.name != "UNTITLED")   w.field_string("name", p.name);
    if (p.tempo != 128)         w.field_int("tempo", p.tempo);
    if (p.transpose != 0)       w.field_int("transpose", p.transpose);
    if (p.masterVolume != 0xFF) w.field_int("masterVolume", p.masterVolume);
    if (p.ottDepth != 0)        w.field_int("ottDepth", p.ottDepth);
    if (p.masterBusFx != 0)     w.field_int("masterBusFx", p.masterBusFx);
    if (p.dustDepth != 0)       w.field_int("dustDepth", p.dustDepth);
    if (p.limiterPreGain != 0)  w.field_int("limiterPreGain", p.limiterPreGain);
    emit_pool(w, "eqPresets", p.eqPresets, emit_eq_preset);
    if (p.reverb.decay != 0x60) w.field_int("reverbFeedback", p.reverb.decay);
    if (p.reverb.damp != 0x80)     w.field_int("reverbDamp", p.reverb.damp);
    if (p.reverbWet != 0x80)      w.field_int("reverbWet", p.reverbWet);
    if (p.reverbInputEq != -1)    w.field_int("reverbInputEq", p.reverbInputEq);
    if (p.reverb.pre != 0)    w.field_int("reverbPreDelay", p.reverb.pre);
    if (p.reverb.width != 0x80)    w.field_int("reverbWidth", p.reverb.width);
    if (p.reverb.mod != 0x10)      w.field_int("reverbMod", p.reverb.mod);
    if (p.reverb.size != 0x60)     w.field_int("reverbSize", p.reverb.size);
    if (p.reverb.algo != 0)        w.field_int("reverbAlgo", p.reverb.algo);
    if (!p.reverbPreset.empty())  w.field_string("reverbPreset", p.reverbPreset);
    if (!p.delayPreset.empty())   w.field_string("delayPreset", p.delayPreset);
    if (p.delay.time != 0x40)      w.field_int("delayTime", p.delay.time);
    if (p.delay.sync)              w.field_bool("delaySync", p.delay.sync);
    if (p.delay.feedback != 0x60)  w.field_int("delayFeedback", p.delay.feedback);
    if (p.delayWet != 0x80)       w.field_int("delayWet", p.delayWet);
    if (p.delay.reverbSend != 0)   w.field_int("delayReverbSend", p.delay.reverbSend);
    if (p.delayInputEq != -1)     w.field_int("delayInputEq", p.delayInputEq);
    if (p.delay.pong)              w.field_bool("delayPong", p.delay.pong);
    if (p.delay.tone != 0xFF)      w.field_int("delayTone", p.delay.tone);
    if (p.delay.wobble != 0)       w.field_int("delayWobble", p.delay.wobble);
    if (p.reverbMute)             w.field_bool("reverbMute", p.reverbMute);
    if (p.delayMute)              w.field_bool("delayMute", p.delayMute);
    if (p.dryMute)                w.field_bool("dryMute", p.dryMute);
    if (p.masterEqSlot != -1)     w.field_int("masterEqSlot", p.masterEqSlot);
    emit_pool(w, "phrases",     p.phrases,     emit_phrase);
    emit_pool(w, "chains",      p.chains,      emit_chain);
    emit_pool(w, "tracks",      p.tracks,      emit_track);
    emit_pool(w, "instruments", p.instruments,
              [&p](JsonWriter& o, const Instrument& i) { emit_instrument(o, i, p.tempo); });
    emit_pool(w, "tables",      p.tables,      emit_table);
    emit_pool(w, "grooves",     p.grooves,     emit_groove);
    // ⚠️ The scale pool is omitted WHOLE when nothing was authored (every other pool is always
    // written): absent and default both mean chromatic, and older files stay byte-identical.
    {
        bool anyAuthored = (int)p.scales.size() != POOL_SCALES;
        for (const Scale& s : p.scales)
            if (!s.name.empty() || s.enabled != std::vector<int>(12, 1)) { anyAuthored = true; break; }
        if (anyAuthored) emit_pool(w, "scales", p.scales, emit_scale);
    }
    if (p.scaleKey != 0) w.field_int("scaleKey", p.scaleKey);
    // MIDI. ⚠️ `midiSendProgramChange` defaults to TRUE: inverted guard.
    if (p.midiSyncOut != 0)          w.field_int("midiSyncOut", p.midiSyncOut);
    if (!p.midiSendProgramChange)    w.field_bool("midiSendProgramChange", p.midiSendProgramChange);
    // ⚠️ Omitted whole when empty, so a song that never mapped a knob gains no byte. Fields inside are
    // guarded against their struct defaults: the usual row is `{"controller":74,"dest":5}`.
    if (!p.midiMappings.empty()) {
        w.key("midiMappings");
        w.begin_array();
        for (const MidiMapping& m : p.midiMappings) {
            w.element();
            w.begin_object();
            if (m.controller != 0)  w.field_int("controller", m.controller);
            if (m.dest != 0)        w.field_int("dest", m.dest);
            if (m.scopeIndex != 0)  w.field_int("scopeIndex", m.scopeIndex);
            if (m.rangeMin != 0)    w.field_int("rangeMin", m.rangeMin);
            if (m.rangeMax != 255)  w.field_int("rangeMax", m.rangeMax);
            w.end_object();
        }
        w.end_array();
    }
    w.end_object();
    return std::move(w.out);
}

// Serialize an InstrumentPreset (.pti).
// `tempo`: what an older build reading it hears the envelope times at.
inline std::string serialize_instrument_preset(const InstrumentPreset& ip, int tempo = Project{}.tempo) {
    using namespace detail;
    JsonWriter w{JsonLayout::Minified};
    w.begin_object();
    w.field_int("version", PRESET_FORMAT_VERSION);
    w.key("instrument");
    emit_instrument(w, ip.instrument, tempo);
    if (ip.tableRows) {
        w.key("tableRows");
        w.begin_array();
        for (const auto& r : *ip.tableRows) { w.element(); emit_table_row(w, r); }
        w.end_array();
    }
    w.end_object();
    return std::move(w.out);
}

}  // namespace songcore

#endif  // POCKETTRACKER_SONGCORE_PROJECT_IO_H
