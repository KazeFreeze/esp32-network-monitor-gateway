#ifndef CONFIG_H
#define CONFIG_H

// Non-secret settings. Anything here can be overridden from secrets.h or with
// a -D build flag, because every value is wrapped in #ifndef.

#include "secrets.h"

#define FW_VERSION "2.2.0"

// --- Identity and topics ---------------------------------------------------
// The broker's ACL for the netmon-node account only allows:
//   publish   netmon/+/telemetry, netmon/+/telemetry/#, netmon/+/status
//   subscribe netmon/+/cmd
// Anything else is dropped silently, so keep every topic under these prefixes.
#ifndef DEVICE_ID
#define DEVICE_ID "gw1"
#endif

#define MQTT_CLIENT_ID  "netmon-" DEVICE_ID
#define TOPIC_BASE      "netmon/" DEVICE_ID
#define TOPIC_CMD       TOPIC_BASE "/cmd"
#define TOPIC_STATUS    TOPIC_BASE "/status"              // retained: online / offline
#define TOPIC_HEARTBEAT TOPIC_BASE "/telemetry/heartbeat"
#define TOPIC_SCAN      TOPIC_BASE "/telemetry/scan"
#define TOPIC_PING      TOPIC_BASE "/telemetry/ping"
#define TOPIC_WAKE      TOPIC_BASE "/telemetry/wake"
#define TOPIC_DHCP      TOPIC_BASE "/telemetry/dhcp"
#define TOPIC_MDNS      TOPIC_BASE "/telemetry/mdns"

// --- MQTT ------------------------------------------------------------------
// Broker allows at most 300 s. 60 s means the broker publishes the "offline"
// Last Will about 90 s after the gateway disappears.
#ifndef MQTT_KEEPALIVE_S
#define MQTT_KEEPALIVE_S 60
#endif
#define MQTT_BUFFER_SIZE        1024
#define MQTT_COMMAND_TIMEOUT_MS 5000
#define MQTT_TLS_TIMEOUT_S      12
#define MQTT_RETRY_MIN_MS       2000UL
#define MQTT_RETRY_MAX_MS       60000UL

// --- WiFi ------------------------------------------------------------------
// 11 dBm is the workaround for brownout resets on a weak USB supply (see the
// build log). Raise it to WIFI_POWER_19_5dBm if the board has a solid supply
// and the signal is poor.
#ifndef WIFI_TX_POWER
#define WIFI_TX_POWER WIFI_POWER_11dBm
#endif
// Modem sleep makes the radio doze between beacons. ARP replies and ping
// echoes then arrive up to a few hundred ms late, which pushes devices into
// the slow second sweep and inflates ping latency. Set to 1 to save ~70 mA.
#ifndef WIFI_MODEM_SLEEP
#define WIFI_MODEM_SLEEP 0
#endif
#define WIFI_RETRY_MS 30000UL

// --- Self-healing ----------------------------------------------------------
#define HEARTBEAT_INTERVAL_MS 60000UL
#define WATCHDOG_TIMEOUT_S    60            // loop() stuck this long -> reset
#define WIFI_DOWN_RESTART_MS  600000UL      // 10 min without WiFi -> reboot
#define MQTT_DOWN_RESTART_MS  1800000UL     // 30 min WiFi up but no broker -> reboot

// --- Scanner ---------------------------------------------------------------
#define SCAN_SWEEP1_WAIT_MS 120             // quick pass: devices that are awake
#define SCAN_SWEEP2_WAIT_MS 1200            // slow pass: sleeping phones/laptops

#endif // CONFIG_H
