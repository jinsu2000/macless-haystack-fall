"""Fall-event monitor for Macless Haystack.

The device reserves key index 0 as a "fall key". After a fall it advertises
only that key. This monitor polls the Find My network for the hashed fall key,
decrypts any new reports, and sends a push notification (Bark by default).

The fall private key is configured in data/config.ini. Only this single key
needs to live on the server; normal accessory private keys stay on the client.
"""

import base64
import hashlib
import json
import logging
import os
import struct
import threading
import time
from datetime import datetime

import requests
from cryptography.hazmat.primitives.asymmetric import ec
from cryptography.hazmat.primitives.ciphers.aead import AESGCM

import mh_config

logger = logging.getLogger()

APPLE_EPOCH_OFFSET = 978307200
FALL_STATE_FILE = "fall_state.json"
INITIAL_LOOKBACK_SECONDS = 10 * 60
MAX_SEEN_REPORTS = 200


def derive_adv_key(private_key_b64):
    """Return the 28-byte advertisement public key for a private key."""
    private_bytes = base64.b64decode(private_key_b64)
    if len(private_bytes) != 28:
        raise ValueError(f"Fall private key must be 28 bytes, got {len(private_bytes)}")
    private_value = int.from_bytes(private_bytes, "big")
    public_numbers = ec.derive_private_key(
        private_value, ec.SECP224R1()
    ).public_key().public_numbers()
    return public_numbers.x.to_bytes(28, "big")


def hashed_adv_key(adv_key):
    return base64.b64encode(hashlib.sha256(adv_key).digest()).decode("ascii")


def decrypt_report(payload_b64, private_key_b64):
    """Decrypt one Apple Find My location report payload.

    Mirrors macless_haystack/lib/findMy/decrypt_reports.dart:
      ECDH(secp224r1) -> ANSI X9.63 KDF(SHA-256) -> AES-128-GCM
    """
    payload = base64.b64decode(payload_b64)
    if len(payload) > 88:
        # Some reports contain an extra byte before the confidence byte.
        payload = payload[:4] + payload[5:]
    if len(payload) < 88:
        raise ValueError(f"Report payload too short: {len(payload)}")

    timestamp = int.from_bytes(payload[0:4], "big") + APPLE_EPOCH_OFFSET
    confidence = payload[4]
    ephemeral_key = payload[5:62]
    encrypted = payload[62:72]
    tag = payload[72:88]

    if not ephemeral_key or ephemeral_key[0] != 0x04:
        raise ValueError("Unsupported ephemeral public key encoding")

    private_value = int.from_bytes(base64.b64decode(private_key_b64), "big")
    private_key = ec.derive_private_key(private_value, ec.SECP224R1())
    ephemeral_public = ec.EllipticCurvePublicKey.from_encoded_point(
        ec.SECP224R1(), ephemeral_key
    )
    shared_key = private_key.exchange(ec.ECDH(), ephemeral_public)

    derived = hashlib.sha256(
        shared_key + struct.pack(">I", 1) + ephemeral_key
    ).digest()
    aes_key = derived[0:16]
    iv = derived[16:32]

    plaintext = AESGCM(aes_key).decrypt(iv, encrypted + tag, None)
    latitude = int.from_bytes(plaintext[0:4], "big", signed=True) / 10000000.0
    longitude = int.from_bytes(plaintext[4:8], "big", signed=True) / 10000000.0
    accuracy = plaintext[8]
    status = plaintext[9]

    battery = None
    if status & 0b00100000 or status > 0:
        battery = (status >> 6) & 0x03  # 0=ok, 1=medium, 2=low, 3=critical

    return {
        "timestamp": timestamp,
        "confidence": confidence,
        "latitude": latitude,
        "longitude": longitude,
        "accuracy": accuracy,
        "status": status,
        "battery": battery,
    }


def _load_auth():
    path = mh_config.getConfigFile()
    if not os.path.exists(path):
        raise RuntimeError("auth.json not found; start the endpoint once to register")
    with open(path, "r", encoding="utf-8") as handle:
        auth = json.load(handle)
    return auth["dsid"], auth["searchPartyToken"]


def _fetch_reports(hashed_key):
    from register import pypush_gsa_icloud

    data = {"search": [{"startDate": 1, "ids": [hashed_key]}]}
    with requests.post(
        "https://gateway.icloud.com/acsnservice/fetch",
        auth=_load_auth(),
        headers=pypush_gsa_icloud.generate_anisette_headers(),
        json=data,
        timeout=30,
    ) as response:
        response.raise_for_status()
        return response.json().get("results", [])


def _state_path():
    return os.path.join(mh_config.getConfigPath(), FALL_STATE_FILE)


def _load_state():
    path = _state_path()
    if not os.path.exists(path):
        return {"last_ts": 0, "seen": []}
    try:
        with open(path, "r", encoding="utf-8") as handle:
            state = json.load(handle)
        return {
            "last_ts": int(state.get("last_ts", 0)),
            "seen": list(state.get("seen", [])),
        }
    except (OSError, ValueError, TypeError):
        logger.warning("Could not read fall state, starting fresh")
        return {"last_ts": 0, "seen": []}


def _save_state(state):
    path = _state_path()
    tmp = path + ".tmp"
    state["seen"] = state["seen"][-MAX_SEEN_REPORTS:]
    with open(tmp, "w", encoding="utf-8") as handle:
        json.dump(state, handle)
    os.replace(tmp, path)


def _send_push(report, new_count):
    url = mh_config.getFallPushUrl()
    when = datetime.fromtimestamp(report["timestamp"]).strftime("%Y-%m-%d %H:%M:%S")
    maps = (
        f"https://maps.apple.com/?ll={report['latitude']:.6f},"
        f"{report['longitude']:.6f}&q=Fall"
    )
    body = (
        f"检测到跌倒\n"
        f"时间: {when}\n"
        f"位置: {report['latitude']:.6f}, {report['longitude']:.6f}\n"
        f"精度: {report['accuracy']} m\n"
        f"地图: {maps}"
    )
    if new_count > 1:
        body = f"发现 {new_count} 条跌倒报告\n" + body

    payload = {
        "title": "Macless Haystack 跌倒告警",
        "body": body,
        "level": "timeSensitive",
        "group": "fall",
        "sound": "alarm",
    }
    response = requests.post(url, json=payload, timeout=10)
    response.raise_for_status()
    logger.info("Fall push sent: %s", response.status_code)


def poll_once():
    private_key = mh_config.getFallPrivateKey()
    if not private_key:
        raise RuntimeError("fall_private_key is empty")

    adv_key = derive_adv_key(private_key)
    hashed_key = hashed_adv_key(adv_key)
    logger.debug("Checking fall key %s", hashed_key)

    reports = _fetch_reports(hashed_key)
    if not reports:
        return

    state = _load_state()
    min_ts = state["last_ts"]
    if min_ts == 0:
        min_ts = int(time.time()) - INITIAL_LOOKBACK_SECONDS

    seen = set(state["seen"])
    new_reports = []
    for entry in reports:
        payload = entry.get("payload")
        if not payload:
            continue
        payload_hash = hashlib.sha256(payload.encode("ascii")).hexdigest()
        if payload_hash in seen:
            continue

        raw_timestamp = int.from_bytes(
            base64.b64decode(payload)[0:4], "big"
        ) + APPLE_EPOCH_OFFSET
        if raw_timestamp < min_ts:
            continue

        try:
            report = decrypt_report(payload, private_key)
        except Exception as error:  # noqa: BLE001 - one bad report must not stop the loop
            logger.warning("Could not decrypt fall report: %s", error)
            continue

        report["payload_hash"] = payload_hash
        new_reports.append(report)
        seen.add(payload_hash)

    if not new_reports:
        return

    latest = max(new_reports, key=lambda item: item["timestamp"])
    _send_push(latest, len(new_reports))

    state["last_ts"] = max(item["timestamp"] for item in new_reports)
    state["seen"] = list(seen)
    _save_state(state)


def _monitor_loop():
    interval = max(10, mh_config.getFallPollInterval())
    while True:
        try:
            poll_once()
        except Exception as error:  # noqa: BLE001 - keep the monitor alive
            logger.warning("Fall monitor poll failed: %s", error)
        time.sleep(interval)


def start_fall_monitor():
    if not mh_config.getFallEnabled():
        logger.info("Fall monitor disabled")
        return

    private_key = mh_config.getFallPrivateKey()
    push_url = mh_config.getFallPushUrl()
    if not private_key:
        logger.warning("Fall monitor enabled but fall_private_key is empty")
        return
    if not push_url:
        logger.warning("Fall monitor enabled but fall_push_url is empty")
        return

    try:
        hashed_key = hashed_adv_key(derive_adv_key(private_key))
    except Exception as error:  # noqa: BLE001 - invalid config should be visible
        logger.error("Invalid fall_private_key: %s", error)
        return

    logger.info("Fall monitor enabled for hashed key %s", hashed_key)
    thread = threading.Thread(target=_monitor_loop, daemon=True, name="fall-monitor")
    thread.start()
