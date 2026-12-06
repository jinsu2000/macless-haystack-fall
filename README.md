# Macless-Haystack Fall Detection

![last commit](https://img.shields.io/github/last-commit/jinsu2000/macless-haystack-fall)
[![License: AGPL v3](https://img.shields.io/badge/License-AGPL_v3-blue.svg)](https://www.gnu.org/licenses/agpl-3.0)
![firmware](https://img.shields.io/badge/firmware-nRF52840-informational)

A wrist-worn fall detector built on top of [Macless-Haystack](https://github.com/dchristl/macless-haystack). It keeps the normal Apple Find My location tracking, and adds a fall event path:

1. An **ADXL362** accelerometer on the wrist detects a fall.
2. The **nRF52840** starts a local buzzer and switches its Find My advertisement to a reserved **fall key**.
3. Any nearby Apple device uploads the encrypted location report through the Find My network.
4. The self-hosted endpoint polls that fall key, decrypts the report, and sends a **Bark push notification** to an iPhone with the location.

> **This is a research prototype, not a medical device.**
> A fall alert is only delivered if an Apple device happens to see the fall key afterwards. It is not real-time and it is not a replacement for an emergency call system.

<p align="center">
  <img src="images/dashboard_web.png" width="500" />
</p>

## Table of Contents

- [How it works](#how-it-works)
- [Features](#features)
- [Hardware](#hardware)
- [Quick start](#quick-start)
  - [1. Generate keys](#1-generate-keys)
  - [2. Build and flash the firmware](#2-build-and-flash-the-firmware)
  - [3. Run the endpoint](#3-run-the-endpoint)
  - [4. Configure the fall alert](#4-configure-the-fall-alert)
  - [5. Import keys into the client](#5-import-keys-into-the-client)
- [Fall detection](#fall-detection)
- [Repository layout](#repository-layout)
- [Limitations](#limitations)
- [Credits](#credits)
- [License](#license)

## How it works

```text
ADXL362 ──SPI──> nRF52840 ──BLE Offline Finding──> Apple devices ──> iCloud
                     │                                                 │
                     └── local buzzer                                  ▼
                                                          endpoint polls fall key
                                                          (ECDH + AES-GCM)
                                                                     │
                                                                     ▼
                                                           Bark push → iPhone
```

The firmware normally rotates keys 1..N-1 like the upstream project. Key **index 0** is reserved and is never used during normal tracking. After a fall it advertises key 0 for a configurable period and beeps locally. The endpoint only needs the private key for key 0 to decrypt fall reports; all other private keys stay in the client.

This project does **not** create a certified Find My accessory and does **not** make the device appear in Apple's built-in Find My app. The alert is delivered by your own endpoint and a push app such as Bark.

## Features

- Wrist-oriented threshold fall detection with a local buzzer and a cancel button
- Reserved fall key that is only advertised after a fall
- Server-side fall report decryption and Bark push with an Apple Maps link
- Existing Flutter web/Android client still works for normal location history
- No iOS application required for the alert itself
- PlatformIO firmware for Pro Micro nRF52840 (Adafruit/UF2-compatible bootloader)
- Key generation, keyfile-to-header, fall-key extraction and UF2 helper tools

## Hardware

| Part | Recommended | Notes |
|---|---|---|
| MCU board | **Pro Micro nRF52840** | Adafruit nRF52 / UF2-compatible bootloader recommended |
| Accelerometer | **ADXL362** | Ultra-low power, SPI, 2 µA at 100 Hz, configured for ±4 g |
| Buzzer | Active buzzer | Drive through an NPN transistor or MOSFET; never directly from a GPIO |
| Button | Momentary push button | Cancels the alarm; connect to GND, internal pull-up |
| Battery | Small LiPo or CR2477 | A CR2032 may not supply the buzzer peak current |
| Enclosure | Wrist strap / pendant | The buzzer needs an opening; a sealed waterproof case will muffle it |

The ADXL362 is configured for **±4 g / 100 Hz** (2 mg/LSB). The ±2 g range would saturate before the 2 g impact threshold.

### Wiring

Defaults are in [`firmware/nrf52840_fall/src/board_config.h`](firmware/nrf52840_fall/src/board_config.h). Adjust them for your Pro Micro variant.

| ADXL362 | Pro Micro |
|---|---|
| VCC | 3.3 V |
| GND | GND |
| SCLK | SPI SCK |
| MOSI | SPI MOSI |
| MISO | SPI MISO |
| CS | D10 |
| INT1 | D9 |
| Buzzer | D6 (through a transistor) |
| Button | D5 to GND |

## Quick start

### 1. Generate keys

Requirements: Python 3 and `cryptography`.

```bash
pip install cryptography
python generate_keys.py -n 2 -p MYTAG
```

`-n 2` is the minimum: key 0 is the fall key and key 1 is the normal tracking key. More normal keys improve key rotation but increase firmware power consumption.

Convert the keyfile into the firmware header:

```bash
python firmware/nrf52840_fall/tools/keyfile_to_header.py \
  output/MYTAG_keyfile firmware/nrf52840_fall/src/keys.h
```

> `output/` is recreated on every `generate_keys.py` run. Keep `output/MYTAG_devices.json` private and never commit it. It contains the private keys used by the client.

### 2. Build and flash the firmware

Install PlatformIO, then:

```bash
pio run -d firmware/nrf52840_fall
```

For a Pro Micro with a UF2 bootloader, double-tap reset to mount the drive and copy the UF2:

```bash
python firmware/nrf52840_fall/tools/make_uf2.py \
  firmware/nrf52840_fall/.pio/build/promicro_nrf52840/firmware.hex
```

If your board uses the Adafruit serial DFU bootloader instead, `pio run -d firmware/nrf52840_fall -t upload` may work.

If your Pro Micro is not Adafruit/UF2 compatible, change `board` in [`platformio.ini`](firmware/nrf52840_fall/platformio.ini) and the pins in `board_config.h`.

### 3. Run the endpoint

The upstream `christld/macless-haystack` Docker image does **not** contain this fork's fall monitor. Build the endpoint from this repository:

```bash
docker network create mh-network

docker run -d --restart always --name anisette \
  -p 6969:6969 \
  --volume anisette-v3_data:/home/Alcoholic/.config/anisette-v3 \
  --network mh-network \
  dadoum/anisette-v3-server

docker build -f endpoint/Dockerfile -t macless-haystack-fall endpoint

docker run -it --restart unless-stopped --name macless-haystack \
  -p 6176:6176 \
  -v mh_data:/app/endpoint/data \
  --network mh-network \
  macless-haystack-fall
```

The first run asks for your Apple ID, password and SMS 2FA. When you see `serving at port 6176 over HTTP`, restart it in the background:

```bash
docker restart macless-haystack
```

### 4. Configure the fall alert

Extract the fall key material from the generated devices file:

```bash
python firmware/nrf52840_fall/tools/extract_fall_key.py \
  output/MYTAG_devices.json
```

Edit the endpoint configuration:

```bash
docker exec -it macless-haystack nano /app/endpoint/data/config.ini
```

Set:

```ini
fall_enabled=true
fall_private_key=<fall_private_key from the tool>
fall_poll_interval=60
fall_push_url=https://api.day.app/<your-bark-device-key>
```

Restart the endpoint:

```bash
docker restart macless-haystack
```

The log prints the hashed fall key on startup. It should match `fall_hashed_key` from the extraction tool. Only the fall key private key is stored on the server; normal tracking keys remain in the client.

Bark is used through its HTTP API. Any service that accepts a JSON POST with `title` and `body` can be adapted in [`endpoint/fall_monitor.py`](endpoint/fall_monitor.py).

### 5. Import keys into the client

Import `output/MYTAG_devices.json` into the existing Flutter web or Android client and set the endpoint URL if it is not on the same host.

- Android: build or use the existing upstream APK.
- Web: run `flutter build web` inside `macless_haystack/` and host the result.
- iOS: there is no iOS client in this repository. The iPhone receives the fall alert through Bark; the notification contains an Apple Maps link.

## Fall detection

The firmware uses a threshold state machine optimized for wrist placement:

| Parameter | Value | Reason |
|---|---|---|
| Impact | **2.0 g** | Wrist-watch studies use a 2 g trigger for elderly/light falls |
| Free fall | **0.6 g** | A wrist may not reach the 0.5 g used for waist sensors |
| Post-impact orientation change | **50°** | Reduces false positives from ordinary wrist rotation |
| Post-impact wait | **1.5 s** | Allows posture/stillness confirmation |
| Detection window | **4 s** | Covers impact plus post-impact assessment |
| Activity wake-up | **500 mg** | Avoids waking on every small hand movement |
| ADC range / ODR | **±4 g / 100 Hz** | Captures impacts above 2 g with 2 mg/LSB resolution |

A 1 Hz orientation sample provides the pre-impact reference. A fall is reported when an impact is followed by a sufficient orientation change, or when free fall is followed by impact and stillness. The button cancels the buzzer and returns to normal tracking.

Thresholds are a starting point, not a medical-grade classifier. Tune them with real data:

1. Perform simulated falls: forward, backward, lateral, from a chair.
2. Perform daily activities: walking, sitting, standing, waving, clapping, lying down, bending over, taking off a jacket.
3. Record peak acceleration, minimum free-fall value, orientation change and post-impact stillness.
4. If false positives are high, raise the impact threshold to 2.2–2.5 g or the angle to 55–60°.
5. If false negatives are high, lower the impact threshold to 1.8 g or relax free fall to 0.7–0.8 g.

Wrist placement is one of the hardest positions for accelerometer-only fall detection. A 6-axis IMU or a trained model may be needed if false alarms remain high.

## Repository layout

```text
endpoint/
  fall_monitor.py          # fall key polling, ECDH/AES-GCM decryption, Bark push
  mh_endpoint.py           # Find My report proxy and startup hook
  data/config.ini          # fall_enabled / fall_private_key / push URL
firmware/
  nrf52840_fall/           # new wrist fall-detection firmware
    src/adxl362.*          # ADXL362 SPI driver
    src/main.cpp           # fall state machine and fall key advertising
    src/board_config.h     # pin assignment
    tools/                 # key header, fall key extraction, UF2 helper
  nrf5x/                   # upstream nRF51/nRF52 firmware
  ESP32/                   # upstream ESP32 firmware
macless_haystack/          # Flutter web/Android client
generate_keys.py           # keypair generator (fall key = index 0)
```

## Limitations

- **Not real-time.** A report requires an Apple device near the wearer after the fall. Indoors with no Apple devices, or in remote areas, no report is uploaded.
- **No official Find My app support.** The device is not a certified Find My accessory. Use this project's endpoint/client or the Bark notification.
- **No downlink.** The device cannot receive commands through the Find My network.
- **Wrist false positives.** Hand movement can look like an impact. Test and tune before relying on it.
- **Not a medical device.** Do not use it as the only emergency response for an elderly or high-risk person.
- **Apple protocol risk.** Find My behavior is unofficial and can change; using it may have terms-of-service implications.
- **Key handling.** The fall key private key is stored on the server. Protect the Docker volume and do not commit `devices.json` or real keys. The `keys.h` in this repository is a placeholder.
- **Board variants.** Pro Micro nRF52840 clones can differ in pin mapping and bootloader. Verify the pins and UF2 start address before flashing.

## Credits

This project builds on the work of:

- [Macless-Haystack](https://github.com/dchristl/macless-haystack) and [OpenHaystack](https://github.com/seemoo-lab/openhaystack)
- [Biemster's FindMy](https://github.com/biemster/FindMy)
- [Positive Security's Find You](https://github.com/positive-security/find-you)
- [acalatrava's OpenHaystack firmware](https://github.com/acalatrava/openhaystack-firmware)
- The [WEDA-FALL](https://github.com/joaojtmarques/WEDA-FALL) wrist dataset and the wrist fall-detection studies referenced in the firmware thresholds

## License

[AGPL v3](https://www.gnu.org/licenses/agpl-3.0)

## Disclaimer

This repository is for research and education purposes only. The use of this code is your responsibility. The authors take no responsibility or liability for how you use the source code. By using any file in this repository, you agree to use it at your own risk.
