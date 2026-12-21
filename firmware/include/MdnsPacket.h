#ifndef MDNS_PACKET_H
#define MDNS_PACKET_H

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

namespace mdns {

// IPv4 addresses are in host byte order throughout this header.
inline size_t reverseName(uint32_t ip, char (&name)[32]) {
    return snprintf(name, sizeof(name), "%u.%u.%u.%u.in-addr.arpa",
                    unsigned(ip & 255), unsigned(ip >> 8 & 255),
                    unsigned(ip >> 16 & 255), unsigned(ip >> 24));
}

inline size_t query(uint32_t ip, uint8_t* packet, size_t capacity) {
    char name[32];
    size_t len = reverseName(ip, name);
    if (capacity < 12 + len + 2 + 4) return 0;

    memset(packet, 0, 12);  // ID zero, no recursion, one question
    packet[5] = 1;
    size_t pos = 12;
    const char* label = name;
    while (*label) {
        size_t n = strcspn(label, ".");
        packet[pos++] = n;
        memcpy(packet + pos, label, n);
        pos += n;
        label += n;
        if (*label) label++;
    }
    const uint8_t tail[] = {0, 0,12, 0,1};  // root, PTR, IN
    memcpy(packet + pos, tail, sizeof(tail));
    return pos + sizeof(tail);
}

inline uint16_t read16(const uint8_t* p) {
    return (uint16_t(p[0]) << 8) | p[1];
}

// Advance pos past the original encoded name, even when its suffix lives
// elsewhere. Pointers must refer backwards. Bound both jumps and expansion.
inline bool readName(const uint8_t* p, size_t size, size_t& pos, char (&name)[254]) {
    size_t cursor = pos;
    size_t used = 0;
    unsigned jumps = 0;
    while (cursor < size) {
        uint8_t len = p[cursor++];
        if (!len) {
            if (!jumps) pos = cursor;
            name[used] = 0;
            return true;
        }
        if ((len & 0xc0) == 0xc0) {
            if (cursor == size || ++jumps > 16) return false;
            size_t target = ((len & 63) << 8) | p[cursor];
            if (target < 12 || target >= cursor - 1) return false;
            if (jumps == 1) pos = cursor + 1;
            cursor = target;
            continue;
        }
        if (len > 63 || len > size - cursor) return false;
        if (used) name[used++] = '.';
        if (used + len >= sizeof(name)) return false;
        for (size_t i = 0; i < len; i++) {
            uint8_t ch = p[cursor++];
            if (ch < 32 || ch == 127 || ch == '.') return false;
            name[used++] = ch;
        }
    }
    return false;
}

// Accept only a PTR for the queried address pointing at a single .local host.
// Other records can be present, including address records after the answer.
inline bool answer(const uint8_t* p, size_t size, uint32_t ip, char (&host)[70]) {
    if (size < 12 || read16(p) != 0 || (read16(p + 2) & 0xfa0f) != 0x8000) return false;
    size_t questions = read16(p + 4);
    size_t answers = read16(p + 6);
    size_t records = answers + read16(p + 8) + read16(p + 10);
    size_t pos = 12;
    char name[254];
    for (size_t i = 0; i < questions; i++) {
        if (!readName(p, size, pos, name) || size - pos < 4) return false;
        pos += 4;
    }
    char owner[32];
    reverseName(ip, owner);
    bool found = false;
    for (size_t i = 0; i < records; i++) {
        if (!readName(p, size, pos, name) || size - pos < 10) return false;
        uint16_t type = read16(p + pos);
        uint16_t klass = read16(p + pos + 2) & 0x7fff;  // ignore cache-flush bit
        size_t len = read16(p + pos + 8);
        pos += 10;
        if (len > size - pos) return false;
        if (i < answers && type == 12 && klass == 1 && !strcasecmp(name, owner)) {
            size_t target = pos;
            if (!readName(p, size, target, name) || target != pos + len) return false;
            const char* suffix = strchr(name, '.');
            if (!found && suffix && suffix != name && !strcasecmp(suffix, ".local")) {
                strcpy(host, name);  // at most 63 bytes + ".local" + NUL
                found = true;
            }
        }
        pos += len;
    }
    return found;
}

} // namespace mdns
#endif
