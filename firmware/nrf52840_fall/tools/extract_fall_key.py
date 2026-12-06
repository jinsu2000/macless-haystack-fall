#!/usr/bin/env python3
"""Print the fall key material from a Macless Haystack PREFIX_devices.json.

The fall key is key index 0, which is the first entry in additionalKeys.
The printed private key goes into endpoint/data/config.ini as
fall_private_key. The hash is only for verification.
"""

import argparse
import base64
import hashlib
import json
import sys
from pathlib import Path

from cryptography.hazmat.primitives.asymmetric import ec


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("devices_json", type=Path)
    args = parser.parse_args()

    data = json.loads(args.devices_json.read_text(encoding="utf-8"))
    if not isinstance(data, list) or not data:
        print("Unexpected devices.json format", file=sys.stderr)
        return 1

    accessory = data[0]
    additional = accessory.get("additionalKeys") or []
    if not additional:
        print("No additionalKeys found; generate at least 2 keys", file=sys.stderr)
        return 1

    private_key_b64 = additional[0]
    private_bytes = base64.b64decode(private_key_b64)
    private_value = int.from_bytes(private_bytes, "big")
    public_numbers = ec.derive_private_key(
        private_value, ec.SECP224R1()
    ).public_key().public_numbers()
    adv_key = public_numbers.x.to_bytes(28, "big")
    hashed = base64.b64encode(hashlib.sha256(adv_key).digest()).decode()

    print(f"fall_private_key={private_key_b64}")
    print(f"fall_hashed_key={hashed}")
    print("Put fall_private_key into endpoint/data/config.ini and set fall_enabled=true")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
