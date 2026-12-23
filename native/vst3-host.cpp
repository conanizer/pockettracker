// The VST3 host: the one file that includes the Steinberg SDK. Everything the engine and the editor
// see is vst3-host.h, which names no SDK type.
#include "vst3-host.h"

#if PT_VST3

#include <algorithm>
#include <cstdio>
#include <deque>
#include <memory>
#include <utility>

#include "songcore/hex_text.h"

#include "public.sdk/source/common/memorystream.h"
#include "public.sdk/source/vst/hosting/eventlist.h"
#include "public.sdk/source/vst/hosting/hostclasses.h"
#include "public.sdk/source/vst/hosting/module.h"
#include "public.sdk/source/vst/hosting/parameterchanges.h"
#include "public.sdk/source/vst/hosting/plugprovider.h"
#include "public.sdk/source/vst/utility/stringconvert.h"
#include "pluginterfaces/base/funknown.h"
#include "pluginterfaces/base/ibstream.h"
#include "pluginterfaces/gui/iplugview.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstevents.h"
#include "pluginterfaces/vst/ivstprocesscontext.h"
#include "pluginterfaces/vst/vstspeaker.h"

#if defined(__linux__) && !defined(__ANDROID__)
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#define PT_VST3_X11 1
#else
#define PT_VST3_X11 0
#endif

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace {

// One host context for every plug-in in the process, alive as long as any is: the SDK's factory keeps
// the pointer, so it must outlive every Module.
HostApplication& shared_host_app() {
    static HostApplication app;
    static const bool once = [] {
        PluginContextFactory::instance().setPluginContext(&app);
        return true;
    }();
    (void)once;
    return app;
}

std::string tuid_hex(const TUID& id) {
    static const char* H = "0123456789ABCDEF";
    std::string s;
    s.reserve(32);
    for (int i = 0; i < 16; ++i) {
        const unsigned char c = static_cast<unsigned char>(id[i]);
        s += H[c >> 4];
        s += H[c & 15];
    }
    return s;
}

}  // namespace

// The plug-in's own component handler: a GUI knob turns into our parameter edit. Runs on the thread
// that owns the view (the app's main thread).
class ComponentHandler final : public IComponentHandler {
  public:
    explicit ComponentHandler(std::function<void(uint32_t, double)> onEdit)
        : onEdit_(std::move(onEdit)) { FUNKNOWN_CTOR }
    ~ComponentHandler() noexcept { FUNKNOWN_DTOR }

    tresult PLUGIN_API beginEdit(ParamID) SMTG_OVERRIDE { return kResultTrue; }
    tresult PLUGIN_API performEdit(ParamID id, ParamValue value) SMTG_OVERRIDE {
        if (onEdit_) onEdit_(static_cast<uint32_t>(id), static_cast<double>(value));
        return kResultTrue;
    }
    tresult PLUGIN_API endEdit(ParamID) SMTG_OVERRIDE { return kResultTrue; }
    tresult PLUGIN_API restartComponent(int32) SMTG_OVERRIDE { return kResultTrue; }

    DECLARE_FUNKNOWN_METHODS
    static const FUID iid;

  private:
    std::function<void(uint32_t, double)> onEdit_;
};
IMPLEMENT_FUNKNOWN_METHODS(ComponentHandler, IComponentHandler, IComponentHandler::iid)
const FUID ComponentHandler::iid = IComponentHandler::iid;

// The view's frame: a plug-in asking for a new size resizes our window, then hears onSize.
class PlugFrame final : public IPlugFrame {
  public:
    explicit PlugFrame(std::function<void(int, int)> onResize) : onResize_(std::move(onResize)) {
        FUNKNOWN_CTOR
    }
    ~PlugFrame() noexcept { FUNKNOWN_DTOR }

    tresult PLUGIN_API resizeView(IPlugView* view, ViewRect* newSize) SMTG_OVERRIDE {
        if (!view || !newSize) return kInvalidArgument;
        if (onResize_) onResize_(newSize->getWidth(), newSize->getHeight());
        return view->onSize(newSize);
    }

    DECLARE_FUNKNOWN_METHODS
    static const FUID iid;

  private:
    std::function<void(int, int)> onResize_;
};
IMPLEMENT_FUNKNOWN_METHODS(PlugFrame, IPlugFrame, IPlugFrame::iid)
const FUID PlugFrame::iid = IPlugFrame::iid;

constexpr uint32_t kRingSize = 256;   // a power of two
static_assert((kRingSize & (kRingSize - 1)) == 0, "the ring indexes by a mask");

// ─── the implementation ──────────────────────────────────────────────────────────────────────────

struct Vst3Plugin::Impl {
    std::shared_ptr<VST3::Hosting::Module> module;
    IPtr<PlugProvider>        provider;
    IPtr<IComponent>          component;
    IPtr<IEditController>     controller;
    IPtr<IAudioProcessor>     processor;
    IPtr<ComponentHandler>    handler;
    IPtr<PlugFrame>           frame;
    IPtr<EventList>           eventList;
    IPtr<ParameterChanges>    paramChanges;

    // Stable addresses: built once at load, never resized (an atomic is not movable).
    std::deque<ParamInfo> params;
    std::string name, path, classId;
    int    outChannels = 2;
    double sampleRate  = 48000.0;
    int    maxBlock    = 256;
    ProcessContext context{};

    // ── audio thread only ──
    struct QueuedEvent { int32_t offset; int16_t type; int32_t noteId; int32_t pitch; float velocity; };
    static constexpr int MAX_QUEUED = 128;
    QueuedEvent queued[MAX_QUEUED];
    int queuedCount = 0;

    struct ActiveNote { int track; int pitch; int32_t noteId; };
    static constexpr int MAX_ACTIVE = 128;
    ActiveNote active[MAX_ACTIVE];
    int   activeCount = 0;
    int32_t nextNoteId = 1;
    // Blocks left to keep processing after the last note ended: a reverb or a release tail.
    int   tailBlocks = 0;
    static constexpr int TAIL_BLOCKS = 512;

    struct RtEdit { uint32_t id; double value; int32_t offset; };
    static constexpr int MAX_RT_EDITS = 64;
    RtEdit rtEdits[MAX_RT_EDITS];
    int    rtEditCount = 0;

    // The UI thread is the one producer; the audio thread drains.
    struct UiEdit { uint32_t id; double value; };
    UiEdit ring[kRingSize];
    std::atomic<uint32_t> ringWrite{0}, ringRead{0};

    std::function<void(uint32_t, double)> editCallback;

#if PT_VST3_X11
    Display* display = nullptr;
    Window   window  = 0;
    Atom     wmDelete = 0;
    IPtr<IPlugView> view;
#endif
};

namespace {

void push_ui_param(Vst3Plugin::Impl& im, uint32_t id, double value) {
    const uint32_t w = im.ringWrite.load(std::memory_order_relaxed);
    const uint32_t r = im.ringRead.load(std::memory_order_acquire);
    if (w - r >= kRingSize) return;   // nobody draining: drop rather than overwrite unread edits
    im.ring[w & (kRingSize - 1)] = {id, value};
    im.ringWrite.store(w + 1, std::memory_order_release);
}

void store_param_value(Vst3Plugin::Impl& im, uint32_t id, double value) {
    for (auto& p : im.params)
        if (p.id == id) { p.store(value); return; }
}

}  // namespace

Vst3Plugin::Vst3Plugin() = default;

Vst3Plugin::~Vst3Plugin() {
    if (!impl_) return;
    Impl& im = *impl_;
    closeEditor();
    if (im.processor) im.processor->setProcessing(false);
    if (im.component) {
        im.component->setActive(false);
        im.component->terminate();
    }
    if (im.controller) im.controller->terminate();
    im.eventList   = nullptr;
    im.paramChanges = nullptr;
    im.handler     = nullptr;
    im.processor   = nullptr;
    im.controller  = nullptr;
    im.component   = nullptr;
    im.provider    = nullptr;
    im.module.reset();
    delete impl_;
    impl_ = nullptr;
}

Vst3Plugin* Vst3Plugin::create(const std::string& bundlePath, const std::string& classIdHex,
                              const std::string& stateHex, const uint32_t* paramIds,
                              const uint64_t* paramValues, int paramCount, std::string& error,
                              double sampleRate, int maxBlockFrames) {
    shared_host_app();

    std::unique_ptr<Vst3Plugin> p(new Vst3Plugin());
    p->impl_ = new Impl();
    Impl& im = *p->impl_;
    im.path        = bundlePath;
    im.sampleRate  = sampleRate > 0.0 ? sampleRate : 48000.0;
    im.maxBlock    = maxBlockFrames > 0 ? maxBlockFrames : 256;

    std::string moduleError;
    im.module = VST3::Hosting::Module::create(bundlePath, moduleError);
    if (!im.module) { error = "cannot load module: " + moduleError; return nullptr; }

    const auto factory = im.module->getFactory();
    VST3::Hosting::ClassInfo selected;
    bool found = false;
    for (const auto& ci : factory.classInfos()) {
        if (ci.category() != kVstAudioEffectClass) continue;
        if (!classIdHex.empty() && tuid_hex(ci.ID().data()) != classIdHex) continue;
        selected = ci;
        found = true;
        break;
    }
    if (!found) { error = "no audio module class"; return nullptr; }
    im.name    = selected.name();
    im.classId = tuid_hex(selected.ID().data());

    im.provider = owned(new PlugProvider(factory, selected, true));
    if (!im.provider->initialize()) { error = "the plug-in failed to initialize"; return nullptr; }
    im.component  = im.provider->getComponentPtr();
    im.controller = im.provider->getControllerPtr();
    if (!im.component || !im.controller) { error = "the plug-in has no component or controller"; return nullptr; }

    im.handler = owned(new ComponentHandler([&im](uint32_t id, double value) {
        store_param_value(im, id, value);
        push_ui_param(im, id, value);
        if (im.editCallback) im.editCallback(id, value);
    }));
    im.controller->setComponentHandler(im.handler);

    // The saved state first, so the parameter list is the one the song was made with.
    if (!stateHex.empty()) {
        std::string raw = songcore::bytes_from_hex(stateHex);
        MemoryStream stream(raw.data(), raw.size());
        if (im.component->setState(&stream) == kResultTrue) {
            int64 seekResult = 0;
            stream.seek(0, IBStream::kIBSeekSet, &seekResult);;
            im.controller->setComponentState(&stream);
        }
    }

    const int32 count = im.controller->getParameterCount();
    for (int32 i = 0; i < count; ++i) {
        ParameterInfo info{};
        if (im.controller->getParameterInfo(i, info) != kResultTrue) continue;
        // In place: ParamInfo holds an atomic, so it is not movable.
        im.params.emplace_back();
        ParamInfo& pi          = im.params.back();
        pi.id                  = static_cast<uint32_t>(info.id);
        pi.title               = VST3::StringConvert::convert(info.title);
        pi.units               = VST3::StringConvert::convert(info.units);
        pi.stepCount           = info.stepCount;
        pi.flags               = static_cast<uint32_t>(info.flags);
        pi.defaultNormalized   = static_cast<double>(info.defaultNormalizedValue);
        pi.store(static_cast<double>(im.controller->getParamNormalized(info.id)));
    }

    // The song's saved values over the state's, each also delivered to the processor at the first block.
    for (int i = 0; i < paramCount; ++i) {
        const uint32_t id  = paramIds ? paramIds[i] : 0;
        const double value = vst3_double_from_bits(paramValues ? paramValues[i] : 0);
        im.controller->setParamNormalized(id, value);
        store_param_value(im, id, value);
        push_ui_param(im, id, value);
    }

    // ── buses: the main audio output and the event input an instrument plays from ──
    if (im.component->getBusCount(kAudio, kOutput) > 0) {
        im.component->activateBus(kAudio, kOutput, 0, true);
        BusInfo bi{};
        if (im.component->getBusInfo(kAudio, kOutput, 0, bi) == kResultTrue)
            im.outChannels = bi.channelCount < 1 ? 1 : (bi.channelCount > 2 ? 2 : bi.channelCount);
    }
    if (im.component->getBusCount(kEvent, kInput) > 0)
        im.component->activateBus(kEvent, kInput, 0, true);

    FUnknownPtr<IAudioProcessor> processor(im.component);
    if (!processor) { error = "the plug-in has no audio processor"; return nullptr; }
    im.processor = processor;

    SpeakerArrangement outArrangement = SpeakerArr::kStereo;
    if (im.outChannels == 1) outArrangement = SpeakerArr::kMono;
    im.processor->setBusArrangements(nullptr, 0, &outArrangement, 1);

    ProcessSetup setup{};
    setup.processMode        = kRealtime;
    setup.symbolicSampleSize = kSample32;
    setup.sampleRate         = im.sampleRate;
    setup.maxSamplesPerBlock = im.maxBlock;
    if (im.processor->setupProcessing(setup) != kResultTrue) {
        error = "setupProcessing failed";
        return nullptr;
    }
    if (im.component->setActive(true) != kResultTrue) { error = "the plug-in would not activate"; return nullptr; }
    im.processor->setProcessing(true);

    im.eventList    = owned(new EventList(Impl::MAX_QUEUED));
    im.paramChanges = owned(new ParameterChanges(std::max<int32>(8, count)));

    Vst3Plugin* out = p.release();
    return out;
}

int Vst3Plugin::paramCount() const { return impl_ ? static_cast<int>(impl_->params.size()) : 0; }

const Vst3Plugin::ParamInfo& Vst3Plugin::param(int index) const {
    static const ParamInfo none;
    if (!impl_ || index < 0 || index >= static_cast<int>(impl_->params.size())) return none;
    return impl_->params[static_cast<size_t>(index)];
}

int Vst3Plugin::paramIndexById(uint32_t id) const {
    if (!impl_) return -1;
    const int n = static_cast<int>(impl_->params.size());
    for (int i = 0; i < n; ++i) if (impl_->params[static_cast<size_t>(i)].id == id) return i;
    return -1;
}

double Vst3Plugin::paramValue(uint32_t id) const {
    const int i = paramIndexById(id);
    return i < 0 ? 0.0 : impl_->params[static_cast<size_t>(i)].value();
}

std::string Vst3Plugin::paramDisplay(int index) const {
    if (!impl_ || index < 0 || index >= static_cast<int>(impl_->params.size())) return {};
    Impl& im = *impl_;
    const ParamInfo& p = im.params[static_cast<size_t>(index)];
    String128 text{};
    if (im.controller->getParamStringByValue(p.id, static_cast<ParamValue>(p.value()), text) != kResultTrue)
        return {};
    return VST3::StringConvert::convert(text);
}

void Vst3Plugin::setParam(uint32_t id, double normalized) {
    if (!impl_) return;
    normalized = std::clamp(normalized, 0.0, 1.0);
    impl_->controller->setParamNormalized(id, normalized);
    queueParam(id, normalized);
}

void Vst3Plugin::queueParam(uint32_t id, double normalized) {
    if (!impl_) return;
    normalized = std::clamp(normalized, 0.0, 1.0);
    store_param_value(*impl_, id, normalized);
    push_ui_param(*impl_, id, normalized);
}

std::string Vst3Plugin::componentStateHex() const {
    if (!impl_) return {};
    MemoryStream stream;
    if (impl_->component->getState(&stream) != kResultTrue) return {};
    return songcore::hex_bytes(std::string(static_cast<const char*>(stream.getData()),
                                 static_cast<size_t>(stream.getSize())));
}

void Vst3Plugin::setEditCallback(std::function<void(uint32_t, double)> cb) {
    if (impl_) impl_->editCallback = std::move(cb);
}

const std::string& Vst3Plugin::name() const {
    static const std::string empty;
    return impl_ ? impl_->name : empty;
}

// ─── audio thread ───────────────────────────────────────────────────────────────────────────────

void Vst3Plugin::noteOn(int trackId, int pitch, int velocity, int offset) {
    if (!impl_) return;
    Impl& im = *impl_;
    if (im.queuedCount >= Impl::MAX_QUEUED || im.activeCount >= Impl::MAX_ACTIVE) return;
    const int32_t noteId = im.nextNoteId;
    im.nextNoteId = (im.nextNoteId >= 0x7FFFFFFF) ? 1 : im.nextNoteId + 1;
    im.queued[im.queuedCount++] = {offset, Event::kNoteOnEvent, noteId, pitch,
                                  static_cast<float>(std::clamp(velocity, 1, 127)) / 127.0f};
    im.active[im.activeCount++] = {trackId, pitch, noteId};
    im.tailBlocks = Impl::TAIL_BLOCKS;
}

void Vst3Plugin::noteOffTrack(int trackId, int offset) {
    if (!impl_) return;
    Impl& im = *impl_;
    int dst = 0;
    for (int i = 0; i < im.activeCount; ++i) {
        const Impl::ActiveNote& note = im.active[i];
        if (note.track != trackId) { im.active[dst++] = note; continue; }
        // A full event list keeps the entry: a later kill retries rather than leaving it stuck.
        if (im.queuedCount < Impl::MAX_QUEUED)
            im.queued[im.queuedCount++] = {offset, Event::kNoteOffEvent, note.noteId, note.pitch, 0.0f};
        else
            im.active[dst++] = note;
    }
    im.activeCount = dst;
}

void Vst3Plugin::allNotesOff(int offset) {
    if (!impl_) return;
    Impl& im = *impl_;
    int dst = 0;
    for (int i = 0; i < im.activeCount; ++i) {
        const Impl::ActiveNote& note = im.active[i];
        if (im.queuedCount < Impl::MAX_QUEUED)
            im.queued[im.queuedCount++] = {offset, Event::kNoteOffEvent, note.noteId, note.pitch, 0.0f};
        else
            im.active[dst++] = note;
    }
    im.activeCount = dst;
}

void Vst3Plugin::pushParam(uint32_t id, double normalized, int offset) {
    if (!impl_) return;
    Impl& im = *impl_;
    if (im.rtEditCount >= Impl::MAX_RT_EDITS) return;
    im.rtEdits[im.rtEditCount++] = {id, std::clamp(normalized, 0.0, 1.0), offset};
}

void Vst3Plugin::process(float* outL, float* outR, int frames, double sampleRate, double tempo,
                         int64_t projectSamples) {
    if (!impl_ || frames <= 0) return;
    Impl& im = *impl_;
    frames = std::min(frames, im.maxBlock);

    // ── MIDI events, in dispatch order ──
    im.eventList->clear();
    for (int i = 0; i < im.queuedCount; ++i) {
        const Impl::QueuedEvent& q = im.queued[i];
        Event ev{};
        ev.busIndex     = 0;
        ev.sampleOffset = std::clamp<int32_t>(q.offset, 0, frames - 1);
        ev.ppqPosition  = 0.0;
        ev.flags        = Event::kIsLive;
        ev.type         = static_cast<uint16>(q.type);
        if (q.type == Event::kNoteOnEvent) {
            ev.noteOn.pitch    = static_cast<int16>(q.pitch);
            ev.noteOn.velocity = q.velocity;
            ev.noteOn.noteId   = q.noteId;
            ev.noteOn.length   = 0;
            ev.noteOn.tuning   = 0.0f;
        } else {
            ev.noteOff.pitch    = static_cast<int16>(q.pitch);
            ev.noteOff.velocity = 0.0f;
            ev.noteOff.noteId   = q.noteId;
        }
        im.eventList->addEvent(ev);
    }
    im.queuedCount = 0;

    // ── parameter changes: UI ring, then automation; one point per queue, offset kept ──
    im.paramChanges->clearQueue();
    const auto add_point = [&im, frames](uint32_t id, double value, int32_t offset) {
        int32 index = -1;
        if (auto* queue = im.paramChanges->addParameterData(id, index)) {
            if (queue->getPointCount() >= 4) return;   // the queue's reserved points; never grow on the audio thread
            int32 point = -1;
            queue->addPoint(std::clamp<int32_t>(offset, 0, frames - 1), value, point);
        }
    };
    uint32_t read = im.ringRead.load(std::memory_order_relaxed);
    const uint32_t write = im.ringWrite.load(std::memory_order_acquire);
    while (read != write) {
        const Impl::UiEdit& e = im.ring[read & (kRingSize - 1)];
        add_point(e.id, e.value, 0);
        ++read;
    }
    im.ringRead.store(read, std::memory_order_release);
    for (int i = 0; i < im.rtEditCount; ++i) {
        const Impl::RtEdit& e = im.rtEdits[i];
        add_point(e.id, e.value, e.offset);
        store_param_value(im, e.id, e.value);
    }
    im.rtEditCount = 0;

    // ── the context: a plug-in's arpeggiators and tempo-synced LFOs read it ──
    ProcessContext& ctx = im.context;
    ctx.state = ProcessContext::kPlaying | ProcessContext::kProjectTimeMusicValid |
                ProcessContext::kTempoValid | ProcessContext::kTimeSigValid |
                ProcessContext::kContTimeValid;
    ctx.sampleRate          = sampleRate;
    ctx.projectTimeSamples  = projectSamples;
    ctx.continousTimeSamples = projectSamples;
    ctx.tempo               = tempo;
    ctx.timeSigNumerator    = 4;
    ctx.timeSigDenominator  = 4;
    ctx.projectTimeMusic    = tempo > 0.0 ? (static_cast<double>(projectSamples) * tempo) / (sampleRate * 60.0) : 0.0;

    float* channels[2] = {outL, outR};
    AudioBusBuffers out{};
    out.numChannels       = im.outChannels;
    out.silenceFlags      = 0;
    out.channelBuffers32  = channels;

    ProcessData data{};
    data.processMode              = kRealtime;
    data.symbolicSampleSize       = kSample32;
    data.numSamples               = frames;
    data.processContext          = &ctx;
    data.numInputs                = 0;
    data.inputs                   = nullptr;
    data.numOutputs               = 1;
    data.outputs                  = &out;
    data.inputEvents              = im.eventList;
    data.outputEvents             = nullptr;
    data.inputParameterChanges    = im.paramChanges;
    data.outputParameterChanges   = nullptr;

    im.processor->process(data);

    // A mono plug-in wrote the left buffer only; the instrument is heard centred.
    if (im.outChannels == 1)
        for (int i = 0; i < frames; ++i) outR[i] = outL[i];

    // Keep running while a note is held; then for a while, so a release or a reverb rings out.
    if (im.activeCount > 0) im.tailBlocks = Impl::TAIL_BLOCKS;
    else if (im.tailBlocks > 0) --im.tailBlocks;
}

bool Vst3Plugin::needsProcess() const {
    if (!impl_) return false;
    return impl_->activeCount > 0 || impl_->tailBlocks > 0 || impl_->queuedCount > 0;
}

// ─── the editor window ─────────────────────────────────────────────────────────────────────────

bool Vst3Plugin::openEditor() {
#if PT_VST3_X11
    Impl& im = *impl_;
    if (im.view) return true;
    IPlugView* raw = im.controller->createView(ViewType::kEditor);
    if (!raw) return false;
    im.view = raw;
    if (im.view->isPlatformTypeSupported(kPlatformTypeX11EmbedWindowID) != kResultTrue) {
        im.view = nullptr;
        return false;
    }
    ViewRect rect(0, 0, 400, 300);
    im.view->getSize(&rect);
    const int width  = rect.getWidth()  > 0 ? rect.getWidth()  : 400;
    const int height = rect.getHeight() > 0 ? rect.getHeight() : 300;

    static const bool x11Threads = [] { XInitThreads(); return true; }();
    (void)x11Threads;
    im.display = XOpenDisplay(nullptr);
    if (!im.display) { im.view = nullptr; return false; }
    const int screen = DefaultScreen(im.display);
    XSetWindowAttributes attr{};
    attr.background_pixel = BlackPixel(im.display, screen);
    attr.border_pixel     = WhitePixel(im.display, screen);
    attr.event_mask       = ExposureMask | StructureNotifyMask | SubstructureNotifyMask |
                            FocusChangeMask;
    im.window = XCreateWindow(im.display, DefaultRootWindow(im.display), 0, 0,
                             static_cast<unsigned>(width), static_cast<unsigned>(height), 0,
                             DefaultDepth(im.display, screen), InputOutput,
                             DefaultVisual(im.display, screen),
                             CWBackPixel | CWBorderPixel | CWEventMask, &attr);
    if (!im.window) {
        XCloseDisplay(im.display);
        im.display = nullptr;
        im.view = nullptr;
        return false;
    }
    // The XEmbed handshake: the parent advertises the protocol version and that it is mapped. Some
    // views read it before attaching and misbehave without it.
    {
        const Atom xembed = XInternAtom(im.display, "_XEMBED_INFO", False);
        const long info[2] = {0 /*XEMBED_VERSION*/, 1 /*XEMBED_MAPPED*/};
        XChangeProperty(im.display, im.window, xembed, xembed, 32, PropModeReplace,
                        reinterpret_cast<const unsigned char*>(info), 2);
    }
    im.wmDelete = XInternAtom(im.display, "WM_DELETE_WINDOW", False);
    XSetWMProtocols(im.display, im.window, &im.wmDelete, 1);
    XStoreName(im.display, im.window, im.name.c_str());
    XMapWindow(im.display, im.window);
    XFlush(im.display);

    im.frame = owned(new PlugFrame([&im](int w, int h) {
        if (im.display && im.window) {
            XResizeWindow(im.display, im.window, static_cast<unsigned>(w), static_cast<unsigned>(h));
            XFlush(im.display);
        }
    }));
    im.view->setFrame(im.frame);
    if (im.view->attached(reinterpret_cast<void*>(im.window),
                         kPlatformTypeX11EmbedWindowID) != kResultTrue) {
        im.view->setFrame(nullptr);
        im.frame = nullptr;
        im.view  = nullptr;
        XDestroyWindow(im.display, im.window);
        XCloseDisplay(im.display);
        im.display = nullptr;
        im.window  = 0;
        return false;
    }
    return true;
#else
    return false;
#endif
}

void Vst3Plugin::closeEditor() {
#if PT_VST3_X11
    if (!impl_) return;
    Impl& im = *impl_;
    if (im.view) {
        im.view->removed();
        im.view->setFrame(nullptr);
        im.view = nullptr;
    }
    im.frame = nullptr;
    if (im.display) {
        if (im.window) XDestroyWindow(im.display, im.window);
        XCloseDisplay(im.display);
        im.display = nullptr;
        im.window  = 0;
    }
#endif
}

bool Vst3Plugin::editorOpen() const {
#if PT_VST3_X11
    return impl_ && impl_->view;
#else
    return false;
#endif
}

void Vst3Plugin::pollEditor() {
#if PT_VST3_X11
    if (!impl_) return;
    Impl& im = *impl_;
    if (!im.view || !im.display) return;
    bool closed = false;
    while (XPending(im.display)) {
        XEvent ev;
        XNextEvent(im.display, &ev);
        if (ev.type == ClientMessage && static_cast<Atom>(ev.xclient.data.l[0]) == im.wmDelete) closed = true;
        if (ev.type == DestroyNotify) closed = true;
    }
    if (closed) closeEditor();
#endif
}

#else  // !PT_VST3

// The stub build: the same interface, and nothing to host. A handheld or an Android build links this.

Vst3Plugin::Vst3Plugin() = default;
Vst3Plugin::~Vst3Plugin() = default;

Vst3Plugin* Vst3Plugin::create(const std::string&, const std::string&, const std::string&,
                              const uint32_t*, const uint64_t*, int, std::string& error,
                              double, int) {
    error = "this build has no VST3 support";
    return nullptr;
}

int Vst3Plugin::paramCount() const { return 0; }

const Vst3Plugin::ParamInfo& Vst3Plugin::param(int) const {
    static const ParamInfo none;
    return none;
}

int Vst3Plugin::paramIndexById(uint32_t) const { return -1; }
double Vst3Plugin::paramValue(uint32_t) const { return 0.0; }
std::string Vst3Plugin::paramDisplay(int) const { return {}; }
void Vst3Plugin::setParam(uint32_t, double) {}
void Vst3Plugin::queueParam(uint32_t, double) {}
std::string Vst3Plugin::componentStateHex() const { return {}; }
bool Vst3Plugin::openEditor() { return false; }
void Vst3Plugin::closeEditor() {}
bool Vst3Plugin::editorOpen() const { return false; }
void Vst3Plugin::pollEditor() {}
void Vst3Plugin::setEditCallback(std::function<void(uint32_t, double)>) {}
void Vst3Plugin::noteOn(int, int, int, int) {}
void Vst3Plugin::noteOffTrack(int, int) {}
void Vst3Plugin::allNotesOff(int) {}
void Vst3Plugin::pushParam(uint32_t, double, int) {}
void Vst3Plugin::process(float*, float*, int, double, double, int64_t) {}
bool Vst3Plugin::needsProcess() const { return false; }
const std::string& Vst3Plugin::name() const {
    static const std::string empty;
    return empty;
}

#endif  // PT_VST3
