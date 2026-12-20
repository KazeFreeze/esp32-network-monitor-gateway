#ifndef NETWORK_SCANNER_H
#define NETWORK_SCANNER_H

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include <lwip/etharp.h>
#include <lwip/ip4_addr.h>
#include <bitset>
#include "config.h"

// ARP scanner for the local subnet.
//
// How it works: sending any IP packet to an address on our own subnet makes
// lwIP broadcast an ARP request for it. A host that is present answers with
// its MAC, which lands in lwIP's ARP table, where we read it. ARP cannot be
// firewalled on a host, so this finds devices that ignore pings.
//
// Two sweeps over the range:
//   sweep 1 waits SCAN_SWEEP1_WAIT_MS per batch and catches devices that are
//           awake;
//   sweep 2 retries only the addresses still missing and waits
//           SCAN_SWEEP2_WAIT_MS, long enough for lwIP to repeat the ARP
//           request (it retries pending entries once a second) and for phones
//           and laptops in WiFi power save to wake up and answer.
//
// The scan is a state machine driven from loop(): it never blocks, so MQTT
// keepalives, commands and OTA keep working while it runs. A full /24 takes
// about 45 seconds.
//
// lwIP's ARP table only has ARP_TABLE_SIZE (10) slots, and when it is full a
// new request evicts the oldest *resolved* entry first. So a batch must be
// smaller than the table, and answers are copied out of the table on every
// loop() pass instead of once at the end of the wait: otherwise an MQTT packet
// to the router could evict an answer before we read it.
class NetworkScanner {
public:
    // Called with a JSON string for every event and every device found.
    typedef void (*ResultCallback)(const char* json);

    explicit NetworkScanner(ResultCallback callback) : onResult(callback) {}

    // Returns false if a scan is already running or WiFi has no address.
    bool startScan() {
        if (scanning) return false;

        uint32_t ip = ntohl((uint32_t)WiFi.localIP());
        uint32_t mask = ntohl((uint32_t)WiFi.subnetMask());
        if (ip == 0 || mask == 0) return false;

        uint32_t network = ip & mask;
        uint32_t broadcast = network | ~mask;
        // Subnets larger than a /24 are clamped to the /24 we are in: the
        // result bitmap and a sane scan time both assume at most 254 hosts.
        if (broadcast - network > 255) {
            network = ip & 0xFFFFFF00UL;
            broadcast = network | 0xFFUL;
        }
        if (broadcast - network < 2) return false;   // /31 and /32 have no host range

        ownIp = ip;
        firstHost = network + 1;
        hostCount = broadcast - network - 1;
        found.reset();
        sweep = 0;
        sweepFound[0] = sweepFound[1] = 0;
        cursor = 0;
        startedAt = millis();
        phase = SEND;
        scanning = true;

        Serial.printf("[SCAN] Scanning %s - %s (%u hosts)\n",
                      toIp(firstHost).toString().c_str(),
                      toIp(firstHost + hostCount - 1).toString().c_str(),
                      (unsigned)hostCount);
        return true;
    }

    // Stop without reporting, e.g. when WiFi drops mid-scan.
    void cancel() {
        if (scanning) Serial.println("[SCAN] Cancelled");
        scanning = false;
    }

    bool isScanning() { return scanning; }

    uint32_t rangeFirst() { return firstHost; }      // host byte order
    uint32_t rangeSize() { return hostCount; }

    void loop() {
        if (!scanning) return;

        if (phase == SEND) {
            sendBatch();
        } else {
            collectAnswers();
            unsigned long wait = sweep == 0 ? SCAN_SWEEP1_WAIT_MS : SCAN_SWEEP2_WAIT_MS;
            if (batchPending == 0 || millis() - batchSentAt >= wait) advance();
        }
    }

    static IPAddress toIp(uint32_t hostOrder) { return IPAddress(htonl(hostOrder)); }

private:
    // Leave two ARP slots free for the router and one other peer.
    static const uint8_t BATCH_SIZE = ARP_TABLE_SIZE > 4 ? ARP_TABLE_SIZE - 2 : 2;
    static const uint8_t SWEEPS = 2;
    enum Phase { SEND, WAIT };

    ResultCallback onResult;
    WiFiUDP udp;
    bool scanning = false;
    Phase phase = SEND;
    uint8_t sweep = 0;
    uint32_t ownIp = 0;
    uint32_t firstHost = 0;      // host byte order
    uint32_t hostCount = 0;
    uint32_t cursor = 0;         // index of the first host of the current batch
    uint32_t batchEnd = 0;       // one past the last host of the current batch
    uint8_t batchPending = 0;    // probes in this batch still without an answer
    unsigned long batchSentAt = 0;
    unsigned long startedAt = 0;
    uint16_t sweepFound[SWEEPS] = {0, 0};
    std::bitset<254> found;

    void sendBatch() {
        batchEnd = min(cursor + BATCH_SIZE, hostCount);
        batchPending = 0;
        for (uint32_t i = cursor; i < batchEnd; i++) {
            uint32_t host = firstHost + i;
            if (found.test(i) || host == ownIp) continue;
            // One byte to the UDP discard port. The payload is irrelevant; the
            // ARP request that lwIP sends first is the actual probe.
            if (udp.beginPacket(toIp(host), 9)) {
                udp.write((uint8_t)0);
                udp.endPacket();
            }
            batchPending++;
        }
        batchSentAt = millis();
        phase = WAIT;
    }

    // Copy every new answer out of the ARP table.
    // Reading is finished before anything is published, because a publish may
    // need an ARP slot for the router and recycle an answer not yet read.
    void collectAnswers() {
        uint32_t hosts[ARP_TABLE_SIZE];
        struct eth_addr macs[ARP_TABLE_SIZE];
        uint8_t answers = 0;

        for (size_t slot = 0; slot < ARP_TABLE_SIZE; slot++) {
            ip4_addr_t* entryIp;
            struct netif* entryNetif;
            struct eth_addr* entryMac;
            if (!etharp_get_entry(slot, &entryIp, &entryNetif, &entryMac)) continue;

            // Any address in the scan range counts, not just the current
            // batch: an answer that arrives late is still an answer.
            uint32_t host = ntohl(entryIp->addr);
            if (host < firstHost || host >= firstHost + hostCount) continue;
            if (found.test(host - firstHost) || host == ownIp) continue;

            hosts[answers] = host;
            macs[answers] = *entryMac;
            answers++;
        }

        for (uint8_t i = 0; i < answers; i++) {
            uint32_t index = hosts[i] - firstHost;
            found.set(index);
            sweepFound[sweep]++;
            if (index >= cursor && index < batchEnd && batchPending > 0) batchPending--;
            reportDevice(hosts[i], macs[i]);
        }
    }

    void advance() {
        cursor = batchEnd;
        phase = SEND;
        if (cursor < hostCount) return;

        cursor = 0;
        sweep++;
        if (sweep < SWEEPS) {
            Serial.printf("[SCAN] Sweep 1 found %u, starting sweep 2\n", sweepFound[0]);
            return;
        }
        finish();
    }

    void reportDevice(uint32_t host, const struct eth_addr& mac) {
        char json[128];
        snprintf(json, sizeof(json),
                 "{\"ip\":\"%s\",\"mac\":\"%02X:%02X:%02X:%02X:%02X:%02X\","
                 "\"status\":\"online\",\"sweep\":%u}",
                 toIp(host).toString().c_str(),
                 mac.addr[0], mac.addr[1], mac.addr[2], mac.addr[3], mac.addr[4], mac.addr[5],
                 sweep + 1);
        onResult(json);
    }

    void finish() {
        scanning = false;
        unsigned long duration = millis() - startedAt;
        Serial.printf("[SCAN] Done in %lu ms: %u devices (sweep 1: %u, sweep 2: %u)\n",
                      duration, sweepFound[0] + sweepFound[1], sweepFound[0], sweepFound[1]);

        char json[160];
        snprintf(json, sizeof(json),
                 "{\"event\":\"scan_complete\",\"total_found\":%u,\"sweep1\":%u,\"sweep2\":%u,"
                 "\"duration_ms\":%lu}",
                 sweepFound[0] + sweepFound[1], sweepFound[0], sweepFound[1], duration);
        onResult(json);
    }
};

#endif // NETWORK_SCANNER_H
