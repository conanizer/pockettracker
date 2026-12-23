#ifndef POCKETTRACKER_SONGCORE_HEX_TEXT_H
#define POCKETTRACKER_SONGCORE_HEX_TEXT_H

// The file's hex text: 64-bit numbers (a parameter value is its binary64 bits) and opaque binary
// blobs (a plug-in's state). The model holds no floating point, so both round-trip exactly.

#include <cstdint>
#include <string>

namespace songcore {

inline std::string hex_u64(uint64_t v) {
    static const char* H = "0123456789ABCDEF";
    std::string s(16, '0');
    for (int i = 15; i >= 0; --i) { s[static_cast<size_t>(i)] = H[v & 0xF]; v >>= 4; }
    return s;
}

inline bool u64_from_hex(const std::string& s, uint64_t& out) {
    if (s.empty() || s.size() > 16) return false;
    uint64_t v = 0;
    for (char c : s) {
        int d;
        if      (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        else return false;
        v = (v << 4) | static_cast<uint64_t>(d);
    }
    out = v;
    return true;
}

// An opaque binary blob as hex text: exact, JSON-safe and printable.
inline std::string hex_bytes(const std::string& raw) {
    static const char* H = "0123456789ABCDEF";
    std::string s;
    s.reserve(raw.size() * 2);
    for (unsigned char c : raw) { s += H[c >> 4]; s += H[c & 15]; }
    return s;
}

inline std::string bytes_from_hex(const std::string& hex) {
    std::string s;
    s.reserve(hex.size() / 2);
    for (size_t i = 0; i + 1 < hex.size(); i += 2) {
        uint64_t b = 0;
        if (!u64_from_hex(hex.substr(i, 2), b)) break;
        s.push_back(static_cast<char>(b));
    }
    return s;
}

}  // namespace songcore

#endif  // POCKETTRACKER_SONGCORE_HEX_TEXT_H
