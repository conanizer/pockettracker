// The hosted VST3 instruments in the engine: the per-instrument slot table (published to the audio
// thread and torn down at a block boundary, as SoundFont slots are) and the block stage that runs
// each plug-in and mixes its output on the track its notes came from.
#include "audio-engine.h"
#include "vst3-host.h"

#include <cstring>

namespace {
// The instrument id a note on this path carries in `sampleId`.
inline int vst3_instrument_of(const ScheduledNote& note) { return note.sampleId; }
}  // namespace

// ─── slots (control thread) ─────────────────────────────────────────────────────────────────────

int AudioEngine::loadVst3(int instrumentId, const char* path, const char* classId, const char* stateHex,
                          const uint32_t* paramIds, const uint64_t* paramValues, int paramCount,
                          std::string* error) {
    if (instrumentId < 0 || instrumentId >= VST3_SLOT_COUNT || path == nullptr) return -1;
    Vst3Slot& slot = vst3Slots[instrumentId];
    const std::string wantPath = path;
    const std::string wantClass = classId ? classId : "";
    // The same plug-in already loaded: keep it, with its live parameters and state.
    if (slot.plugin.load(std::memory_order_acquire) && slot.path == wantPath && slot.classId == wantClass)
        return instrumentId;

    std::string err;
    Vst3Plugin* plugin = Vst3Plugin::create(wantPath, wantClass, stateHex ? stateHex : "", paramIds,
                                           paramValues, paramCount, err, getSampleRate(),
                                           PROCESS_SUBBLOCK);
    if (!plugin) {
        if (error) *error = err;
        return -1;
    }

    // Unpublish, wait out any block that may hold the old pointer, then swap. Never on the audio thread.
    Vst3Plugin* old = slot.plugin.exchange(nullptr, std::memory_order_acq_rel);
    waitForAudioBlockBoundary();
    slot.path    = wantPath;
    slot.classId = wantClass;
    slot.gen.fetch_add(1, std::memory_order_relaxed);
    slot.plugin.store(plugin, std::memory_order_release);
    delete old;
    return instrumentId;
}

void AudioEngine::unloadVst3(int instrumentId) {
    if (instrumentId < 0 || instrumentId >= VST3_SLOT_COUNT) return;
    Vst3Slot& slot = vst3Slots[instrumentId];
    Vst3Plugin* old = slot.plugin.exchange(nullptr, std::memory_order_acq_rel);
    if (!old) return;
    waitForAudioBlockBoundary();
    delete old;
    slot.path.clear();
    slot.classId.clear();
    slot.gen.fetch_add(1, std::memory_order_relaxed);
}

void AudioEngine::clearAllVst3() {
    for (int i = 0; i < VST3_SLOT_COUNT; ++i) unloadVst3(i);
}

bool AudioEngine::vst3SlotHolds(int instrumentId, const char* path, const char* classId) const {
    if (instrumentId < 0 || instrumentId >= VST3_SLOT_COUNT || path == nullptr) return false;
    const Vst3Slot& slot = vst3Slots[instrumentId];
    return slot.plugin.load(std::memory_order_acquire) != nullptr && slot.path == path &&
           slot.classId == (classId ? classId : "");
}

std::string AudioEngine::vst3SlotClassId(int instrumentId) const {
    if (instrumentId < 0 || instrumentId >= VST3_SLOT_COUNT) return {};
    return vst3Slots[instrumentId].classId;
}

Vst3Plugin* AudioEngine::vst3Plugin(int instrumentId) const {
    if (instrumentId < 0 || instrumentId >= VST3_SLOT_COUNT) return nullptr;
    return vst3Slots[instrumentId].plugin.load(std::memory_order_acquire);
}

bool AudioEngine::vst3Loaded(int instrumentId) const { return vst3Plugin(instrumentId) != nullptr; }

void AudioEngine::setVst3AutomationParam(int instrumentId, int paramId) {
    if (instrumentId < 0 || instrumentId >= VST3_SLOT_COUNT) return;
    vst3AutomationParams[instrumentId].store(paramId, std::memory_order_relaxed);
}

int AudioEngine::vst3AutomationParam(int instrumentId) const {
    if (instrumentId < 0 || instrumentId >= VST3_SLOT_COUNT) return -1;
    return vst3AutomationParams[instrumentId].load(std::memory_order_relaxed);
}

// ─── notes (audio thread) ───────────────────────────────────────────────────────────────────────

void AudioEngine::triggerVst3Note(const ScheduledNote& note, int frame, BlockMix&) {
    const int id = vst3_instrument_of(note);
    if (id < 0 || id >= VST3_SLOT_COUNT) return;
    Vst3Plugin* plugin = vst3Slots[id].plugin.load(std::memory_order_acquire);
    if (!plugin) return;
    const int t = note.trackId;
    if (t < 0 || t >= SF_VOICE_COUNT) return;

    // A note after a stop plays at once; the stop's fade was for the tail before it.
    vst3StopFade = 0;
    // One note per track, as every other voice here: a new note lets go of the last, unless the
    // step asked for a legato (the plug-in keeps the held key and the new one joins it).
    if (note.legatoFrames < 0.0f) releaseVst3NotesOnTrack(t, frame);
    plugin->noteOn(t, note.midiNote, note.midiVelocity, frame);

    vst3LastTrack[id] = t;
    vst3TrackInstrument[t] = id;
    vst3LastGain[id]  = note.phraseVolume;
    vst3LastPan[id]   = note.pan;
    trackOnsetFrame[t] = note.targetFrame;
}

void AudioEngine::releaseVst3NotesOnTrack(int track, int offset) {
    for (int id = 0; id < VST3_SLOT_COUNT; ++id) {
        Vst3Plugin* plugin = vst3Slots[id].plugin.load(std::memory_order_acquire);
        if (plugin) plugin->noteOffTrack(track, offset);
    }
}

void AudioEngine::panicVst3(int offset) {
    for (int id = 0; id < VST3_SLOT_COUNT; ++id) {
        Vst3Plugin* plugin = vst3Slots[id].plugin.load(std::memory_order_acquire);
        if (plugin) plugin->allNotesOff(offset);
    }
}

// ─── mixing ────────────────────────────────────────────────────────────────────────────────────

// One plug-in's stereo output onto the bus: the instrument's VOL and PAN as a balance, the track's
// mute gate and fader per sample, the sends tapped before the instrument's VOL as a voice's are.
void AudioEngine::mixVst3Buffer(int t, const float* bufL, const float* bufR, const BlockMix& b,
                                float instrGain, float pan, float revSend, float dlySend,
                                int stopFadeStart) {
    const int numFrames = b.numFrames;
    const float panL = pan <= 0.5f ? 1.0f : 2.0f * (1.0f - pan);
    const float panR = pan >= 0.5f ? 1.0f : 2.0f * pan;

    const bool sends = stemsMode == 0 || stemsMode >= 9;
    float trackPeakL = 0.0f, trackPeakR = 0.0f;
    for (int i = 0; i < numFrames; ++i) {
        const float lerp = (float)(i + 1) / (float)numFrames;
        const float gate = b.gateStart[t] + (b.gateEnd[t] - b.gateStart[t]) * lerp;
        const float fader = b.trackVolStart[t] + (b.trackVolEnd[t] - b.trackVolStart[t]) * lerp;
        // A stop fades the plug-in out over the same span every voice uses.
        const float stopGain = stopFadeStart <= 0
                                   ? 1.0f
                                   : (i < stopFadeStart ? (float)(stopFadeStart - i) / (float)KILL_FADE_SAMPLES
                                                       : 0.0f);
        const float l = bufL[i] * instrGain * panL * stopGain;
        const float r = bufR[i] * instrGain * panR * stopGain;
        if (sends) {
            revSendBufL[i] += l * revSend;
            revSendBufR[i] += r * revSend;
            dlySendBufL[i] += l * dlySend;
            dlySendBufR[i] += r * dlySend;
        }
        const float outL = l * gate * fader;
        const float outR = r * gate * fader;
        trackPeakL = std::max(trackPeakL, std::abs(outL));
        trackPeakR = std::max(trackPeakR, std::abs(outR));
        if (stemsMode == 0 || t == stemsMode - 1) {
            b.output[i * 2]     += outL;
            b.output[i * 2 + 1] += outR;
        }
        if (b.octaWanted) {
            trackWaveAccumL[t][i] += outL;
            trackWaveAccumR[t][i] += outR;
        }
    }
    if (t < 8) {   // the mixer meters cover song tracks only
        framePeaksPerTrackL[t] = std::max(framePeaksPerTrackL[t], trackPeakL);
        framePeaksPerTrackR[t] = std::max(framePeaksPerTrackR[t], trackPeakR);
    }
    if (b.octaWanted) trackWasActive[t] = true;
}

void AudioEngine::mixVst3Instruments(BlockMix& b) {
    const int stopFade = vst3StopFade;   // the same fade for every instance this block
    for (int id = 0; id < VST3_SLOT_COUNT; ++id) {
        Vst3Plugin* plugin = vst3Slots[id].plugin.load(std::memory_order_acquire);
        if (!plugin) continue;
        if (!plugin->needsProcess()) continue;

        memset(vst3BufL, 0, sizeof(float) * b.numFrames);
        memset(vst3BufR, 0, sizeof(float) * b.numFrames);
        plugin->process(vst3BufL, vst3BufR, b.numFrames, b.sampleRate, (double)tempo(), b.startFrame);

        const int t = vst3LastTrack[id];
        if (t < 0 || t >= SF_VOICE_COUNT) continue;
        const InstrumentParams& ip = instrumentParams[id];
        mixVst3Buffer(t, vst3BufL, vst3BufR, b, vst3LastGain[id], vst3LastPan[id],
                      ip.reverbSend, ip.delaySend, stopFade);

        // One instrument's spectrum, only while the EQ screen monitors it.
        if (b.monitoredInstrId == id) {
            for (int i = 0; i < b.numFrames; ++i)
                instrSpectrumTempL[i] += 0.5f * (vst3BufL[i] + vst3BufR[i]);
        }
    }
    if (vst3StopFade > 0) vst3StopFade = std::max(0, vst3StopFade - b.numFrames);
}
