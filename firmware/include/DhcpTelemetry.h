#ifndef DHCP_TELEMETRY_H
#define DHCP_TELEMETRY_H

#include <ArduinoJson.h>
#include "DhcpPacket.h"

namespace dhcp {

inline bool encode(const Request& r, char (&json)[400]) {
    char mac[18];
    snprintf(mac, sizeof(mac), "%02X:%02X:%02X:%02X:%02X:%02X",
             r.mac[0], r.mac[1], r.mac[2], r.mac[3], r.mac[4], r.mac[5]);
    JsonDocument doc;
    doc["mac"] = mac;
    doc["type"] = r.type == 1 ? "discover" : "request";
    if (r.hn[0]) doc["hn"] = r.hn;
    if (r.vc[0]) doc["vc"] = r.vc;
    if (r.prl[0]) doc["prl"] = r.prl;
    if (r.rip[0]) doc["rip"] = r.rip;

    // Quotes and backslashes can expand a full report to 412 bytes. Shorten
    // only the vendor class in that case, preserving the hostname and PRL.
    size_t bytes = measureJson(doc);
    if (bytes >= sizeof(json)) {
        size_t len = strlen(r.vc);
        while (bytes >= sizeof(json) && len) {
            char c = r.vc[--len];
            bytes -= (c == '"' || c == '\\') ? 2 : 1;
        }
        doc["vc"] = JsonString(r.vc, len);
    }
    return !doc.overflowed() && serializeJson(doc, json, sizeof(json)) < sizeof(json);
}

class Recent {
public:
    bool due(const uint8_t* mac, const char* json, uint32_t now) const {
        for (const auto& entry : entries) {
            if (entry.used && !memcmp(mac, entry.mac, 6))
                return now - entry.sent >= 600000 || entry.digest != digest(json);
        }
        return true;
    }

    void record(const uint8_t* mac, const char* json, uint32_t now) {
        Entry* slot = &entries[0];
        for (auto& entry : entries) {
            if (!entry.used || !memcmp(mac, entry.mac, 6)) {
                slot = &entry;
                break;
            }
            if (now - entry.sent > now - slot->sent) slot = &entry;
        }
        memcpy(slot->mac, mac, 6);
        slot->used = true;
        slot->sent = now;
        slot->digest = digest(json);
    }

private:
    struct Entry {
        uint8_t mac[6];
        bool used;
        uint32_t sent;
        uint32_t digest;
    };
    Entry entries[8] = {};

    // FNV-1a over the wire payload keeps eight reports in 128 bytes.
    static uint32_t digest(const char* json) {
        uint32_t hash = 2166136261u;
        while (*json) hash = (hash ^ (uint8_t)*json++) * 16777619u;
        return hash;
    }
};

} // namespace dhcp
#endif
