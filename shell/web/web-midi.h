#pragma once

#include "midi/midi-in-base.h"
#include "midi/midi-out-base.h"

namespace ptshell {

class WebMidiIn final : public MidiInBase {
  public:
    int device_count() override;
    std::string device_name(int index) override;
    bool open(int index) override;
    void close() override;
    bool is_open() const override;
    bool polled() const override { return true; }
    void pump() override;
};

class WebMidiOut final : public MidiOutBase {
  public:
    ~WebMidiOut() override { close(); }
    int device_count() override;
    std::string device_name(int index) override;
    bool open(int index) override;
    void close() override;
    bool is_open() const override;
    void send(const uint8_t* data, int len) override;
};

}  // namespace ptshell
