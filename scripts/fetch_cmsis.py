#!/usr/bin/env python3
"""Fetch pinned register/core headers, not HAL/LL. Standard library only."""

import argparse
import hashlib
import json
from pathlib import Path
from urllib.request import urlopen

DEVICE = "c8e9a4a4f16b6d2cb2a2083cbe5161025280fb22"
CORE = "55b19837f5703e418ca37894d5745b1dc05e4c91"
ROOT = Path(__file__).resolve().parents[1]


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--destination", type=Path, default=ROOT / ".deps" / "cmsis")
    args = ap.parse_args()
    dest = args.destination
    include = dest / "include"
    include.mkdir(parents=True, exist_ok=True)
    specs = []
    for name in ("stm32f1xx.h", "stm32f103xb.h", "system_stm32f1xx.h"):
        specs.append(
            (
                include / name,
                f"https://raw.githubusercontent.com/STMicroelectronics/cmsis-device-f1/{DEVICE}/Include/{name}",
            )
        )
    for name in (
        "core_cm3.h",
        "cmsis_version.h",
        "cmsis_compiler.h",
        "cmsis_gcc.h",
        "mpu_armv7.h",
    ):
        specs.append(
            (
                include / name,
                f"https://raw.githubusercontent.com/ARM-software/CMSIS_5/{CORE}/CMSIS/Core/Include/{name}",
            )
        )
    specs.extend(
        [
            (
                dest / "STM32_LICENSE.md",
                f"https://raw.githubusercontent.com/STMicroelectronics/cmsis-device-f1/{DEVICE}/License.md",
            ),
            (
                dest / "ARM_LICENSE.txt",
                f"https://raw.githubusercontent.com/ARM-software/CMSIS_5/{CORE}/LICENSE.txt",
            ),
        ]
    )
    manifest = {"device_commit": DEVICE, "core_commit": CORE, "files": {}}
    for path, url in specs:
        with urlopen(url, timeout=45) as response:
            data = response.read()
        path.write_bytes(data)
        manifest["files"][path.name] = {
            "url": url,
            "sha256": hashlib.sha256(data).hexdigest(),
        }
        print(f"Downloaded {path.name}")
    (dest / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
    print(f"CMSIS headers ready: {include}")


if __name__ == "__main__":
    main()
