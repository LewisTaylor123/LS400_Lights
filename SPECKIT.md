# LS400 Lights Speckit (Current State)

This document describes what is currently implemented in this project.
It is not a future roadmap. It reflects the present behavior of the code.

## 1. Project Purpose

ESP32 firmware for controlling LS400 tail-light LED banks with:
- Vehicle input signals (DRL and BRAKE)
- Show mode switch input
- On-device Wi-Fi AP + web UI for live status and show mode control

## 2. Platform and Stack

- MCU/SDK: ESP32 with ESP-IDF (CMake project)
- RTOS: FreeRTOS
- LED control: LEDC PWM (8-bit duty, 1 kHz)
- Networking: ESP-IDF Wi-Fi in AP mode
- Web server: `esp_http_server`
- Storage: SPIFFS for static web files

Primary source file:
- `main/main.c`

## 3. GPIO and Signal Mapping

### 3.1 LED output banks (8 total)

Bank index to GPIO:
- 0 -> GPIO32
- 1 -> GPIO33
- 2 -> GPIO25
- 3 -> GPIO26
- 4 -> GPIO27
- 5 -> GPIO14
- 6 -> GPIO12
- 7 -> GPIO22

### 3.2 Input pins

- `DRL_PIN` = GPIO4
- `BRAKE_PIN` = GPIO5
- `FOG_PIN` = GPIO18 (declared, not used in active logic)
- `SHOW_MODE_SWITCH_PIN_1` = GPIO19 (used)
- `SHOW_MODE_SWITCH_PIN_2` = GPIO21 (declared, not used)
- `SHOW_MODE_SWITCH_PIN_3` = GPIO23 (declared, not used)

Configured input behavior:
- Inputs are configured as GPIO input mode
- Internal pulldown enabled
- Interrupts disabled

## 4. Brightness Model

- `BRIGHT = 255`
- `DIM = 30`
- PWM duty resolution: 8-bit (`0..255`)

## 5. Runtime Modes and Behavior

Global state:
- `selected_mode` (int), default `0`

Mode values:
- `0`: loop show effects (flicker then wave)
- `1`: random flicker only
- `2`: mexican wave only
- `3`: knight rider only

### 5.1 Normal mode behavior

Normal mode has priority when BRAKE is active, regardless of show switch state.

Rules:
- If BRAKE is HIGH:
  - Outer banks (0,1,6,7) -> `BRIGHT`
  - Inner banks (2,3,4,5) -> `DIM`
- Else if DRL is HIGH:
  - All 8 banks -> `DIM`
- Else:
  - All banks -> OFF

When normal-priority path is active, `selected_mode` is reset to `0`.

### 5.2 Show mode behavior

Show mode runs only when:
- show switch is HIGH
- BRAKE is LOW
- show effects are enabled (see fail-safe below)

Effects are implemented as non-blocking state-machine ticks (main loop remains responsive at 20 ms cadence).

- Mode `0`: loops a two-effect sequence:
  - random flicker cycle (~4 s)
  - mexican wave cycle (3 loops)
- Mode `1`: random flicker continuously
- Mode `2`: mexican wave continuously
- Mode `3`: knight rider continuously

When leaving show mode, effect state is reset immediately.

### 5.3 Fail-safe gating

On startup, show effects are disabled if SPIFFS, Wi-Fi AP, or HTTP server setup fails.

When show effects are disabled:
- firmware forces normal-mode path only
- `selected_mode` is held/reset to `0`

## 6. Boot/Init Sequence

`app_main()` init order:
1. `nvs_flash_init()`
2. `init_spiffs()`
3. `wifi_ap()`
4. `start_web()`
5. `init_pwm()`
6. `init_inputs()`
7. `set_all(0)`
8. Enter main control loop (20 ms delay per loop)

## 7. Wi-Fi AP Configuration (Current)

Configured in firmware:
- SSID: `POLICE UNDERCOVER UNIT 637`
- Password: `lexus123`
- Auth mode: WPA/WPA2 PSK
- Max stations: 5

## 8. HTTP Interface

Server runs on port `80`.

### 8.1 Routes

- `GET /`
  - Serves `/spiffs/index.html`
- `GET /showmode.html`
  - Serves `/spiffs/showmode.html`
- `GET /cmd?mode=<n>`
  - Sets `selected_mode` only for valid values `0..3`
  - Invalid mode values are ignored
- `GET /live`
  - Returns live JSON telemetry/state

### 8.2 `/live` response schema

JSON object fields:
- `b`: array of 8 PWM duty values (banks 0..7)
- `d`: DRL pin state (0/1)
- `k`: BRAKE pin state (0/1)
- `m`: show switch state (`1` if show switch HIGH, else `0`)
- `s`: `selected_mode` value

Example:
```json
{"b":[0,0,0,0,0,0,0,0],"d":0,"k":0,"m":0,"s":0}
```

## 9. Frontend Assets (SPIFFS)

Files:
- `spiffs/index.html`
- `spiffs/showmode.html`

Behavior summary:
- `index.html` visualizes 8 banks and polls `/live` for state updates
- `index.html` shows a Show Mode button only when show switch is active
- `showmode.html` sends mode commands via `/cmd?mode=n` and highlights active mode by polling `/live`

`index.html` live preview timing and transport (current implementation):
- Target poll interval: `20 ms` (`POLL_MS = 20`)
- Poll scheduler compensates for request time (`wait = max(0, POLL_MS - elapsed_request_time)`)
- Request uses cache bypass: `fetch('/live?t=<timestamp>', { cache: 'no-store' })`
- Failure handling: if a poll fails, it backs off for `120 ms` before retry (`FAIL_BACKOFF_MS = 120`)
- Preview transition timing: `.light` uses `60 ms` transitions for opacity/transform/box-shadow to reduce visual lag

## 10. Build and Flash Layout

Top-level CMake:
- Uses ESP-IDF project flow
- Calls `spiffs_create_partition_image(spiffs spiffs FLASH_IN_PROJECT)`

Partition table (`partitions.csv`):
- `nvs` data partition at `0x9000`, size `0x6000`
- `phy_init` at `0xf000`, size `0x1000`
- `factory` app partition at `0x10000`, size `1M`
- `spiffs` data partition at `0x110000`, size `900K`

## 11. Known Current Constraints

- No authentication/authorization on `/cmd`
- `FOG_PIN`, `SHOW_MODE_SWITCH_PIN_2`, and `_PIN_3` are declared but not integrated
- `idf.py` toolchain availability depends on local shell environment setup
