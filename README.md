# LS400 Lights (ESP32)

ESP32 firmware for LS400 tail-light control with:
- 8 PWM LED output banks
- DRL + BRAKE input handling
- Show mode switch and effects
- Built-in Wi-Fi AP + web UI hosted from SPIFFS

Main implementation is in `main/main.c`.

## Pin Mapping

LED bank outputs:
- Bank 0: GPIO32
- Bank 1: GPIO33
- Bank 2: GPIO25
- Bank 3: GPIO26
- Bank 4: GPIO27
- Bank 5: GPIO14
- Bank 6: GPIO12
- Bank 7: GPIO22

Inputs:
- `DRL_PIN`: GPIO4
- `BRAKE_PIN`: GPIO5
- `SHOW_MODE_SWITCH_PIN_1`: GPIO19 (active show switch)

Declared but currently unused in logic:
- `FOG_PIN`: GPIO18
- `SHOW_MODE_SWITCH_PIN_2`: GPIO21
- `SHOW_MODE_SWITCH_PIN_3`: GPIO23

## Behavior

Brightness levels:
- `BRIGHT = 255`
- `DIM = 30`

Normal driving priority:
- BRAKE logic always overrides show effects, even if the show switch is ON.

When in normal driving path:
- BRAKE active: outer banks bright, inner banks dim
- DRL active (no brake): all banks dim
- neither active: all banks off

When show switch is ON and BRAKE is OFF:
- Mode `0`: loop sequence (random flicker + mexican wave)
- Mode `1`: random flicker only
- Mode `2`: mexican wave only
- Mode `3`: knight rider only

Show effects are implemented as non-blocking state machines, so input changes are checked every main-loop tick (~20 ms).

## Wi-Fi and Web UI

The ESP32 starts in AP mode and hosts HTTP on port `80`.

Current AP credentials in firmware:
- SSID: `POLICE UNDERCOVER UNIT 637`
- Password: `lexus123`

Routes:
- `/` -> live light dashboard (`spiffs/index.html`)
- `/showmode.html` -> show mode control page (`spiffs/showmode.html`)
- `/cmd?mode=N` -> sets mode (`0..3`, invalid values ignored)
- `/live` -> JSON status/telemetry

## Build and Flash

Prereq: ESP-IDF installed and exported in your shell.

From project root:

```bash
idf.py set-target esp32
idf.py build
idf.py -p /dev/tty.usbserial-XXXX flash monitor
```

Notes:
- SPIFFS assets in `spiffs/` are built into a flash image automatically by CMake.
- Partition layout is defined in `partitions.csv`.

## Project Files

- `main/main.c`: firmware logic
- `spiffs/index.html`: live cluster UI
- `spiffs/showmode.html`: mode selector UI
- `SPECKIT.md`: detailed current-state implementation spec
