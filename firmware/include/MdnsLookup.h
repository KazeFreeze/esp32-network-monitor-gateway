#ifndef MDNS_LOOKUP_H
#define MDNS_LOOKUP_H

#include <ArduinoJson.h>
#include <stdint.h>
#include <string.h>

namespace mdns {

// Parse decimal octets strictly so an empty component, embedded NUL, or
// ambiguous leading zero cannot change the address that the caller supplied.
inline uint32_t literal(JsonString text) {
    if (text.size() < 7 || text.size() > 15) return 0;
    const char* s = text.c_str();
    uint32_t result = 0;
    size_t i = 0;
    for (int part = 0; part < 4; part++) {
        if (part && (i == text.size() || s[i++] != '.')) return 0;
        size_t start = i;
        unsigned octet = 0;
        while (i < text.size() && s[i] >= '0' && s[i] <= '9') {
            octet = octet * 10 + (s[i++] - '0');
            if (octet > 255) return 0;
        }
        if (i == start || (i - start > 1 && s[start] == '0')) return 0;
        result = (result << 8) | octet;
    }
    return i == text.size() ? result : 0;
}

class Lookup {
public:
    // Addresses and subnet mask are in host byte order.
    const char* start(JsonString text, uint32_t local, uint32_t mask, uint32_t now) {
        if (active()) return "busy";
        uint32_t addr = literal(text);
        bool privateIp = (addr >> 24) == 10 || (addr >> 20) == 0xac1 ||
                         (addr >> 16) == 0xc0a8;
        if (!privateIp || !local || !mask || (addr & mask) != (local & mask) ||
            addr == (local & mask) || addr == (local | ~mask)) return "invalid_ip";
        memcpy(original, text.c_str(), text.size());
        original[text.size()] = 0;
        target = addr;
        started = now;
        return nullptr;
    }

    bool active() const { return target != 0; }
    bool expired(uint32_t now) const { return now - started >= 1500; }
    void cancel() { target = 0; }
    uint32_t address() const { return target; }
    const char* ip() const { return original; }

private:
    uint32_t target = 0;
    uint32_t started = 0;
    char original[16];
};

inline bool reply(JsonString ip, const char* host, const char* error, char (&json)[400]) {
    JsonDocument doc;
    if (ip.isNull()) doc["ip"] = "";
    else doc["ip"] = ip;
    doc["host"] = host;
    if (error) doc["error"] = error;
    return !doc.overflowed() && serializeJson(doc, json, sizeof(json)) < sizeof(json);
}

} // namespace mdns
#endif
