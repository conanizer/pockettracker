#include "web/web-midi.h"
#include <emscripten.h>

namespace ptshell {
namespace {
enum Direction { Input, Output };

EM_JS(int, count_ports, (int side), {
    return Module.webMidi.ports(side).length;
});
EM_JS(void, port_name, (int side, int index, char* dest, int capacity), {
    stringToUTF8(Module.webMidi.name(side, index), dest, capacity);
});
EM_JS(int, connect_port, (int side, int index), {
    return Module.webMidi.connect(side, index);
});
EM_JS(int, connected, (int side), {
    return Module.webMidi.connected(side);
});
EM_JS(void, disconnect_port, (int side), {
    Module.webMidi.disconnect(side);
});
EM_JS(int, read_bytes, (uint8_t* dest, int capacity), {
    return Module.webMidi.read(HEAPU8.subarray(dest, dest + capacity));
});
EM_JS(int, write_bytes, (const uint8_t* data, int len), {
    return Module.webMidi.send(Array.from(HEAPU8.subarray(data, data + len)));
});

std::string name(Direction side, int index) {
    char text[512]{};
    port_name(side, index, text, sizeof text);
    return text;
}
}  // namespace

int WebMidiIn::device_count() { return count_ports(Input); }
std::string WebMidiIn::device_name(int index) { return name(Input, index); }
bool WebMidiIn::is_open() const { return openIndex_ >= 0 && connected(Input); }
bool WebMidiIn::open(int index) {
    close();
    if (!connect_port(Input, index)) return false;
    openIndex_ = index;
    return true;
}
void WebMidiIn::close() {
    if (openIndex_ >= 0) disconnect_port(Input);
    openIndex_ = -1;
}
void WebMidiIn::pump() {
    if (openIndex_ < 0) return;
    uint8_t data[4096];
    const int n = read_bytes(data, sizeof data);
    if (n > 0) deliver(data, n);
}

int WebMidiOut::device_count() { return count_ports(Output); }
std::string WebMidiOut::device_name(int index) { return name(Output, index); }
bool WebMidiOut::is_open() const { return openIndex_ >= 0 && connected(Output); }
bool WebMidiOut::open(int index) {
    close();
    if (!connect_port(Output, index)) return false;
    openIndex_ = index;
    return true;
}
void WebMidiOut::close() {
    if (is_open()) panic_all_channels();
    if (openIndex_ >= 0) disconnect_port(Output);
    openIndex_ = -1;
}
void WebMidiOut::send(const uint8_t* data, int len) {
    const bool rejected = !is_open() || !write_bytes(data, len);
    if (rejected) ++errors_;
    trace_message(data, len, rejected);
}
}  // namespace ptshell
