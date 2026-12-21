#ifndef DHCP_PACKET_H
#define DHCP_PACKET_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace dhcp {

inline bool isRequest(const uint8_t* p, size_t size, const uint8_t* ownMac) {
    static const uint8_t cookie[] = {99, 130, 83, 99};
    if (size < 240 || p[0] != 1 || p[1] != 1 || p[2] != 6 ||
        memcmp(p + 236, cookie, 4) || !memcmp(p + 28, ownMac, 6)) return false;

    bool found = false;
    for (size_t i = 240; i < size;) {
        uint8_t code = p[i++];
        if (code == 0) continue;
        if (code == 255) return found;
        if (i == size) return false;
        size_t len = p[i++];
        if (len > size - i) return false;
        if (code == 53) {
            if (found || len != 1 || (p[i] != 1 && p[i] != 3)) return false;
            found = true;
        }
        i += len;
    }
    return false;  // missing END
}

} // namespace dhcp
#endif
