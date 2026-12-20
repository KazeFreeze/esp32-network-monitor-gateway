#!/usr/bin/env python3
"""Build and check the n8n workflow for the my-mosquitto broker.

    python3 n8n/migrate_to_mosquitto.py            # build + verify
    python3 n8n/migrate_to_mosquitto.py --verify   # only verify the output

Input:  n8n/live-export-2026-12-20.json  (CLI export of the live workflow)
Output: n8n/netmon-mosquitto.json

Both files hold the Telegram chat id and n8n account details, so neither is
committed. This script is the reviewable record of what changed.

The verification also reads the topics out of firmware/include/config.h and
checks both sides against the broker ACL, because the broker silently drops
anything published outside it.
"""
import copy
import json
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
SOURCE = HERE / "live-export-2026-12-20.json"
OUTPUT = HERE / "netmon-mosquitto.json"
FIRMWARE_CONFIG = HERE.parent / "firmware" / "include" / "config.h"

DEVICE_ID = "gw1"
BASE = f"netmon/{DEVICE_ID}"
TOPIC_MAP = {
    "home/wol/command": f"{BASE}/cmd",
    "home/wol/heartbeat": f"{BASE}/telemetry/heartbeat",
    "home/wol/scan/result": f"{BASE}/telemetry/scan",
    "home/wol/status": f"{BASE}/telemetry/ping",
}
CREDENTIAL = {"id": "REPLACE_WITH_CREDENTIAL_ID", "name": "my-mosquitto netmon-server"}

# Broker ACL (my-mosquitto README, Dynamic Security).
ACL = {
    "netmon-node": {
        "publish": ["netmon/+/telemetry", "netmon/+/telemetry/#", "netmon/+/status"],
        "subscribe": ["netmon/+/cmd"],
    },
    "netmon-server": {"publish": ["netmon/+/cmd"], "subscribe": ["netmon/#"]},
}


def matches(pattern, topic):
    """MQTT topic filter match. Good enough for concrete topics and for
    subscriptions that contain no wildcards of their own."""
    p, t = pattern.split("/"), topic.split("/")
    for i, part in enumerate(p):
        if part == "#":
            return True
        if i >= len(t) or (part != "+" and part != t[i]):
            return False
    return len(p) == len(t)


def allowed(account, action, topic):
    return any(matches(pattern, topic) for pattern in ACL[account][action])


def build(workflows):
    out = copy.deepcopy(workflows)
    wf = out[0]
    nodes = {n["name"]: n for n in wf["nodes"]}

    # 1. Broker migration: topics and credential on every MQTT node.
    for node in wf["nodes"]:
        if node["type"] == "n8n-nodes-base.mqtt":
            node["parameters"]["topic"] = TOPIC_MAP[node["parameters"]["topic"]]
        elif node["type"] == "n8n-nodes-base.mqttTrigger":
            node["parameters"]["topics"] = TOPIC_MAP[node["parameters"]["topics"]]
        else:
            continue
        node["credentials"]["mqtt"] = dict(CREDENTIAL)

    # Pinned test data (manual runs in the editor only) carries the old topic.
    for items in wf.get("pinData", {}).values():
        for item in items:
            topic = item.get("json", {}).get("topic")
            if topic in TOPIC_MAP:
                item["json"]["topic"] = TOPIC_MAP[topic]

    # 2. Reboot alert. The old test, uptime < 65, relied on the first heartbeat
    #    arriving 60 s after boot. It missed every reboot where WiFi or the
    #    broker took longer than that. The firmware now sends a heartbeat as
    #    soon as it connects and marks the first one after a restart with
    #    "boot": true, so test that flag instead.
    condition = nodes["If downed"]["parameters"]["conditions"]["conditions"][0]
    assert condition["leftValue"] == "={{ JSON.parse($json.message).uptime }}"
    condition["leftValue"] = "={{ JSON.parse($json.message).boot === true }}"
    condition["rightValue"] = True
    condition["operator"] = {"type": "boolean", "operation": "true", "singleValue": True}

    # 3. Bug fix: the usage hint told the user to send "off", but the check in
    #    "If notify_scan_complete" only recognises the string "false".
    params = nodes["Send settings format"]["parameters"]
    old = "notify_scan_complete off</code>"
    assert old in params["text"]
    params["text"] = params["text"].replace(old, "notify_scan_complete false</code>")

    return out


def changed_nodes(before, after):
    old = {n["id"]: n for n in before[0]["nodes"]}
    return sorted(n["name"] for n in after[0]["nodes"] if n != old[n["id"]])


def firmware_topics():
    text = FIRMWARE_CONFIG.read_text()
    macros = {"DEVICE_ID": DEVICE_ID}
    for name, body in re.findall(r"^#define\s+(TOPIC_\w+)\s+(.+?)\s*(?://.*)?$", text, re.M):
        value = ""
        for token in re.findall(r'"[^"]*"|\w+', body):
            value += token[1:-1] if token.startswith('"') else macros[token]
        macros[name] = value
    macros.pop("DEVICE_ID")
    macros.pop("TOPIC_BASE")
    return macros


def verify(workflows, source=None):
    errors = []
    wf = workflows[0]
    text = json.dumps(workflows)
    if "home/wol" in text:
        errors.append("old home/wol topic still present")
    if "HiveMQ" in text:
        errors.append("HiveMQ credential still referenced")

    mqtt_nodes = [n for n in wf["nodes"] if n["type"].startswith("n8n-nodes-base.mqtt")]
    print(f"{wf['name']}: {len(wf['nodes'])} nodes, {len(mqtt_nodes)} MQTT")
    for node in mqtt_nodes:
        trigger = node["type"].endswith("Trigger")
        topic = node["parameters"]["topics" if trigger else "topic"]
        action = "subscribe" if trigger else "publish"
        ok = allowed("netmon-server", action, topic)
        cred = node["credentials"]["mqtt"]
        print(f"  {'ok ' if ok else 'BAD'} {action:9} {topic:32} {node['name']}")
        if not ok:
            errors.append(f"{node['name']}: netmon-server may not {action} {topic}")
        if cred != CREDENTIAL:
            errors.append(f"{node['name']}: unexpected credential {cred}")

    fw = firmware_topics()
    print("firmware (netmon-node):")
    for name, topic in fw.items():
        action = "subscribe" if name == "TOPIC_CMD" else "publish"
        ok = allowed("netmon-node", action, topic)
        print(f"  {'ok ' if ok else 'BAD'} {action:9} {topic:32} {name}")
        if not ok:
            errors.append(f"firmware {name}: netmon-node may not {action} {topic}")

    # Every topic n8n uses must exist in the firmware, or the two never meet.
    used = {n["parameters"].get("topic") or n["parameters"].get("topics") for n in mqtt_nodes}
    for topic in sorted(used - set(fw.values())):
        errors.append(f"n8n topic {topic} is not defined in the firmware")

    if source is not None:
        src = source[0]
        if len(src["nodes"]) != len(wf["nodes"]) or src["connections"] != wf["connections"]:
            errors.append("node count or wiring differs from the live export")
        creds = lambda w, kind: [n.get("credentials", {}).get(kind) for n in w["nodes"]]
        for kind in ("telegramApi", "httpBearerAuth"):
            if creds(src, kind) != creds(wf, kind):
                errors.append(f"{kind} credentials differ from the live export")
        print("nodes changed vs live export:", ", ".join(changed_nodes(source, workflows)))

    for error in errors:
        print("ERROR:", error)
    return not errors


def main():
    source = json.loads(SOURCE.read_text()) if SOURCE.exists() else None
    if "--verify" not in sys.argv:
        if source is None:
            sys.exit(f"missing {SOURCE}")
        OUTPUT.write_text(json.dumps(build(source), indent=2, ensure_ascii=False) + "\n")
        print(f"wrote {OUTPUT.name}")
    ok = verify(json.loads(OUTPUT.read_text()), source)
    print("PASS" if ok else "FAIL")
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
