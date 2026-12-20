#ifndef STATUS_MANAGER_H
#define STATUS_MANAGER_H

#include <Arduino.h>
#include <ESP32Ping.h>

class StatusManager {
public:
    struct DeviceStatus {
        bool online;
        float avgTime;
    };

    // Blocking: three ICMP echoes one second apart, so 2 s when the host
    // answers and up to 5 s when it does not. Short enough for the MQTT
    // keepalive and the watchdog; call it from loop(), not from a callback.
    DeviceStatus checkDevice(IPAddress ip) {
        Serial.printf("[PING] %s... ", ip.toString().c_str());
        bool success = Ping.ping(ip, 3);

        DeviceStatus status;
        status.online = success;
        status.avgTime = success ? Ping.averageTime() : 0.0f;

        if (success) {
            Serial.printf("online (avg %.2f ms)\n", status.avgTime);
        } else {
            Serial.println("offline");
        }
        return status;
    }
};

#endif // STATUS_MANAGER_H
