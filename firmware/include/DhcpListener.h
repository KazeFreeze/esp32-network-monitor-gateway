#ifndef DHCP_LISTENER_H
#define DHCP_LISTENER_H

#include <WiFi.h>
#include <lwip/sockets.h>
#include "DhcpTelemetry.h"
#include "MqttManager.h"

// Receive only. Station mode leaves the server port free (the client uses 68).
class DhcpListener {
public:
    uint32_t seen() const { return requests; }

    uint32_t published() const { return reports; }

    // Diagnostics: datagrams read before parsing, successful binds, last errno.
    uint32_t received() const { return rx; }
    uint32_t bindCount() const { return binds; }
    int lastError() const { return lastErrno; }

    void stop() {
        if (fd >= 0) close(fd);
        fd = -1;
    }

    void loop(uint8_t* packet, size_t capacity, MqttManager& mqtt) {
        uint32_t now = millis();
        if (now - lastPoll < 100) return;
        lastPoll = now;
        if (fd < 0 && !listenForRequests(now)) return;

        // Read directly into loop's scratch buffer, without a UDP transmit
        // buffer or a heap allocation on every empty poll.
        for (int i = 0; i < 2; i++) {
            int n = recv(fd, packet, capacity, MSG_DONTWAIT);
            if (n < 0) {
                if (errno != EAGAIN && errno != EWOULDBLOCK) lastErrno = errno;
                break;
            }
            rx++;
            dhcp::Request request;
            if ((size_t)n >= capacity || !dhcp::parse(packet, n, ownMac, request)) continue;
            requests++;
            char json[400];
            if (mqtt.isConnected() && dhcp::encode(request, json) &&
                recent.due(request.mac, json, now) && mqtt.publish(TOPIC_DHCP, json)) {
                recent.record(request.mac, json, now);
                reports++;
            }
        }
    }

private:
    int fd = -1;
    uint8_t ownMac[6];
    dhcp::Recent recent;
    uint32_t requests = 0;
    uint32_t reports = 0;
    uint32_t lastPoll = 0;
    uint32_t lastFailure = 0;
    uint32_t rx = 0;
    uint32_t binds = 0;
    int lastErrno = 0;

    bool listenForRequests(uint32_t now) {
        if (lastFailure && now - lastFailure < 5000) return false;
        sockaddr_in addr = {};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(67);
        fd = socket(AF_INET, SOCK_DGRAM, 0);
        if (fd < 0 || bind(fd, (sockaddr*)&addr, sizeof(addr)) < 0) {
            lastErrno = errno;
            Serial.println("[DHCP] Cannot bind UDP 67, retrying in 5 s");
            stop();
            lastFailure = now;
            return false;
        }
        WiFi.macAddress(ownMac);
        lastFailure = 0;
        binds++;
        Serial.println("[DHCP] Listening on UDP 67");
        return true;
    }
};

#endif
