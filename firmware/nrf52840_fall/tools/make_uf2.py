#!/usr/bin/env python3
"""Convert a PlatformIO nRF52840 firmware.hex into a UF2 file.

Usage:
  python tools/make_uf2.py .pio/build/promicro_nrf52840/firmware.hex

Copy the resulting firmware.uf2 to the UF2 drive exposed by the Pro Micro
nRF52840 bootloader (double-tap reset).
"""

import argparse
import os
import subprocess
import sys
from pathlib import Path

NRF52840_FAMILY = "0xADA52840"


def find_uf2conv() -> Path | None:
    candidates = []
    core_dir = os.environ.get("PLATFORMIO_CORE_DIR")
    if core_dir:
        candidates.append(Path(core_dir))
    candidates.append(Path.home() / ".platformio")

    for base in candidates:
        path = (
            base
            / "packages"
            / "framework-arduinoadafruitnrf52"
            / "tools"
            / "uf2conv"
            / "uf2conv.py"
        )
        if path.exists():
            return path
    return None


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("hex_file", type=Path)
    parser.add_argument("output", type=Path, nargs="?")
    args = parser.parse_args()

    if not args.hex_file.exists():
        print(f"Not found: {args.hex_file}", file=sys.stderr)
        return 1

    uf2conv = find_uf2conv()
    if uf2conv is None:
        print(
            "uf2conv.py not found. Install the Adafruit nRF52 PlatformIO "
            "framework or convert the hex manually.",
            file=sys.stderr,
        )
        return 1

    output = args.output or args.hex_file.with_name("firmware.uf2")
    subprocess.check_call(
        [
            sys.executable,
            str(uf2conv),
            str(args.hex_file),
            "-f",
            NRF52840_FAMILY,
            "-c",
            "-o",
            str(output),
        ]
    )
    print(f"Wrote {output}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
