#ifndef MDNS_RESOLVER_H
#define MDNS_RESOLVER_H

#include <WiFi.h>
#include <lwip/sockets.h>
#include "MdnsLookup.h"
#include "MdnsPacket.h"
#include "MqttManager.h"

class MdnsResolver {
public:
    explicit MdnsResolver(MqttManager& broker) : mqtt(broker) {}

    bool active() const { return lookup.active(); }

    void start(JsonString ip) {
        const char* error = lookup.start(ip, ntohl((uint32_t)WiFi.localIP()),
                                        ntohl((uint32_t)WiFi.subnetMask()), millis());
        if (error) {
            publish(ip, "", error);
            return;
        }

        // First send on a fresh socket assigns an ephemeral source port.
        // ArduinoOTA's ESPmDNS retains exclusive use of local port 5353.
        sockaddr_in peer = {};
        peer.sin_family = AF_INET;
        peer.sin_port = htons(5353);
        peer.sin_addr.s_addr = htonl(lookup.address());
        uint8_t question[64];
        size_t len = mdns::query(lookup.address(), question, sizeof(question));
        fd = socket(AF_INET, SOCK_DGRAM, 0);
        if (fd < 0 || !len || sendto(fd, question, len, MSG_DONTWAIT,
                                     (sockaddr*)&peer, sizeof(peer)) != (int)len) {
            finish("");
        }
    }

    void loop(uint8_t* packet, size_t capacity) {
        if (!active()) return;
        if (lookup.expired(millis())) {
            finish("");
            return;
        }
        sockaddr_in peer = {};
        socklen_t peerSize = sizeof(peer);
        int n = recvfrom(fd, packet, capacity, MSG_DONTWAIT, (sockaddr*)&peer, &peerSize);
        if (n <= 0 || (size_t)n >= capacity || peer.sin_port != htons(5353) ||
            peer.sin_addr.s_addr != htonl(lookup.address())) return;

        char host[70];
        if (mdns::answer(packet, n, lookup.address(), host)) finish(host);
    }

    void cancel() {
        if (fd >= 0) close(fd);
        fd = -1;
        lookup.cancel();
    }

private:
    MqttManager& mqtt;
    mdns::Lookup lookup;
    int fd = -1;

    void finish(const char* host) {
        publish(JsonString(lookup.ip()), host, nullptr);
        cancel();
    }

    void publish(JsonString ip, const char* host, const char* error) {
        char json[400];
        if (mdns::reply(ip, host, error, json)) mqtt.publish(TOPIC_MDNS, json);
    }
};

#endif
