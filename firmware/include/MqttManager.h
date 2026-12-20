#ifndef MQTT_MANAGER_H
#define MQTT_MANAGER_H

#include <MQTT.h>
#include <WiFiClientSecure.h>
#include "config.h"
#include "mosquitto_ca.h"

// MQTT over TLS to the self-hosted Mosquitto broker, pinned to its private CA.
//
// Incoming commands are only copied into a small queue here. main.cpp takes
// them out after client.loop() returns, because publishing from inside the
// library's message callback can deadlock (see the 256dpi/MQTT README).
class MqttManager {
public:
    static const size_t MAX_COMMAND_LEN = 256;

    typedef void (*ConnectCallback)();

    MqttManager() : client(MQTT_BUFFER_SIZE) { instance = this; }

    void setup(ConnectCallback onConnect) {
        onConnectCallback = onConnect;
        net.setCACert(MOSQUITTO_CA);
        net.setTimeout(MQTT_TLS_TIMEOUT_S);
        net.setHandshakeTimeout(MQTT_TLS_TIMEOUT_S);
        client.begin(MQTT_SERVER, MQTT_PORT, net);
        client.setOptions(MQTT_KEEPALIVE_S, true, MQTT_COMMAND_TIMEOUT_MS);
        // The broker publishes this for us if the connection dies.
        client.setWill(TOPIC_STATUS, "offline", true, 1);
        client.onMessage(onMessageStatic);
        downSince = millis();
    }

    void loop() {
        client.loop();
        bool up = client.connected();
        if (wasUp && !up) {
            Serial.printf("[MQTT] Connection lost (err %d)\n", (int)client.lastError());
            downSince = millis();
            lastAttempt = millis();
        }
        wasUp = up;
        if (!up) reconnect();
    }

    bool isConnected() { return client.connected(); }

    // Milliseconds since the broker connection went down, 0 while connected.
    unsigned long downFor() { return client.connected() ? 0 : millis() - downSince; }

    uint32_t reconnectCount() { return reconnects; }

    bool publish(const char* topic, const char* payload, bool retained = false, int qos = 0) {
        if (!client.connected()) return false;
        return client.publish(topic, payload, retained, qos);
    }

    // Copies the oldest queued command into out. Returns false if none waiting.
    bool nextCommand(char* out, size_t outSize) {
        if (queueCount == 0) return false;
        strlcpy(out, queue[queueHead], outSize);
        queueHead = (queueHead + 1) % QUEUE_SIZE;
        queueCount--;
        return true;
    }

    // Say goodbye properly before a planned restart, so the retained status
    // flips to offline immediately instead of after the keepalive runs out.
    void shutdown() {
        if (!client.connected()) return;
        client.publish(TOPIC_STATUS, "offline", true, 1);
        client.disconnect();
    }

private:
    static const uint8_t QUEUE_SIZE = 4;
    static MqttManager* instance;

    WiFiClientSecure net;
    MQTTClient client;
    ConnectCallback onConnectCallback = nullptr;

    char queue[QUEUE_SIZE][MAX_COMMAND_LEN];
    uint8_t queueHead = 0;
    uint8_t queueCount = 0;

    unsigned long lastAttempt = 0;
    unsigned long retryDelay = 0;      // 0 = try immediately
    unsigned long downSince = 0;
    uint32_t reconnects = 0;
    bool wasUp = false;
    bool everUp = false;

    static void onMessageStatic(String& topic, String& payload) {
        if (instance) instance->enqueue(payload);
    }

    void enqueue(const String& payload) {
        if (payload.length() >= MAX_COMMAND_LEN) {
            Serial.printf("[MQTT] Command dropped: %u bytes is too long\n", payload.length());
            return;
        }
        if (queueCount == QUEUE_SIZE) {
            Serial.println("[MQTT] Command dropped: queue full");
            return;
        }
        uint8_t tail = (queueHead + queueCount) % QUEUE_SIZE;
        strlcpy(queue[tail], payload.c_str(), MAX_COMMAND_LEN);
        queueCount++;
    }

    // connect() blocks for the TCP + TLS handshake (a few seconds, bounded by
    // MQTT_TLS_TIMEOUT_S), so failed attempts back off up to a minute.
    void reconnect() {
        unsigned long now = millis();
        if (now - lastAttempt < retryDelay) return;
        lastAttempt = now;

        Serial.printf("[MQTT] Connecting to %s:%d as %s... ", MQTT_SERVER, MQTT_PORT, MQTT_CLIENT_ID);
        if (!client.connect(MQTT_CLIENT_ID, MQTT_USER, MQTT_PASS)) {
            char tlsError[80] = "";
            net.lastError(tlsError, sizeof(tlsError));
            Serial.printf("failed (mqtt err %d, return code %d, tls: %s)\n",
                          (int)client.lastError(), (int)client.returnCode(), tlsError);
            retryDelay = retryDelay == 0 ? MQTT_RETRY_MIN_MS
                                         : min(retryDelay * 2, MQTT_RETRY_MAX_MS);
            lastAttempt = millis();
            return;
        }

        Serial.println("connected");
        retryDelay = 0;
        wasUp = true;
        if (everUp) reconnects++;
        everUp = true;

        if (!client.subscribe(TOPIC_CMD, 0)) {
            Serial.println("[MQTT] Subscribe to " TOPIC_CMD " failed: check the broker ACL");
        }
        client.publish(TOPIC_STATUS, "online", true, 1);
        if (onConnectCallback) onConnectCallback();
    }
};

MqttManager* MqttManager::instance = nullptr;

#endif // MQTT_MANAGER_H
