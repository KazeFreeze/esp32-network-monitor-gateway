# ESP32 Network Monitor / Wake-on-LAN Gateway

An ESP32 that sits on your home network and bridges it to an MQTT broker, so you can wake, ping, and scan devices from anywhere. Designed to work with automation platforms like n8n or Home Assistant.

For a full writeup on how this was built, see the [blog post](https://bernardtapiru.com/posts/projects/esp32-n8n-gateway). The post describes the first version, which used HiveMQ Cloud; the firmware now targets a self-hosted Mosquitto broker.

## Key Features

- **Dual-sweep ARP scanner**: finds every device on the subnet, including phones and laptops in WiFi power save, in about 45 seconds without blocking anything else.
- **Device identity**: reports DHCP broadcasts from joining clients and answers targeted mDNS reverse lookups for private addresses on the local subnet.
- **Wake-on-LAN over MQTT**: send a magic packet to any local device with a JSON command.
- **Presence signal**: a retained `online` / `offline` status with an MQTT Last Will, plus a heartbeat with signal strength, heap, and the reason for the last reset.
- **Self-healing**: task watchdog, reconnect with backoff, and a reboot when WiFi or the broker stay unreachable.
- **Secure by default**: TLS 1.2 pinned to the broker's private CA, per-account topic ACLs on the broker, password-protected OTA.

## Hardware & Build

- **Controller**: ESP32 dev board (supports both 40 MHz and 26 MHz crystals)
- **Network**: 2.4 GHz WiFi, DHCP. Reserve an address for it on the router if you want it fixed.
- **Firmware**: Arduino framework with PlatformIO, in `firmware/`

```sh
cd firmware
cp include/secrets.h.example include/secrets.h   # then fill it in
pio run                                          # build
pio run -t upload                                # flash over USB
pio device monitor
```

`secrets.h` needs `WIFI_SSID`, `WIFI_PASS`, `MQTT_SERVER`, `MQTT_PORT`, `MQTT_USER` and `MQTT_PASS`. Everything else (device id, topics, timings, TX power) has a default in `include/config.h`.

Run `pio test -e native` from `firmware/` for the host-side packet and command tests. These need no board or credentials.

For a staged rollout, the reception-only build at commit `a6da41b` reports `dhcp_seen` in the heartbeat. Check that it increases when another client rejoins WiFi. The full listener in 2.1.0 adds `dhcp_pub` and DHCP reports. Firmware 2.2.0 also supports the `mdns` command.

### OTA updates

Define `OTA_PASSWORD` in `secrets.h` and flash once over USB. After that:

```sh
NETMON_OTA_PASSWORD='the same password' pio run -e esp32dev-ota -t upload
```

The gateway announces itself as `netmon-gw1.local`. If mDNS does not resolve, add `--upload-port <ip>`. The computer's firewall must accept an incoming TCP connection from the ESP32 during the upload.

## MQTT Interface

The gateway listens for JSON commands on `netmon/gw1/cmd` and publishes under `netmon/gw1/telemetry/` and `netmon/gw1/status`. See the [MQTT API Reference](./docs/README.md) for every topic and payload.

```json
{ "cmd": "scan" }
```

To ask one device for its local name, send this command and match the echoed IP on `netmon/gw1/telemetry/mdns`. An empty `host` with no error means the gateway obtained no name.

```json
{ "cmd": "mdns", "ip": "192.168.1.31" }
```

## n8n workflow

`n8n/n8n_complete_final.json` is the original sanitized export for HiveMQ Cloud and the old `home/wol/...` topics.

To move a live workflow to the Mosquitto broker, export it with the n8n CLI to `n8n/live-export-2026-12-20.json` and run:

```sh
python3 n8n/migrate_to_mosquitto.py
```

This writes `n8n/netmon-mosquitto.json` and checks every MQTT node, and the firmware's topics, against the broker ACL. Neither JSON file is committed, because a live export contains the Telegram chat id and n8n account details.

In n8n, create an MQTT credential named `my-mosquitto netmon-server`:

| Field | Value |
|---|---|
| Protocol | `mqtts` |
| Host / Port | `mqtt.bernardtapiru.com` / `8883` |
| Username | `netmon-server` |
| Client ID | leave empty |
| SSL | on, with the broker's CA certificate (`ca/ca.crt` from my-mosquitto) |

Leave the client id empty so that n8n generates a random one per connection. Every MQTT trigger opens its own connection, and with a fixed client id they would keep disconnecting each other.

## License

MIT — see [LICENSE](LICENSE) for details.
