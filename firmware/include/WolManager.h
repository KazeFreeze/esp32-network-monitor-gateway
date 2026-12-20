#ifndef WOL_MANAGER_H
#define WOL_MANAGER_H

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include <WakeOnLan.h>

class WolManager {
public:
    WolManager() : wol(udp) {}

    void setup() {
        wol.setRepeat(3, 100);
    }

    // Sends the magic packet to UDP port 9. Without an explicit broadcast
    // address it goes to the subnet's directed broadcast (e.g. 192.168.1.255),
    // worked out from the current DHCP lease on every call.
    bool sendWakeOnLan(const char* macStr, const char* broadcastStr = nullptr) {
        uint8_t macBytes[6];
        if (!parseMacAddress(macStr, macBytes)) {
            Serial.printf("[WOL] Invalid MAC address: %s\n", macStr);
            return false;
        }

        IPAddress broadcast;
        if (!(broadcastStr && broadcastStr[0] && broadcast.fromString(broadcastStr))) {
            broadcast = wol.calculateBroadcastAddress(WiFi.localIP(), WiFi.subnetMask());
        }

        Serial.printf("[WOL] Waking %s via %s\n", macStr, broadcast.toString().c_str());
        wol.setBroadcastAddress(broadcast);
        return wol.sendMagicPacket(macBytes, sizeof(macBytes), 9);
    }

private:
    WiFiUDP udp;
    WakeOnLan wol;

    // Accepts AA:BB:CC:DD:EE:FF and AA-BB-CC-DD-EE-FF, nothing longer.
    bool parseMacAddress(const char* macStr, uint8_t* macBytes) {
        unsigned int values[6];
        int consumed = 0;
        const char* format = strchr(macStr, '-') ? "%2x-%2x-%2x-%2x-%2x-%2x%n"
                                                 : "%2x:%2x:%2x:%2x:%2x:%2x%n";

        if (sscanf(macStr, format, &values[0], &values[1], &values[2],
                   &values[3], &values[4], &values[5], &consumed) != 6) {
            return false;
        }
        if (macStr[consumed] != '\0') return false;

        for (int i = 0; i < 6; i++) macBytes[i] = (uint8_t)values[i];
        return true;
    }
};

#endif // WOL_MANAGER_H
