# ESP32 Network Monitor MQTT API Reference

The gateway connects to a Mosquitto broker over TLS and answers JSON commands. Firmware version 2.2.0.

## Broker

| | |
|---|---|
| Host | `mqtt.bernardtapiru.com:8883`, TLS 1.2, private CA (`firmware/include/mosquitto_ca.h`) |
| Client id | `netmon-gw1` |
| Account | `netmon-node` |
| Keepalive | 60 s (broker maximum is 300 s) |
| Session | clean, so commands sent while the gateway is offline are not replayed later |

The broker enforces a per-account ACL and silently drops anything outside it:

| Account | May publish | May subscribe |
|---|---|---|
| `netmon-node` (the ESP32) | `netmon/+/telemetry`, `netmon/+/telemetry/#`, `netmon/+/status` | `netmon/+/cmd` |
| `netmon-server` (n8n) | `netmon/+/cmd` | `netmon/#` |
| `netmon-web` (browsers) | nothing | `netmon/+/telemetry[/#]`, `netmon/+/status` |

## Topics

The device id is `gw1` (`DEVICE_ID` in `config.h`).

| Topic | Direction | QoS / retain | Purpose |
|---|---|---|---|
| `netmon/gw1/cmd` | to device | 0 | JSON commands |
| `netmon/gw1/status` | from device | 1, retained | `online` or `offline` (plain text) |
| `netmon/gw1/telemetry/heartbeat` | from device | 0 | Health report every 60 s and on every connect |
| `netmon/gw1/telemetry/scan` | from device | 0 | Scan events and discovered devices |
| `netmon/gw1/telemetry/ping` | from device | 0 | Ping results |
| `netmon/gw1/telemetry/mdns` | from device | 0 | Reverse name lookup results |
| `netmon/gw1/telemetry/dhcp` | from device | 0 | DHCP client identity on join |
| `netmon/gw1/telemetry/wake` | from device | 0 | Wake-on-LAN acknowledgements |

Topics before 2.0.0 (HiveMQ Cloud): `home/wol/command` is now `netmon/gw1/cmd`, `home/wol/heartbeat` is now `.../telemetry/heartbeat`, `home/wol/scan/result` is now `.../telemetry/scan`, and `home/wol/status` (ping results) is now `.../telemetry/ping`. Note that `netmon/gw1/status` has a different meaning from the old `home/wol/status`.

### DHCP listener on the PLDT HG8145X6 (2026-12-21)

On this router the listener receives nothing. The router drops DHCP-shaped
datagrams to UDP 67 between LAN clients, broadcast and unicast alike, while a
plain datagram to UDP 67 arrives (`dhcp_rx` counts it). The heartbeat fields
`dhcp_rx`, `dhcp_binds` and `dhcp_err` exist to tell a socket fault from a
filtered network. The listener stays in the build because it costs one socket
and a 100 ms poll, and would work on a router that floods client DHCP traffic.

### Online / offline

`netmon/gw1/status` is retained. The gateway publishes `online` when it connects. Its Last Will is `offline`, which the broker publishes about 90 seconds after the gateway vanishes (1.5 times the keepalive). Before a planned restart or an OTA update the gateway publishes `offline` itself. A new subscriber gets the current state immediately.

---

## Commands

Publish to `netmon/gw1/cmd`. Payloads are JSON, at most 255 bytes. Up to four commands are queued; they run one at a time from the main loop.

### Wake-on-LAN

```json
{ "cmd": "wake", "mac": "AA:BB:CC:DD:EE:FF", "broadcast": "192.168.1.255" }
```

`broadcast` is optional and defaults to the subnet's broadcast address, taken from the current DHCP lease. The MAC may use `:` or `-`. Three magic packets go to UDP port 9.

Acknowledgement on `netmon/gw1/telemetry/wake` (new in 2.0.0):

```json
{ "mac": "AA:BB:CC:DD:EE:FF", "ok": true }
```

`ok` means the packets were sent, not that the machine woke up. On a malformed MAC: `{"mac": "...", "ok": false, "error": "invalid_mac_or_send_failed"}`.

### Ping

```json
{ "cmd": "ping", "ip": "192.168.1.100" }
```

Three ICMP echoes. Takes 2 to 5 seconds, during which other commands wait. Result on `netmon/gw1/telemetry/ping`:

```json
{ "ip": "192.168.1.100", "online": true, "latency": 4.50, "timestamp": 12345 }
```

`latency` is the average in milliseconds, `timestamp` is the gateway's uptime in milliseconds. `ip` must be a literal IPv4 address; anything else returns `"online": false, "error": "invalid_ip"` (new in 2.0.0).

### Reverse mDNS lookup (2.2.0)

```json
{ "cmd": "mdns", "ip": "192.168.1.31" }
```

The gateway sends one PTR question for `31.1.168.192.in-addr.arpa` directly to the requested address on UDP 5353. It uses an ephemeral source port, leaving the local mDNS responder available for OTA. The scanner and MQTT loop keep running. A queued ping waits for the lookup to finish because ping blocks the main loop.

The reply on `netmon/gw1/telemetry/mdns` echoes the requested IP.

```json
{ "ip": "192.168.1.31", "host": "test-node.local" }
```

| Outcome | Reply fields besides `ip` |
|---|---|
| No matching answer within 1,500 ms or unable to send | `"host": ""` |
| Another lookup is active | `"host": "", "error": "busy"` |
| Invalid or missing target | `"host": "", "error": "invalid_ip"` |

Use a private IPv4 host address in the gateway's current subnet (10/8, 172.16/12 or 192.168/16). Write all four octets as decimal without leading zeros. Network and broadcast addresses are rejected. The gateway accepts a matching reverse PTR answer only from the target's UDP port 5353.

### Network scan

```json
{ "cmd": "scan" }
```

Scans the gateway's own subnet, using the netmask from DHCP. Subnets larger than a /24 are limited to the /24 the gateway is in. A /24 takes about 45 seconds, and the gateway keeps answering other commands meanwhile.

The scan is ARP based. The gateway sends a one-byte UDP packet to each address, which makes its network stack broadcast an ARP request; any device that answers is present, and its MAC is read from the ARP table. ARP works below the IP layer, so a host firewall that drops pings does not hide a device.

- **Sweep 1** waits 120 ms per batch of 8 addresses and finds devices that are awake.
- **Sweep 2** retries only the addresses that did not answer and waits 1.2 s per batch, long enough for the ARP request to be repeated and for phones and laptops in WiFi power save to respond.

Messages on `netmon/gw1/telemetry/scan`:

| Event | Payload |
|---|---|
| Scan started | `{"event": "scan_started", "first": "192.168.1.1", "hosts": 254}` |
| Scan already running | `{"event": "scan_rejected", "reason": "already_scanning"}` |
| Device found | `{"ip": "192.168.1.100", "mac": "2C:F0:5D:57:5C:63", "status": "online", "sweep": 1}` |
| Scan complete | `{"event": "scan_complete", "total_found": 15, "sweep1": 10, "sweep2": 5, "duration_ms": 44210}` |

`first`, `hosts` and `duration_ms` are new in 2.0.0. The gateway does not list itself. If WiFi drops during a scan the scan is abandoned and no `scan_complete` is sent.

### Status (new in 2.0.0)

```json
{ "cmd": "status" }
```

Publishes a heartbeat immediately.

### Restart (new in 2.0.0)

```json
{ "cmd": "restart" }
```

Publishes `offline` and reboots.

---

## DHCP observations (2.1.0)

The gateway listens on UDP 67 without sending DHCP replies. It checks up to two datagrams every 100 ms and ignores its own client MAC. A DISCOVER or REQUEST broadcast can produce a message on `netmon/gw1/telemetry/dhcp`. Unicast renewals usually go straight to the router and are invisible here.

```json
{"mac":"02:00:00:00:00:01","type":"request","hn":"test-node","vc":"test-vendor","prl":"0103060f","rip":"192.168.1.31"}
```

`mac` comes from the client hardware address in the packet. `type` is `discover` or `request`. Missing options are omitted.

| Field | DHCP option | Value |
|---|---|---|
| `hn` | 12 | Hostname, up to 63 printable ASCII bytes |
| `vc` | 60 | Vendor class, up to 48 printable ASCII bytes, shortened further if JSON escaping would bring the report to 400 bytes |
| `prl` | 55 | First 48 parameter request codes in order as lowercase hex |
| `rip` | 50 | Requested IPv4 address, which may differ from the address assigned |

The gateway remembers the last successful report for eight MACs and replaces the oldest entry when full. It suppresses identical reports for ten minutes. A change to any published field, including the message type, allows an immediate report. Option 61 is never published.

## Heartbeat

Published to `netmon/gw1/telemetry/heartbeat` every 60 seconds and right after every (re)connect to the broker.

```json
{
  "device": "ESP32-Gateway",
  "id": "gw1",
  "fw": "2.2.0",
  "scanning": false,
  "uptime": 3600,
  "rssi": -65,
  "ip": "192.168.1.50",
  "free_heap": 215440,
  "min_free_heap": 180120,
  "wifi_reconnects": 0,
  "mqtt_reconnects": 1,
  "dhcp_seen": 8,
  "dhcp_pub": 5,
  "reset_reason": "power_on",
  "boot": false
}
```

| Field | Meaning |
|---|---|
| `uptime` | Seconds since boot |
| `free_heap`, `min_free_heap` | Free heap now and the lowest it has been since boot, in bytes. A steadily falling minimum means a leak. |
| `wifi_reconnects`, `mqtt_reconnects` | Reconnections since boot, not counting the first connection |
| `dhcp_seen` | Valid DISCOVER and REQUEST packets from other clients since boot, including repeats |
| `dhcp_pub` | DHCP reports successfully published since boot, after duplicate suppression |
| `reset_reason` | Why the last restart happened: `power_on`, `software` (restart command, OTA, self-healing), `watchdog`, `brownout`, `panic`, `reset_pin`, `other` |
| `boot` | `true` on the first heartbeat after a restart, `false` afterwards. Use this, not `uptime`, to detect reboots. |

---

## Self-healing

- WiFi reconnects automatically; the firmware retries every 30 seconds as a fallback and reboots after 10 minutes without WiFi.
- The broker connection retries with a backoff from 2 seconds up to 1 minute. With WiFi up but no broker for 30 minutes, the gateway reboots.
- A 60 second task watchdog resets the board if the main loop hangs.

## Security

- TLS 1.2, verified against the broker's private CA only. A certificate from a public CA is rejected.
- `secrets.h` is excluded from version control.
- The broker ACL limits the gateway's account to its own telemetry and command topics.
- OTA is compiled in only when `OTA_PASSWORD` is defined, and requires that password.
