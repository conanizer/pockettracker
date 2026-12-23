#include "sdl/sdl-audio-engine.h"

#include "audio-engine.h"
#include "console/audio-profile.h"
#include "console/latency-probe.h"

#include <cstdarg>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cstring>

#if defined(__linux__) && !defined(__ANDROID__)
#include "linux/alsa-route.h"
#endif
#if defined(__linux__) && defined(PT_HANDHELD)
#include <pthread.h>
#include <sched.h>
#include <unistd.h>
#endif

namespace {

// Frames per callback, 512 @ 48 kHz ≈ 10.7 ms — a latency choice; the engine chunks to its sub-block.
// ⚠️ A request: WASAPI and an ALSA dmix answer with their own period; only the size read back counts.
constexpr int FRAMES_PER_CALLBACK = 512;

// Asked where the route honours a small buffer (`choose_linux_route`); 256 holds on a handheld's chip,
// 128 and 64 do not.
constexpr int SMALL_FRAMES = 256;

// Every platform opens at the engine's one rate; SDL converts where the device runs another.
constexpr int PREFERRED_RATE = AudioEngine::SAMPLE_RATE;

// An open that keeps failing is retried every 500 ms for as long as there is no device: it says
// what it tried and why it failed once, not on every try.
void say(bool quiet, const char* fmt, ...) {
    if (quiet) return;
    va_list args;
    va_start(args, fmt);
    std::vprintf(fmt, args);
    va_end(args);
}

// Printed on the boot line, so a reading stays attributable.
enum class RateSource { FIXED, ENV, PINNED };

const char* rate_source_text(RateSource s) {
    switch (s) {
        case RateSource::ENV:    return "env";
        case RateSource::PINNED: return "the engine's, kept";
        case RateSource::FIXED:  break;
    }
    return "fixed";
}

// POCKETTRACKER_AUDIO_FRAMES (a sweep aid) or the default, rounded down to a power of two in
// 32..8192. A bad value is refused on stderr — garbage looks like a device that ignored it.
int requested_frames() {
    const char* v = std::getenv("POCKETTRACKER_AUDIO_FRAMES");
    if (v == nullptr || *v == '\0') return FRAMES_PER_CALLBACK;

    const long n = std::strtol(v, nullptr, 10);
    if (n < 32 || n > 8192) {
        std::fprintf(stderr, "POCKETTRACKER_AUDIO_FRAMES=%s out of range (32..8192), using %d\n", v,
                     FRAMES_PER_CALLBACK);
        return FRAMES_PER_CALLBACK;
    }
    int pow2 = 32;
    while (pow2 * 2 <= int(n)) pow2 *= 2;
    return pow2;
}

// The rate to ask for: POCKETTRACKER_AUDIO_RATE (another rate on purpose, to measure it), else the
// engine's.
int requested_rate(RateSource& source) {
    if (const char* v = std::getenv("POCKETTRACKER_AUDIO_RATE"); v != nullptr && *v != '\0') {
        const long n = std::strtol(v, nullptr, 10);
        if (n >= 8000 && n <= 192000) {
            source = RateSource::ENV;
            return int(n);
        }
        std::fprintf(stderr, "POCKETTRACKER_AUDIO_RATE=%s out of range (8000..192000), ignoring\n", v);
    }

    source = RateSource::FIXED;
    return PREFERRED_RATE;
}

#if defined(__linux__) && !defined(__ANDROID__)
// Device and buffer size from what stands between the app and the chip (alsa-route.h): a sound server
// gets the small size; a plain ALSA mixer chain is opened at its chip directly, on a handheld build
// only (that open is exclusive); anything else is left alone. AUDIODEV or AUDIO_FRAMES win.
void choose_linux_route(int& frames, bool quiet) {
    const bool framesPinned = std::getenv("POCKETTRACKER_AUDIO_FRAMES") != nullptr;
    if (const char* dev = std::getenv("AUDIODEV")) {
        say(quiet, "audio:   route: AUDIODEV=%s given, not inspected\n", dev);
        return;
    }

    const char* driver = SDL_GetCurrentAudioDriver();
    if (driver && (std::strcmp(driver, "pipewire") == 0 || std::strcmp(driver, "pulseaudio") == 0)) {
        if (!framesPinned) frames = SMALL_FRAMES;
        say(quiet, "audio:   route: SDL talks to %s itself - a sound server, asking %d frames\n", driver,
            frames);
        return;
    }
    if (!driver || std::strcmp(driver, "alsa") != 0) return;

    const ptshell::DefaultRoute r = ptshell::inspect_default_route();
    switch (r.route) {
        case ptshell::AlsaRoute::DIRECT:
#ifdef PT_HANDHELD
            setenv("AUDIODEV", r.hw.c_str(), 1);
            if (!framesPinned) frames = SMALL_FRAMES;
            say(quiet, "audio:   route: %s - opening %s directly, asking %d frames\n", r.chain.c_str(),
                        r.hw.c_str(), frames);
#else
            say(quiet, "audio:   route: %s - left shared (not a handheld build)\n", r.chain.c_str());
#endif
            break;
        case ptshell::AlsaRoute::SERVER:
            if (!framesPinned) frames = SMALL_FRAMES;
            say(quiet, "audio:   route: %s - a sound server, asking %d frames\n", r.chain.c_str(), frames);
            break;
        case ptshell::AlsaRoute::LEAVE:
            say(quiet, "audio:   route: %s - left as is\n", r.chain.c_str());
            break;
    }
}
#endif

#if defined(__linux__) && defined(PT_HANDHELD)
// SCHED_FIFO for the audio thread, so a busy thread cannot delay its wake-up (with 2 × 256 frames
// ~5 ms is the whole margin). ⚠️ Not SDL's realtime hint: it goes through rtkit, which a handheld CFW
// lacks, and on failure leaves the thread worse off. A port runs as root. Priority 10: above ordinary
// threads, below the kernel's interrupt threads (50), which must run to wake this one.
void raise_audio_thread_priority() {
    sched_param p{};
    p.sched_priority = 10;
    const int err = pthread_setschedparam(pthread_self(), SCHED_FIFO, &p);
    if (err == 0) std::printf("audio:   callback thread on SCHED_FIFO %d\n", p.sched_priority);
    else std::printf("audio:   callback thread left as SDL set it (SCHED_FIFO refused: %s)\n", std::strerror(err));
    std::fflush(stdout);
}

// The first USB sound card that can play, from /proc (memory, not the SD card). ⚠️ A USB MIDI keyboard
// is a USB-Audio card too, with no playback device: hence the pcmNp check.
struct UsbCard {
    std::string id;     // ALSA's card id, stable across a replug where the index is not
    int         pcm = -1;
    std::string name;
};

UsbCard find_usb_playback_card() {
    UsbCard     card;
    std::FILE*  f = std::fopen("/proc/asound/cards", "r");
    if (f == nullptr) return card;
    static const char USB[] = "]: USB-Audio - ";
    char line[256];
    while (card.id.empty() && std::fgets(line, sizeof line, f) != nullptr) {
        int  index = -1;
        char id[64] = {};
        const char* usb = std::strstr(line, USB);
        if (usb == nullptr || std::sscanf(line, " %d [%63[^] ]", &index, id) != 2) continue;
        for (int dev = 0; dev < 8; ++dev) {
            char path[64];
            std::snprintf(path, sizeof path, "/proc/asound/card%d/pcm%dp", index, dev);
            if (access(path, F_OK) != 0) continue;
            card.id   = id;
            card.pcm  = dev;
            card.name = usb + sizeof USB - 1;
            while (!card.name.empty() && (card.name.back() == '\n' || card.name.back() == ' '))
                card.name.pop_back();
            break;
        }
    }
    std::fclose(f);
    return card;
}
#endif

}  // namespace

// The rate before any device opens is the one it will be asked for (SDL converts whatever the device
// runs), so the app can start without one.
SdlAudioEngine::SdlAudioEngine(AudioEngine* core) : core_(core) {
    RateSource source;
    sampleRate_ = requested_rate(source);
    if (core_) core_->setDeviceSampleRate(sampleRate_);
#if defined(__linux__) && defined(PT_HANDHELD)
    audiodevGiven_ = std::getenv("AUDIODEV") != nullptr;
#endif
}

SdlAudioEngine::~SdlAudioEngine() { closeStream(); }

void SDLCALL SdlAudioEngine::audioCallback(void* userdata, Uint8* out, int lenBytes) {
    auto* self = static_cast<SdlAudioEngine*>(userdata);

#if defined(__linux__) && defined(PT_HANDHELD)
    // Per thread: a reopened device (a USB card coming or going) runs a new one.
    static thread_local bool priorityRaised = false;
    if (!priorityRaised) {
        priorityRaised = true;
        raise_audio_thread_priority();
    }
#endif

    const int numFrames = lenBytes / int(sizeof(float)) / self->channels_;

    // ⚠️ `numFrames`, the size the device chose. Relaxed atomics only; off unless POCKETTRACKER_LATENCY=1.
    latency::audio_callback(numFrames, self->sampleRate_);

    // processLiveBlock clears the buffer (SDL's is not zeroed), sets flush-to-zero and chunks.
    const bool     profile = audio_profile::enabled();
    const uint64_t startNs = profile ? latency::now_ns() : 0;
    self->core_->processLiveBlock(reinterpret_cast<float*>(out), numFrames, self->channels_,
                                  float(self->sampleRate_));
    if (profile) audio_profile::block(startNs, latency::now_ns(), numFrames, self->sampleRate_);
}

bool SdlAudioEngine::openStream() {
    const bool quiet = lastOpenFailed_;
    lastOpenFailed_  = true;   // until the open below succeeds

    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
        say(quiet, "SDL_InitSubSystem(AUDIO) failed: %s\n", SDL_GetError());
        return false;
    }

    int askedFrames = requested_frames();
#if defined(__linux__) && defined(PT_HANDHELD)
    aim_at_usb_card(quiet);
#endif
#if defined(__linux__) && !defined(__ANDROID__)
    choose_linux_route(askedFrames, quiet);
#endif
    RateSource rateSource  = RateSource::FIXED;
    const int  askedRate   = pinnedRate_ > 0 ? pinnedRate_ : requested_rate(rateSource);
    if (pinnedRate_ > 0) rateSource = RateSource::PINNED;

    SDL_AudioSpec want{};
    want.freq     = askedRate;
    want.format   = AUDIO_F32SYS;
    want.channels = 2;
    want.samples  = Uint16(askedFrames);
    want.callback = &SdlAudioEngine::audioCallback;
    want.userdata = this;

    SDL_AudioSpec got{};

    // The device may pick the buffer size, nothing else: SDL converts the rate where the device runs
    // another, and format and channels must match or the open is refused below.
    const int allow = SDL_AUDIO_ALLOW_SAMPLES_CHANGE;
    device_ = SDL_OpenAudioDevice(nullptr, 0, &want, &got, allow);

#ifndef _WIN32
    // An `hw:` AUDIODEV is exclusive: if something else holds the chip, play through the default
    // device instead. SDL reads AUDIODEV at open time.
    if (device_ == 0 && std::getenv("AUDIODEV") != nullptr) {
        std::fprintf(stderr, "audio:   AUDIODEV=%s failed (%s), trying the default device\n",
                     std::getenv("AUDIODEV"), SDL_GetError());
        unsetenv("AUDIODEV");
        device_ = SDL_OpenAudioDevice(nullptr, 0, &want, &got, allow);
    }
#endif

    if (device_ == 0) {
        say(quiet, "SDL_OpenAudioDevice failed: %s\n", SDL_GetError());
        return false;
    }
    if (got.format != AUDIO_F32SYS || got.channels != 2) {
        std::fprintf(stderr, "audio device is not stereo float32 (format=0x%04X, channels=%d)\n",
                     got.format, got.channels);
        closeStream();
        return false;
    }

    // Before the unpause: the device opens paused, so no race on these fields.
    sampleRate_   = got.freq;
    channels_     = got.channels;
    bufferFrames_ = got.samples;  // ⚠️ the size the device chose

    if (core_) core_->setDeviceSampleRate(sampleRate_);

    SDL_PauseAudioDevice(device_, 0);
    lastOpenFailed_ = false;

#if defined(__linux__) && defined(PT_HANDHELD)
    // The open above drops AUDIODEV when the card refuses, and plays the chip instead.
    const char* opened = std::getenv("AUDIODEV");
    usbPlaying_ = !usbDevice_.empty() && opened != nullptr && usbDevice_ == opened ? usbTargetName_ : "";
#endif

    // From the stored fields, so this and `outputLatency()` agree. Asked beside got: a device that
    // rounded the request vs one that ignored it.
    const char* audiodev = std::getenv("AUDIODEV");
    std::printf("audio:   %d Hz, %d ch, %d frames/callback (%.1f ms at least), asked %d Hz (%s) / %d "
                "frames, driver=%s, device=%s\n",
                sampleRate_, channels_, bufferFrames_, 1000.0 * bufferFrames_ / sampleRate_,
                askedRate, rate_source_text(rateSource), askedFrames, SDL_GetCurrentAudioDriver(),
                audiodev != nullptr ? audiodev : "default");
    return true;
}

void SdlAudioEngine::closeStream() {
    if (device_ != 0) {
        SDL_CloseAudioDevice(device_);
        device_ = 0;
    }
}

void SdlAudioEngine::resumeStream() {
    if (device_ != 0) SDL_PauseAudioDevice(device_, 0);
}

void SdlAudioEngine::setPaused(bool paused) {
    // Pausing waits for a callback in flight, so afterwards the engine has one reader: us (see header).
    if (device_ != 0) SDL_PauseAudioDevice(device_, paused ? 1 : 0);
}

#if defined(__linux__) && defined(PT_HANDHELD)
// Before each open: AUDIODEV is ours, so the last open's choice is dropped and made again. `plughw`
// converts format and channels, so a card with more than two outputs plays on its first pair.
void SdlAudioEngine::aim_at_usb_card(bool quiet) {
    nextUsbScanMs_ = SDL_GetTicks64() + 1000;
    if (audiodevGiven_) return;
    unsetenv("AUDIODEV");
    const UsbCard card = find_usb_playback_card();
    usbTarget_     = card.id;
    usbTargetName_ = card.name;
    usbDevice_.clear();
    if (card.id.empty()) return;
    usbDevice_ = "plughw:CARD=" + card.id + ",DEV=" + std::to_string(card.pcm);
    setenv("AUDIODEV", usbDevice_.c_str(), 1);
    say(quiet, "audio:   USB card %s (%s) - playing there\n", card.id.c_str(), card.name.c_str());
}

bool SdlAudioEngine::usb_card_changed() const {
    if (audiodevGiven_) return false;
    const Uint64 now = SDL_GetTicks64();
    if (now < nextUsbScanMs_) return false;
    nextUsbScanMs_ = now + 1000;
    const UsbCard card = find_usb_playback_card();
    if (card.id == usbTarget_) return false;
    std::printf("audio:   USB card %s -> %s, reopening\n", usbTarget_.empty() ? "none" : usbTarget_.c_str(),
                card.id.empty() ? "none" : card.id.c_str());
    return true;
}
#endif
