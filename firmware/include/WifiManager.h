#ifndef WIFI_MANAGER_H
#define WIFI_MANAGER_H

#include <WiFi.h>
#include "config.h"

// Station-mode WiFi on DHCP. Give the gateway a fixed address with a DHCP
// reservation on the router instead of a static IP here: a hard-coded address
// is one more thing that breaks when the gateway moves to another network.
class WifiManager {
public:
    void setup() {
        WiFi.persistent(false);              // credentials come from secrets.h, not NVS
        WiFi.setHostname(MQTT_CLIENT_ID);    // must be set before mode()
        WiFi.mode(WIFI_STA);
        WiFi.setAutoReconnect(true);
        // setTxPower() is refused until the STA interface has started, which
        // happens a moment after mode() returns, so retry briefly.
        bool txPowerSet = false;
        for (int i = 0; i < 50 && !(txPowerSet = WiFi.setTxPower(WIFI_TX_POWER)); i++) delay(10);
        if (!txPowerSet) Serial.println("[WIFI] Could not set TX power");
        WiFi.setSleep(WIFI_MODEM_SLEEP != 0);
        downSince = millis();
        begin();
    }

    void loop() {
        bool up = WiFi.status() == WL_CONNECTED;
        unsigned long now = millis();

        if (up && !wasUp) {
            if (everUp) reconnects++;
            everUp = true;
            Serial.printf("[WIFI] Connected: %s  gw %s  mask %s  rssi %d dBm  ch %d\n",
                          WiFi.localIP().toString().c_str(),
                          WiFi.gatewayIP().toString().c_str(),
                          WiFi.subnetMask().toString().c_str(),
                          WiFi.RSSI(), WiFi.channel());
        } else if (!up && wasUp) {
            Serial.println("[WIFI] Connection lost");
            downSince = now;
            lastAttempt = now;               // give auto-reconnect a head start
        }
        wasUp = up;

        // The core reconnects on its own; this is the fallback for the cases
        // where it gives up (wrong state after a long outage, AP reboot).
        if (!up && now - lastAttempt > WIFI_RETRY_MS) begin();
    }

    bool isConnected() { return WiFi.status() == WL_CONNECTED; }

    // Milliseconds since the link went down, 0 while connected.
    unsigned long downFor() { return isConnected() ? 0 : millis() - downSince; }

    uint32_t reconnectCount() { return reconnects; }

private:
    unsigned long lastAttempt = 0;
    unsigned long downSince = 0;
    uint32_t reconnects = 0;
    bool wasUp = false;
    bool everUp = false;

    void begin() {
        lastAttempt = millis();
        Serial.printf("[WIFI] Connecting to \"%s\"...\n", WIFI_SSID);
        WiFi.begin(WIFI_SSID, WIFI_PASS);
    }
};

#endif // WIFI_MANAGER_H
