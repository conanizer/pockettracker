// SongcoreHost's bodies, the MIDI side apart (host_midi.cpp); what each one is for is said at its
// declaration in host.h.

#include "host.h"

#include <algorithm>

#include "../vst3-host.h"   // the hosted instrument's editor, for the VST3 verbs

namespace songcore {

SongcoreHost::SongcoreHost(AudioEngine* engine, int sampleRate)
    : engine_(engine),
      sampleRate_(sampleRate),
      seq_(router_, project_, sampleRate),
      consumer_(engine, &project_, &routing_),
      external_(&project_) {
    // The engine consumer is the bus's permanent subscriber; the trace writer joins only while
    // tracing (set_trace) and sees the identical records.
    if (engine_) router_.add_consumer(&consumer_);
    // ⚠️ The EXTERNAL consumer is attached always, port or not: half its job is bookkeeping (which
    // track owns which note), and attaching mid-song would leave it blind to what is sounding.
    router_.add_consumer(&external_);

    // MIDI in: the drain runs on the ENGINE's thread (see below). Nothing here touches a port.
    midiLive_.pipeline = &midiIn_;
    midiLive_.engine   = engine_;
    if (engine_) engine_->setLiveInput(&midiLive_);
}

SongcoreHost::~SongcoreHost() {
    if (engine_) engine_->setLiveInput(nullptr);
    set_trace(false, "");
}

namespace {

// A file saved with half a letter in a name still opens: the reader refuses ill-formed UTF-8
// outright, so a failed parse is retried once with each broken byte made U+FFFD.
json parse_repairing_utf8(const std::string& blob) {
    json j = json::parse(blob, /*cb=*/nullptr, /*allow_exceptions=*/false);
    if (!j.is_discarded()) return j;
    return json::parse(repair_utf8(blob), /*cb=*/nullptr, /*allow_exceptions=*/false);
}

}  // namespace

bool SongcoreHost::push_project(const std::string& blob) {
    // allow_exceptions=false: a malformed blob leaves the previous project intact.
    json j = parse_repairing_utf8(blob);
    if (j.is_discarded() || !j.is_object()) return false;

    Project parsed = parse_project(j);
    normalize_and_migrate(parsed);   // pool repair + v0→1 table-volume migration
    project_ = std::move(parsed);
    projectSha_ = sha1_hex(blob);
    // Table data may have changed, so the consumer's "already sent" cache must go.
    consumer_.invalidate_tables();
    return true;
}

int64_t SongcoreHost::play_song_live(int songRow, int mask, int offsetSteps) {
    before_play(); seq_.playSongLive(songRow, mask, offsetSteps); return after_play();
}

int64_t SongcoreHost::play_chain(int chainId, int trackId, int startRow) {
    before_play(); seq_.playChain(chainId, trackId, startRow); return after_play();
}

int64_t SongcoreHost::play_phrase(int phraseId, int trackId) {
    before_play(); seq_.playPhrase(phraseId, trackId); return after_play();
}

void SongcoreHost::stop() {
    // ⚠️ A phrase EQM or a TABLE's arms this; read the engine's latch UNCONDITIONALLY, or it leaks.
    const bool table_eqm = engine_ && engine_->takeTableMasterEqTouched();
    if (engine_ && (seq_.eqm_active() || table_eqm) && seq_.has_live_project()) {
        engine_->setMasterEqSlot(project_.masterEqSlot);
    }
    // VTR/VMV replaced the faders; put the authored values back, also before the queues clear so
    // a queued fader move cannot land after the restore.
    if (engine_ && seq_.mixer_vol_active() && seq_.has_live_project()) {
        const int tracks = static_cast<int>(project_.tracks.size());
        for (int i = 0; i < 8 && i < tracks; ++i)
            engine_->setTrackVolume(i, hex_to_float(project_.tracks[static_cast<size_t>(i)].volume));
        engine_->setMasterVolume(hex_to_float(project_.masterVolume));
    }
    // The delay time a TIM took over — two sources again; read the engine's latch unconditionally.
    const bool table_tim = engine_ && engine_->takeTableDelayTimeTouched();
    if (engine_ && (seq_.delay_time_active() || table_tim) && seq_.has_live_project()) {
        engine_->setDelayTime(project_.delay.time, project_.delay.sync,
                              static_cast<float>(tempo_in_force(project_)));
    }
    sync_clock();
    seq_.stop();
    followTake_ = false;
    // Every note the cable holds, ended now; `seq_.stop()` does not reach the router.
    external_.panic();
    // …and the incoming keys, so the next chord does not steal from a note that is over. A
    // request: the allocator is the drain's.
    midiIn_.request_release_keys();
    if (!engine_) midiIn_.service_requests();
    if (engine_) {
        engine_->clearScheduledNotes();   // the lookahead: notes, kills and param updates
        // The sounding voices, RAMPED rather than cut (a cut is a full-scale step). The audio
        // thread finishes the ramp after this returns.
        engine_->stopAllRamped();
        engine_->stopMetronome();         // the click is neither queued nor a voice
    }
    consumer_.clear_track_mask();
    flush_trace();
}

void SongcoreHost::poll() {
    sync_clock();
    // The audio thread's drain needs the routing facts and every table a key could land on; with
    // no engine, this thread IS the drain.
    arm_midi_in();
    if (!engine_) midiIn_.run(seq_.clock(), nullptr);
    // What the drain handled since the last poll: mapped knobs, thru, counters, observer.
    drain_midi_in();
    follow_midi_clock();
    keep_walking();
    // TEMPO is editable while playing, so the beat length is pushed every time.
    if (engine_) engine_->setMetronomeBeat(frames_per_quarter());
}

void SongcoreHost::keep_walking(int64_t aheadMs) {
    sync_clock();
    apply_follow_step(aheadMs);
    seq_.updatePlaybackBuffer(aheadMs);
    // MUTE/SOLO on the cable: a track the mixer silences, or every track while a return is heard alone.
    uint8_t muted = 0;
    for (int t = 0; t < POOL_TRACKS; ++t)
        if (project_.dryMute || !track_audible(project_, t)) muted |= static_cast<uint8_t>(1u << t);
    external_.set_muted_tracks(muted);
    // ⚠️ The MIDI queue is released here (unless a sender thread owns it), even when stopped: a
    // LEN gate and a panic's note-offs are owed after the last note.
    if (!midiPumpExternal_) external_.pump(seq_.clock());
    flush_trace();
}

int64_t SongcoreHost::schedule_song_range(int startRow, int endRow, const std::set<int>* trackFilter,
                                          int repeat) {
    sync_clock();
    int64_t frames = seq_.scheduleSongRowRange(startRow, endRow, trackFilter, repeat);
    flush_trace();
    return frames;
}

void SongcoreHost::prepare_render(int startRow, int endRow) {
    if (!engine_) return;
    // ⚠️ The cable is detached for a render: the whole song is scheduled at once and never
    // polled, so an attached ExternalConsumer would fire it all at the hardware afterwards.
    external_.panic();
    router_.remove_consumer(&external_);
    // An export plays the song's own TEMPO; the next poll gives a leading clock's back.
    project_.clockTempo = 0;
    songcore::prepare_render(*engine_, project_, routing_, startRow, endRow);
    consumer_.clear_track_mask();
    sync_clock();                   // the frame counter is back at 0 — re-read it
}

RenderStats SongcoreHost::render_to_wav(const std::string& path, int64_t songFrames,
                                        int stemsMode, bool applyMasterBus,
                                        const std::function<void(float)>& progress) {
    if (!engine_) return RenderStats();
    RenderOptions opts;
    opts.stemsMode      = stemsMode;
    opts.applyMasterBus = applyMasterBus;
    return songcore::render_to_wav(*engine_, project_, songFrames, path, opts, progress);
}

void SongcoreHost::finish_render() {
    if (!engine_) return;
    songcore::finish_render(*engine_, project_);
    consumer_.clear_track_mask();
    router_.add_consumer(&external_);   // the cable is live again (add_consumer is idempotent)
}

RenderStats SongcoreHost::render_song_range_to_wav(int startRow, int endRow, const std::string& path,
                                                   const RenderOptions& opts,
                                                   const std::function<void(float)>& progress,
                                                   int repeat) {
    if (!engine_) return RenderStats();
    prepare_render(startRow, endRow);
    const int64_t songFrames = schedule_song_range(startRow, endRow, nullptr, repeat);
    RenderStats stats = render_to_wav(path, songFrames, opts.stemsMode, opts.applyMasterBus, progress);
    finish_render();
    return stats;
}

RenderStats SongcoreHost::render_song_to_wav(const std::string& path,
                                             const RenderOptions& opts,
                                             const std::function<void(float)>& progress) {
    const SongBounds b = find_song_bounds(project_);
    if (b.empty()) return RenderStats();
    return render_song_range_to_wav(b.startRow, b.endRow, path, opts, progress);
}

MediaLoadResult SongcoreHost::load_media(const std::string& baseDir) {
    lastMediaLoad_ = MediaLoadResult();
    if (!engine_) return lastMediaLoad_;
    mediaRoots_.baseDir = baseDir;
    mediaRoots_.collectedDir.clear();
    if (!mediaRoots_.appRoot.empty())
        mediaRoots_.collectedDir =
            mediaRoots_.appRoot + "/" + SONGS_FOLDER + "/" + project_file_name(project_.name);
    lastMediaLoad_ = load_project_media(*engine_, project_, mediaRoots_, routing_);
    return lastMediaLoad_;
}

void SongcoreHost::push_params() {
    if (!engine_) return;
    push_live_params(*engine_, project_, routing_);
}

void SongcoreHost::push_instrument(int id, bool refreshSounding) {
    if (!engine_) return;
    if (id < 0 || id >= static_cast<int>(project_.instruments.size())) return;
    push_instrument_params(*engine_, project_.instruments[id], routing_, sampleRate_);
    // ⚠️ Only for an EDIT: the refresh wipes what a table row or phrase command set on the voice.
    if (refreshSounding) engine_->refreshSoundingInstrument(id);
}

void SongcoreHost::push_globals() {
    if (!engine_) return;
    push_mixer(*engine_, project_, held_by_song());
}

AudioEngine::BlockTiming SongcoreHost::block_timing() const {
    return engine_ ? engine_->getBlockTiming() : AudioEngine::BlockTiming{};
}

MixerHeld SongcoreHost::held_by_song() const {
    MixerHeld held;
    if (!engine_ || !seq_.has_live_project()) return held;
    held.faderTracks = seq_.mixer_vol_tracks();
    held.masterFader = seq_.master_vol_active();
    held.masterEq    = seq_.eqm_active() || engine_->tableMasterEqTouchedPeek();
    held.delayTime   = seq_.delay_time_active() || engine_->tableDelayTimeTouchedPeek();
    return held;
}

void SongcoreHost::set_eq_band(int slot, int band, int type, int freqHex, int gainHex, int qHex) {
    if (!engine_) return;
    engine_->setEqBand(slot, band, type, freqHex, gainHex, qHex);
}

void SongcoreHost::set_master_eq_slot(int slot) {
    if (!engine_) return;
    engine_->setMasterEqSlot(slot);
}

void SongcoreHost::set_instrument_eq_slot(int id, int slot) {
    if (!engine_) return;
    engine_->setInstrumentEqSlot(id, slot);
}

void SongcoreHost::set_reverb_input_eq(int slot) {
    if (!engine_) return;
    engine_->setReverbInputEq(slot);
}

void SongcoreHost::set_delay_input_eq(int slot) {
    if (!engine_) return;
    engine_->setDelayInputEq(slot);
}

bool SongcoreHost::spectrum_for_source(int source, int instrId, int numBins, float* out) const {
    if (!engine_ || numBins <= 0 || !out) return false;
    engine_->getSpectrumMagnitudesForSource(source, instrId, numBins, out);
    return true;
}

void SongcoreHost::set_instrument_type(int id, InstrumentType type, bool keepSettings) {
    songcore::set_instrument_type(engine_, project_, id, type, keepSettings, routing_);
    push_instrument(id);   // a no-op without an engine
}

void SongcoreHost::clear_instrument(int id) {
    songcore::clear_instrument(engine_, project_, id, routing_);
    push_instrument(id);
}

int SongcoreHost::sf_preset_count(int id) const {
    if (!engine_ || id < 0 || id >= POOL_INSTRUMENTS) return 0;
    return soundfont_preset_count(*engine_, project_.instruments[static_cast<size_t>(id)],
                                  mediaRoots_);
}

int SongcoreHost::sf_preset_index(int id) const {
    if (!engine_ || id < 0 || id >= POOL_INSTRUMENTS) return 0;
    return soundfont_preset_index(*engine_, project_.instruments[static_cast<size_t>(id)],
                                  mediaRoots_);
}

int SongcoreHost::sample_root_rate(int id) const {
    if (!engine_ || id < 0 || id >= POOL_INSTRUMENTS || engine_->getSampleLength(id) <= 0) return 0;
    const float ratio = routing_.sampleRateRatio[id];   // deviceRate / the rate the frames are at
    return ratio > 0.0f ? static_cast<int>(static_cast<float>(engine_->getSampleRate()) / ratio + 0.5f) : 0;
}

std::string SongcoreHost::sf_preset_name(int id) const {
    if (!engine_ || id < 0 || id >= POOL_INSTRUMENTS) return "---";
    return soundfont_preset_name(*engine_, project_.instruments[static_cast<size_t>(id)],
                                 mediaRoots_);
}

std::vector<std::string> SongcoreHost::sf_preset_names(int id) const {
    if (!engine_ || id < 0 || id >= POOL_INSTRUMENTS) return {};
    return soundfont_preset_names(*engine_, project_.instruments[static_cast<size_t>(id)], mediaRoots_);
}

void SongcoreHost::set_sf_preset_by_index(int id, int index) {
    if (!engine_ || id < 0 || id >= POOL_INSTRUMENTS) return;
    songcore::set_soundfont_preset_by_index(*engine_, project_.instruments[static_cast<size_t>(id)],
                                            index, mediaRoots_);
}

void SongcoreHost::sync_sf_preset(int id) {
    if (!engine_ || id < 0 || id >= POOL_INSTRUMENTS) return;
    songcore::sync_instrument_soundfont(*engine_, project_.instruments[static_cast<size_t>(id)],
                                        routing_, mediaRoots_);
}

bool SongcoreHost::request_sf_preset(int id) {
    if (!engine_ || id < 0 || id >= POOL_INSTRUMENTS) return true;
    return songcore::request_instrument_soundfont(
        *engine_, project_.instruments[static_cast<size_t>(id)], routing_, mediaRoots_);
}

void SongcoreHost::poll_sf_load() {
    if (!engine_) return;
    songcore::collect_instrument_soundfont(*engine_, project_, routing_, mediaRoots_);
}

bool SongcoreHost::load_project_file(const std::string& path, const std::string& baseDir) {
    std::string blob;
    if (!pt_read_file(path.c_str(), blob)) return false;

    // ⚠️ Stop BEFORE the document is replaced, or the walk runs the old position through new data.
    const bool wasPlaying = seq_.is_playing();
    stop();

    if (!push_project(blob)) return false;

    mediaRoots_.projectDir = path_dir(path);

    // ⚠️ Both, in this order, or the project you hear is not the one you loaded.
    load_media(baseDir);
    push_params();

    // Loading while playing switches songs: the new one from row 0.
    if (wasPlaying) play_song(0);
    return true;
}

void SongcoreHost::new_project() {
    // This stops the transport because NEW ends the session. It does NOT make freeing PCM safe:
    // `clearAllSamples()` does that itself, stopping voices under `sampleEditMutex`.
    stop();
    songcore::new_project(project_);

    if (engine_) {
        engine_->clearAllSamples();
        engine_->clearAllSoundfonts();
        engine_->clearAllVst3();
    }
    routing_.reset();     // the ratios and SF slots described the old project's media

    invalidate_tables();
    push_params();
}

void SongcoreHost::clean_inst(const std::string& baseDir) {
    songcore::clean_unused_inst(project_);
    load_media(baseDir);   // clears samples, SoundFonts and routing, then reloads
    invalidate_tables();
    push_params();
}

bool SongcoreHost::load_sample(int id, const std::string& path) {
    if (!load_instrument_sample(engine_, project_, id, path, routing_)) return false;
    push_instrument(id);   // the fresh source needs its slot's filter/window/loop
    return true;
}

bool SongcoreHost::load_soundfont(int id, const std::string& path) {
    if (!load_instrument_soundfont(engine_, project_, id, path, routing_)) return false;
    push_instrument(id);
    return true;
}

// ─── VST3 instruments ───────────────────────────────────────────────────────────────────────────

bool SongcoreHost::load_vst3(int id, const std::string& path) {
    if (!engine_ || id < 0 || id >= static_cast<int>(project_.instruments.size())) return false;
    Instrument& ins = project_.instruments[static_cast<size_t>(id)];

    // A different plug-in in the slot: the old instance goes, its class id with it.
    engine_->unloadVst3(id);
    routing_.vst3Slot[id] = -1;
    ins.vst3ClassId.clear();
    ins.vst3State.clear();
    ins.vst3Params.clear();
    ins.vst3AutomationParam = -1;

    const int slot = engine_->loadVst3(id, path.c_str(), "", "", nullptr, nullptr, 0, nullptr);
    if (slot < 0) return false;
    Vst3Plugin* plugin = engine_->vst3Plugin(id);
    if (!plugin) return false;

    routing_.vst3Slot[id]   = slot;
    ins.instrumentType     = InstrumentType::VST3;
    ins.vst3Path           = path;
    ins.vst3ClassId        = engine_->vst3SlotClassId(id);
    ins.vst3Name           = plugin->name();
    ins.sampleFilePath.reset();
    ins.soundfontPath.reset();
    for (int i = 0; i < plugin->paramCount(); ++i) {
        const Vst3Plugin::ParamInfo& pi = plugin->param(i);
        // Only what differs from the plug-in's default: the rest loads as its own default anyway.
        if (pi.value() != pi.defaultNormalized)
            ins.vst3Params.push_back({pi.id, vst3_bits_from_double(pi.value())});
    }
    engine_->setVst3AutomationParam(id, -1);
    push_instrument(id);
    return true;
}

int SongcoreHost::vst3_param_count(int id) const {
    if (!engine_) return 0;
    Vst3Plugin* plugin = engine_->vst3Plugin(id);
    return plugin ? plugin->paramCount() : 0;
}

bool SongcoreHost::vst3_param_info(int id, int index, uint32_t* paramId, std::string* title,
                                   std::string* units, double* value) const {
    if (!engine_) return false;
    Vst3Plugin* plugin = engine_->vst3Plugin(id);
    if (!plugin || index < 0 || index >= plugin->paramCount()) return false;
    const Vst3Plugin::ParamInfo& p = plugin->param(index);
    if (paramId) *paramId = p.id;
    if (title)   *title   = p.title;
    if (units)   *units   = p.units;
    if (value)   *value   = p.value();
    return true;
}

std::string SongcoreHost::vst3_param_display(int id, int index) const {
    if (!engine_) return {};
    Vst3Plugin* plugin = engine_->vst3Plugin(id);
    return plugin ? plugin->paramDisplay(index) : std::string();
}

void SongcoreHost::set_vst3_param(int id, uint32_t paramId, double value) {
    if (id < 0 || id >= static_cast<int>(project_.instruments.size())) return;
    Instrument& ins = project_.instruments[static_cast<size_t>(id)];
    bool found = false;
    for (Vst3ParamValue& pv : ins.vst3Params)
        if (pv.id == paramId) { pv.valueBits = vst3_bits_from_double(value); found = true; break; }
    if (!found) ins.vst3Params.push_back({paramId, vst3_bits_from_double(value)});

    if (Vst3Plugin* plugin = engine_ ? engine_->vst3Plugin(id) : nullptr)
        plugin->setParam(paramId, value);
}

void SongcoreHost::set_vst3_automation_param(int id, uint32_t paramId) {
    if (id < 0 || id >= static_cast<int>(project_.instruments.size())) return;
    const int pid = paramId == 0xFFFFFFFFu ? -1 : static_cast<int>(paramId);
    project_.instruments[static_cast<size_t>(id)].vst3AutomationParam = pid;
    if (engine_) engine_->setVst3AutomationParam(id, pid);
}

bool SongcoreHost::open_vst3_editor(int id) {
    if (!engine_) return false;
    Vst3Plugin* plugin = engine_->vst3Plugin(id);
    if (!plugin) return false;
    // A knob turned in the plug-in's window is the tracker's edit too: the project keeps it, and the
    // processor hears it. The controller already holds the value (it raised the edit), so it is not
    // written back from inside its own callback.
    plugin->setEditCallback([this, id, plugin](uint32_t paramId, double value) {
        if (id < 0 || id >= static_cast<int>(project_.instruments.size())) return;
        Instrument& ins = project_.instruments[static_cast<size_t>(id)];
        bool found = false;
        for (Vst3ParamValue& pv : ins.vst3Params)
            if (pv.id == paramId) { pv.valueBits = vst3_bits_from_double(value); found = true; break; }
        if (!found) ins.vst3Params.push_back({paramId, vst3_bits_from_double(value)});
        plugin->queueParam(paramId, value);
    });
    return plugin->openEditor();
}

void SongcoreHost::close_vst3_editor(int id) {
    if (!engine_) return;
    if (Vst3Plugin* plugin = engine_->vst3Plugin(id)) {
        // What the window changed, kept before it goes.
        if (id >= 0 && id < static_cast<int>(project_.instruments.size()))
            project_.instruments[static_cast<size_t>(id)].vst3State = plugin->componentStateHex();
        plugin->closeEditor();
        plugin->setEditCallback(nullptr);
    }
}

bool SongcoreHost::vst3_editor_open(int id) const {
    if (!engine_) return false;
    Vst3Plugin* plugin = engine_->vst3Plugin(id);
    return plugin && plugin->editorOpen();
}

void SongcoreHost::poll_vst3_editors() {
    if (!engine_) return;
    for (int id = 0; id < POOL_INSTRUMENTS; ++id) {
        Vst3Plugin* plugin = engine_->vst3Plugin(id);
        if (plugin && plugin->editorOpen()) plugin->pollEditor();
    }
}

void SongcoreHost::capture_vst3_states() {
    if (!engine_) return;
    for (int id = 0; id < static_cast<int>(project_.instruments.size()); ++id) {
        Vst3Plugin* plugin = engine_->vst3Plugin(id);
        if (!plugin) continue;
        Instrument& ins = project_.instruments[static_cast<size_t>(id)];
        ins.vst3State = plugin->componentStateHex();
        ins.vst3Params.clear();
        for (int i = 0; i < plugin->paramCount(); ++i) {
            const Vst3Plugin::ParamInfo& p = plugin->param(i);
            if (p.value() != p.defaultNormalized)
                ins.vst3Params.push_back({p.id, vst3_bits_from_double(p.value())});
        }
    }
}

bool SongcoreHost::last_load_ran_out_of_memory() const {
    return engine_ && engine_->lastLoadFailure() == AudioEngine::LoadFailure::OUT_OF_MEMORY;
}

bool SongcoreHost::last_load_cancelled() const {
    return engine_ && engine_->lastLoadFailure() == AudioEngine::LoadFailure::CANCELLED;
}

bool SongcoreHost::load_instrument_preset(int id, const std::string& path) {
    std::string blob;
    if (!pt_read_file(path.c_str(), blob)) return false;

    json j = parse_repairing_utf8(blob);
    if (j.is_discarded() || !j.is_object()) return false;

    const InstrumentPreset ip = parse_instrument_preset(j, project_.tempo);
    const bool sourceOk = apply_instrument_preset(engine_, project_, id, ip, routing_, mediaRoots_);
    invalidate_tables();   // the preset may have brought a table with it
    push_instrument(id);
    return sourceOk;
}

bool SongcoreHost::preview_file(const std::string& path) {
    if (!engine_) return false;
    return preview_sample_file(*engine_, path) > 0;
}

void SongcoreHost::clear_previews() {
    if (!engine_) return;
    clear_preview_slots(*engine_);
}

void SongcoreHost::preview_note(int instrumentId, const Note& note, int64_t durationFrames,
                                bool rootAudition, int tableIdOverride) {
    if (!engine_) return;
    if (!note_is_pitch(note)) return;   // A on an empty cell or an OFF must not thump the lane
    if (instrumentId < 0 || instrumentId >= static_cast<int>(project_.instruments.size())) return;
    const Instrument& ins = project_.instruments[instrumentId];
    const bool external = instrument_routes_external(ins);

    engine_->requestResume();
    const int64_t frame = engine_->getCurrentFrame() + 100;  // a short lead-in

    Event ev{};
    ev.type       = EV_NOTE_ON;
    ev.frame      = frame;
    ev.track      = AudioEngine::PREVIEW_LANE;
    ev.instrument = static_cast<int16_t>(instrumentId);

    NoteOnPayload& n = ev.noteOn;
    n.note        = static_cast<uint8_t>(note_to_midi(note));
    // ⚠️ The sampler takes VOL as `velGain`; the cable and the SoundFont would square-root it, so
    // they get full velocity and VOL where a played note has it.
    const bool fullVelocity = external || ins.instrumentType == InstrumentType::SOUNDFONT;
    n.velocity    = fullVelocity ? 127 : -1;
    n.velGainBits = f32_bits(fullVelocity ? 1.0f : hex_to_float(ins.volume));   // seam arg `volume`
    n.volGainBits = f32_bits(fullVelocity ? hex_to_float(ins.volume) : 1.0f);   // seam arg `phraseVol`
    n.panBits     = f32_bits(hex_to_float(ins.pan));
    n.start = -1; n.slice = -1; n.tableId = tableIdOverride; n.tableRow = -1;
    n.transpose = 0; n.pit = 0; n.arp = 0;
    n.pslOffBits = n.pslDurBits = n.pbnRateBits = n.vibSpdBits = n.vibDepBits = f32_bits(0.0f);

    // ⚠️ Whatever the routing: on a lane last used by an EXTERNAL instrument this ends the cable's note.
    external_.consume(ev);

    if (external) {
        // A timed audition owes the cable a note-off (the engine's half is `scheduleKill` below).
        // `end_note` takes the earlier of this and the LEN gate.
        if (durationFrames > 0) preview_note_off(frame + durationFrames);
        return;   // no voice, cable or not: EXTERNAL means "not this engine"
    }

    // A fresh cache every preview, so a table edit is heard at once.
    bool tableLoaded[POOL_TABLES] = {false};
    plan_note_on(*engine_, ev, project_, routing_, tableLoaded, rootAudition);

    if (durationFrames > 0) engine_->scheduleKill(frame + durationFrames, AudioEngine::PREVIEW_LANE);
}

void SongcoreHost::preview_instrument(int instrumentId, int tableIdOverride) {
    if (instrumentId < 0 || instrumentId >= static_cast<int>(project_.instruments.size())) return;
    preview_note(instrumentId, project_.instruments[instrumentId].root, /*durationFrames=*/0,
                 /*rootAudition=*/true, tableIdOverride);
}

void SongcoreHost::set_preview_track(int trackId) {
    if (engine_) engine_->setPreviewTrack(trackId);
}

void SongcoreHost::stop_preview(bool cut) {
    if (!engine_) return;
    const int64_t now = engine_->getCurrentFrame();
    if (cut) engine_->scheduleCut(now, AudioEngine::PREVIEW_LANE);
    else     engine_->scheduleKill(now, AudioEngine::PREVIEW_LANE);
    preview_note_off(now);
    // ⚠️ An auditioned TABLE can carry an EQM and no stop follows, so restore here — only while idle.
    if (!seq_.is_playing() && seq_.has_live_project() && engine_->takeTableMasterEqTouched())
        engine_->setMasterEqSlot(project_.masterEqSlot);
}

PlaybackPosition SongcoreHost::playheads(int trackId) {
    sync_clock();
    return seq_.getPlaybackPosition(trackId);
}

void SongcoreHost::set_trace(bool enabled, const std::string& path) {
    if (enabled == traceEnabled_) return;
    if (enabled) {
        traceFile_.open(path, std::ios::binary | std::ios::trunc);
        if (!traceFile_.is_open()) return;
        traceBuf_.clear();
        writer_.begin(&traceBuf_, projectSha_);
        router_.add_consumer(&writer_);
        traceEnabled_ = true;
    } else {
        flush_trace();
        router_.remove_consumer(&writer_);
        writer_.end();
        if (traceFile_.is_open()) traceFile_.close();
        traceEnabled_ = false;
    }
}

void SongcoreHost::apply_rollback(const songcore::RollbackPlan& plan) {
    for (int t = 0; t < 8; ++t) {
        if (plan.frames[t] < 0) continue;
        external_.rollback(t, plan.frames[t]);   // the cable's lookahead too, engine or not
        if (engine_) engine_->clearScheduledNotesFrom(plan.frames[t], t);
    }
}

void SongcoreHost::sync_clock() {
    if (!engine_) return;
    seq_.set_clock(engine_->getCurrentFrame());
    int sr = engine_->getSampleRate();
    if (sr > 0) sampleRate_ = sr;
    seq_.set_sample_rate(sampleRate_);
}

void SongcoreHost::before_play() {
    // ⚠️ Before the clock is read: it can open files (slow on Android), and a take whose start frame
    // passed meanwhile plays its first notes late.
    resync_soundfont_slots();
    sync_clock();
    plan_follow_start();
    if (engine_) engine_->startTake();
}

int64_t SongcoreHost::after_play() {
    flush_trace();
    // Every play verb passes here, so the metronome grid is pinned to the take's start frame.
    if (engine_) engine_->startMetronome(seq_.playback_start_frame(), frames_per_quarter());
    return seq_.playback_start_frame();
}

int64_t SongcoreHost::frames_per_quarter() const {
    if (following_clock_now() && followStep_ > 0) return followStep_ * 4;
    return frames_per_step(tempo_in_force(project_), sampleRate_) * 4;
}

void SongcoreHost::resync_soundfont_slots() {
    if (!engine_) return;
    for (const Instrument& ins : project_.instruments)
        songcore::sync_instrument_soundfont(*engine_, ins, routing_, mediaRoots_);
}

void SongcoreHost::preview_note_off(int64_t frame) {
    Event off{};
    off.type         = EV_NOTE_OFF;
    off.frame        = frame;
    off.track        = AudioEngine::PREVIEW_LANE;
    off.instrument   = INSTRUMENT_NONE;   // track-scoped, like every note-off on the bus
    off.noteOff.mode = NOTE_OFF_CUT;
    external_.consume(off);
}

void SongcoreHost::flush_trace() {
    if (!traceEnabled_ || traceBuf_.empty()) return;
    traceFile_.write(traceBuf_.data(), static_cast<std::streamsize>(traceBuf_.size()));
    traceFile_.flush();
    traceBuf_.clear();
}

}  // namespace songcore
