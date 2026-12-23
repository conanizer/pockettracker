#pragma once
// A hosted VST3 instrument: loading a plug-in, its parameter list, MIDI events, processing and (on
// Linux desktop) its editor window. The Steinberg SDK stays inside the .cpp; nothing here includes it.
// A build without VST3 (PT_VST3 off) compiles the same declarations against stubs that answer
// nullptr/false, so a handheld links the engine unchanged.

#include <atomic>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

#ifndef PT_VST3
#define PT_VST3 0
#endif

// A normalized parameter value travels as a binary64's bits in the .ptp (the model holds no floating
// point); these convert at the edge.
inline uint64_t vst3_bits_from_double(double v) {
    uint64_t b = 0;
    std::memcpy(&b, &v, sizeof b);
    return b;
}
inline double vst3_double_from_bits(uint64_t b) {
    double v = 0.0;
    std::memcpy(&v, &b, sizeof v);
    return v;
}

class Vst3Plugin {
  public:
    // One parameter as the editor lists it. Built once at load and never resized, so the audio
    // thread's writes to `valueBits` and the editor's reads meet an atomic, not a moving object.
    struct ParamInfo {
        uint32_t id = 0;
        std::string title;
        std::string units;
        int32_t stepCount = 0;
        uint32_t flags = 0;
        double defaultNormalized = 0.0;
        std::atomic<uint64_t> valueBits{0};
        double value() const { return vst3_double_from_bits(valueBits.load(std::memory_order_relaxed)); }
        void store(double v) { valueBits.store(vst3_bits_from_double(v), std::memory_order_relaxed); }
    };

    // Load `bundlePath`'s audio module class (`classIdHex` empty = its first instrument), apply a
    // saved component state and parameter values, and activate it. Control thread; slow (disk, the
    // plug-in's own allocation). Null on failure with `error` saying why.
    static Vst3Plugin* create(const std::string& bundlePath, const std::string& classIdHex,
                              const std::string& stateHex, const uint32_t* paramIds,
                              const uint64_t* paramValues, int paramCount, std::string& error,
                              double sampleRate = 48000.0, int maxBlockFrames = 256);

    ~Vst3Plugin();

    Vst3Plugin(const Vst3Plugin&) = delete;
    Vst3Plugin& operator=(const Vst3Plugin&) = delete;

    // ── what the editor shows (control thread) ──────────────────────────────────────────────────
    int paramCount() const;
    const ParamInfo& param(int index) const;
    int paramIndexById(uint32_t id) const;
    // The plug-in's own text for a parameter's current value ("Cutoff", "2.5 kHz", "Off").
    std::string paramDisplay(int index) const;
    double paramValue(uint32_t id) const;

    // A parameter the user moved: the controller takes it now, the processor at its next block.
    void setParam(uint32_t id, double normalized);

    // The processor's copy only (the controller already has the value): what a plug-in's own GUI
    // edit queues, so it is not written back into the controller from inside its callback.
    void queueParam(uint32_t id, double normalized);

    // ── state (control thread) ──────────────────────────────────────────────────────────────────
    std::string componentStateHex() const;

    // ── the editor window (control thread; Linux X11) ───────────────────────────────────────────
    bool openEditor();
    void closeEditor();
    bool editorOpen() const;
    void pollEditor();   // once a frame: X events, a close request
    // A GUI edit, on the thread that runs pollEditor: parameter id and normalized value.
    void setEditCallback(std::function<void(uint32_t, double)> cb);

    // ── audio thread ────────────────────────────────────────────────────────────────────────────
    // Queued during the block's event dispatch, delivered by process() in the same block.
    void noteOn(int trackId, int pitch, int velocity, int offset);
    void noteOffTrack(int trackId, int offset);
    void allNotesOff(int offset);
    // Automation: a parameter value at `offset` frames into the block.
    void pushParam(uint32_t id, double normalized, int offset = 0);

    // Render `frames` of the instrument into outL/outR (zeroed by the caller), with every queued
    // event and parameter change. No allocation, no lock: the plug-in runs on this thread.
    void process(float* outL, float* outR, int frames, double sampleRate, double tempo,
                 int64_t projectSamples);

    // May the engine skip process()? False while a note is held or a release tail may remain.
    bool needsProcess() const;

    // The plug-in's display name.
    const std::string& name() const;

  private:
    Vst3Plugin();

  public:
    // The SDK-side body (vst3-host.cpp). Public only so the file's helper types can name it.
    struct Impl;

  private:
    Impl* impl_ = nullptr;
};
