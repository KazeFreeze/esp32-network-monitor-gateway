#ifndef DHCP_PACKET_H
#define DHCP_PACKET_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

namespace dhcp {

struct Request {
    uint8_t mac[6];
    uint8_t type;
    char hn[64];
    char vc[49];
    char prl[97];
    char rip[16];
};

template <size_t N>
inline void appendText(char (&out)[N], const uint8_t* data, size_t len) {
    size_t used = strlen(out);
    for (size_t i = 0; i < len && used < N - 1; i++) {
        if (data[i] >= 32 && data[i] <= 126) out[used++] = data[i];
    }
    out[used] = 0;
}

inline bool options(const uint8_t* p, size_t size, Request& out, uint8_t& overload) {
    for (size_t i = 0; i < size;) {
        uint8_t code = p[i++];
        if (code == 0) continue;
        if (code == 255) return true;
        if (i == size) return false;
        size_t len = p[i++];
        if (len > size - i) return false;
        const uint8_t* data = p + i;
        switch (code) {
            case 12: appendText(out.hn, data, len); break;
            case 60: appendText(out.vc, data, len); break;
            case 50:
                if (len != 4 || out.rip[0]) return false;
                snprintf(out.rip, sizeof(out.rip), "%u.%u.%u.%u",
                         data[0], data[1], data[2], data[3]);
                break;
            case 52:
                if (overload || len != 1 || data[0] < 1 || data[0] > 3) return false;
                overload = data[0];
                break;
            case 53:
                if (out.type || len != 1 || (data[0] != 1 && data[0] != 3)) return false;
                out.type = data[0];
                break;
            case 55: {
                static const char hex[] = "0123456789abcdef";
                size_t used = strlen(out.prl);
                for (size_t j = 0; j < len && used + 2 < sizeof(out.prl); j++) {
                    out.prl[used++] = hex[data[j] >> 4];
                    out.prl[used++] = hex[data[j] & 15];
                }
                break;
            }
            // Skip all other options, including the client identifier (61).
        }
        i += len;
    }
    return false;  // missing END
}

inline bool parse(const uint8_t* p, size_t size, const uint8_t* ownMac, Request& out) {
    static const uint8_t cookie[] = {99, 130, 83, 99};
    if (size < 240 || p[0] != 1 || p[1] != 1 || p[2] != 6 ||
        memcmp(p + 236, cookie, 4) || !memcmp(p + 28, ownMac, 6)) return false;

    out = {};
    memcpy(out.mac, p + 28, 6);
    uint8_t overload = 0;
    if (!options(p + 240, size - 240, out, overload) || !out.type) return false;
    // Option 52 turns file, then sname, into independent option areas.
    if ((overload & 1) && !options(p + 108, 128, out, overload)) return false;
    if ((overload & 2) && !options(p + 44, 64, out, overload)) return false;
    return true;
}

} // namespace dhcp
#endif
