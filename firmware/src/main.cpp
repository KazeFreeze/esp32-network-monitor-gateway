#include <Arduino.h>
#include <ArduinoJson.h>
#include <esp_task_wdt.h>
#include "config.h"
#include "WifiManager.h"
#include "MqttManager.h"
#include "WolManager.h"
#include "StatusManager.h"
#include "NetworkScanner.h"
#include "DhcpListener.h"
#include "MdnsResolver.h"

#ifdef OTA_PASSWORD
#include <ArduinoOTA.h>
#endif

void onScanResult(const char* json);
void onMqttConnected();

WifiManager wifi;
MqttManager mqtt;
WolManager wol;
StatusManager status;
NetworkScanner scanner(onScanResult);
DhcpListener dhcpListener;
MdnsResolver resolver(mqtt);
static uint8_t datagram[1472 + 1];  // IPv4 MTU 1500, plus one byte to detect oversize

static unsigned long lastHeartbeat = 0;
static bool bootReported = false;   // false until the first heartbeat got out

// --- Telemetry ---------------------------------------------------------------

static const char* resetReason() {
    switch (esp_reset_reason()) {
        case ESP_RST_POWERON:  return "power_on";
        case ESP_RST_SW:       return "software";
        case ESP_RST_PANIC:    return "panic";
        case ESP_RST_INT_WDT:
        case ESP_RST_TASK_WDT:
        case ESP_RST_WDT:      return "watchdog";
        case ESP_RST_BROWNOUT: return "brownout";
        case ESP_RST_EXT:      return "reset_pin";
        default:               return "other";
    }
}

void publishHeartbeat() {
    JsonDocument hb;
    hb["device"] = "ESP32-Gateway";
    hb["id"] = DEVICE_ID;
    hb["fw"] = FW_VERSION;
    hb["scanning"] = scanner.isScanning();
    hb["uptime"] = millis() / 1000;
    hb["rssi"] = WiFi.RSSI();
    hb["ip"] = WiFi.localIP().toString();
    hb["free_heap"] = ESP.getFreeHeap();
    hb["min_free_heap"] = ESP.getMinFreeHeap();
    hb["wifi_reconnects"] = wifi.reconnectCount();
    hb["mqtt_reconnects"] = mqtt.reconnectCount();
    hb["dhcp_seen"] = dhcpListener.seen();
    hb["dhcp_pub"] = dhcpListener.published();
    hb["dhcp_rx"] = dhcpListener.received();
    hb["dhcp_binds"] = dhcpListener.bindCount();
    hb["dhcp_err"] = dhcpListener.lastError();
    hb["reset_reason"] = resetReason();
    hb["boot"] = !bootReported;   // true exactly once after every restart

    char json[384];  // 319 bytes with default id and maximum-width fields
    if (hb.overflowed() || serializeJson(hb, json, sizeof(json)) >= sizeof(json)) {
        Serial.println("[MQTT] Heartbeat overflow");
    } else if (mqtt.publish(TOPIC_HEARTBEAT, json)) {
        bootReported = true;
    }
    lastHeartbeat = millis();
}

void onMqttConnected() {
    publishHeartbeat();
}

void onScanResult(const char* json) {
    Serial.printf("[SCAN] %s\n", json);
    mqtt.publish(TOPIC_SCAN, json);
}

// --- Commands ----------------------------------------------------------------

static void restart(const char* why) {
    Serial.printf("[SYS] Restarting: %s\n", why);
    mqtt.shutdown();
    delay(200);
    ESP.restart();
}

static void handleWake(JsonDocument& doc) {
    const char* mac = doc["mac"];
    if (!mac) return;
    bool ok = wol.sendWakeOnLan(mac, doc["broadcast"]);

    JsonDocument res;
    res["mac"] = mac;
    res["ok"] = ok;
    if (!ok) res["error"] = "invalid_mac_or_send_failed";
    char json[128];
    serializeJson(res, json, sizeof(json));
    mqtt.publish(TOPIC_WAKE, json);
}

static void handlePing(JsonDocument& doc) {
    const char* ipStr = doc["ip"];
    if (!ipStr) return;

    JsonDocument res;
    res["ip"] = ipStr;
    IPAddress ip;
    if (ip.fromString(ipStr)) {
        StatusManager::DeviceStatus result = status.checkDevice(ip);
        res["online"] = result.online;
        res["latency"] = serialized(String(result.avgTime, 2));
    } else {
        // Only literal IPv4 addresses: a hostname would block on DNS.
        res["online"] = false;
        res["latency"] = 0;
        res["error"] = "invalid_ip";
    }
    res["timestamp"] = millis();

    char json[160];
    serializeJson(res, json, sizeof(json));
    mqtt.publish(TOPIC_PING, json);
}

static void handleScan() {
    if (!scanner.startScan()) {
        mqtt.publish(TOPIC_SCAN, "{\"event\":\"scan_rejected\",\"reason\":\"already_scanning\"}");
        return;
    }
    char json[128];
    snprintf(json, sizeof(json), "{\"event\":\"scan_started\",\"first\":\"%s\",\"hosts\":%u}",
             NetworkScanner::toIp(scanner.rangeFirst()).toString().c_str(),
             (unsigned)scanner.rangeSize());
    mqtt.publish(TOPIC_SCAN, json);
}

static void commandLoop() {
    // A blocking ping can outlast the entire PTR deadline. Hold it at the
    // front of the command queue while the rest of loop() keeps running.
    static JsonDocument pendingPing;
    if (!pendingPing.isNull()) {
        if (!resolver.active()) {
            handlePing(pendingPing);
            pendingPing.clear();
        }
        return;
    }

    char payload[MqttManager::MAX_COMMAND_LEN];
    if (!mqtt.nextCommand(payload, sizeof(payload))) return;
    Serial.printf("[CMD] %s\n", payload);
    JsonDocument doc;
    DeserializationError error = deserializeJson(doc, payload);
    if (error) {
        Serial.printf("[CMD] JSON parse failed: %s\n", error.c_str());
        return;
    }

    const char* cmd = doc["cmd"];
    if (!cmd) return;

    if (strcmp(cmd, "wake") == 0)         handleWake(doc);
    else if (strcmp(cmd, "ping") == 0) {
        if (resolver.active()) swap(pendingPing, doc);
        else handlePing(doc);
    }
    else if (strcmp(cmd, "mdns") == 0)    resolver.start(doc["ip"].as<JsonString>());
    else if (strcmp(cmd, "scan") == 0)    handleScan();
    else if (strcmp(cmd, "status") == 0)  publishHeartbeat();
    else if (strcmp(cmd, "restart") == 0) restart("restart command");
    else Serial.printf("[CMD] Unknown command: %s\n", cmd);
}

// --- OTA -----------------------------------------------------------------------
// Only compiled in when secrets.h defines OTA_PASSWORD, so there is never an
// unauthenticated update port on the LAN.

#ifdef OTA_PASSWORD
static bool otaStarted = false;

static void otaLoop() {
    if (!otaStarted) {
        ArduinoOTA.setHostname(MQTT_CLIENT_ID);
        ArduinoOTA.setPassword(OTA_PASSWORD);
        ArduinoOTA.onStart([]() {
            Serial.println("[OTA] Update starting");
            scanner.cancel();
            dhcpListener.stop();
            resolver.cancel();
            mqtt.shutdown();
        });
        // handle() does not return while an update is being written.
        ArduinoOTA.onProgress([](unsigned int, unsigned int) { esp_task_wdt_reset(); });
        ArduinoOTA.onEnd([]() { Serial.println("[OTA] Done, rebooting"); });
        ArduinoOTA.onError([](ota_error_t e) { Serial.printf("[OTA] Error %u\n", e); });
        ArduinoOTA.begin();
        otaStarted = true;
        Serial.println("[OTA] Ready as " MQTT_CLIENT_ID ".local");
    }
    ArduinoOTA.handle();
}
#endif

// --- Arduino entry points ----------------------------------------------------

void setup() {
    Serial.begin(115200);
    delay(500);
    Serial.printf("\n\n[BOOT] Network monitor %s  fw %s  reset: %s\n",
                  MQTT_CLIENT_ID, FW_VERSION, resetReason());

    // Reset the board if loop() ever hangs for WATCHDOG_TIMEOUT_S.
    esp_task_wdt_init(WATCHDOG_TIMEOUT_S, true);
    esp_task_wdt_add(NULL);

    wifi.setup();
    wol.setup();
    mqtt.setup(onMqttConnected);
    Serial.println("[BOOT] Ready");
}

void loop() {
    esp_task_wdt_reset();
    wifi.loop();

    if (wifi.isConnected()) {
#ifdef OTA_PASSWORD
        otaLoop();
#endif
        mqtt.loop();
        resolver.loop(datagram, sizeof(datagram));
        commandLoop();

        scanner.loop();
        dhcpListener.loop(datagram, sizeof(datagram), mqtt);

        if (mqtt.isConnected() && millis() - lastHeartbeat >= HEARTBEAT_INTERVAL_MS) {
            publishHeartbeat();
        }
    } else {
        scanner.cancel();
        dhcpListener.stop();
        resolver.cancel();
    }

    // Last resort for a stuck radio or network stack. A wrong WiFi password or
    // a dead broker just means a reboot every 10 / 30 minutes, which is harmless.
    if (wifi.downFor() > WIFI_DOWN_RESTART_MS) restart("WiFi down too long");
    if (wifi.isConnected() && mqtt.downFor() > MQTT_DOWN_RESTART_MS) restart("broker unreachable too long");

    delay(5);
}
