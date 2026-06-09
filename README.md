# Matronome

Matronome is an ESP32 metronome firmware built with ESP-IDF. It drives a seven-LED tempo rail, plays an optional buzzer click, stores user settings in NVS, and serves a small browser UI directly from the device.

## Features

- Adjustable tempo from 40 to 240 BPM.
- Common meter presets from 1/4 through 12/8.
- Seven-step LED sweep with per-LED enable switches.
- Passive PWM buzzer output with configurable click frequency and duration.
- First-beat accent click.
- Persistent metronome and Wi-Fi settings through NVS.
- SoftAP mode for direct setup, plus optional station mode for joining a local Wi-Fi network.
- Embedded web UI and JSON API served by the ESP32.

## Hardware

Default pin assignments are defined in `main/metronome_config.h`.

| Function | GPIO |
| --- | --- |
| LED 1 | GPIO18 |
| LED 2 | GPIO19 |
| LED 3 | GPIO21 |
| LED 4 | GPIO22 |
| LED 5 | GPIO23 |
| LED 6 | GPIO13 |
| LED 7 | GPIO14 |
| Buzzer | GPIO27 |

Both LEDs and buzzer are configured as active-high by default. The buzzer is configured for passive PWM output through LEDC.

## Requirements

- ESP32 development board.
- ESP-IDF with a compatible toolchain.
- USB cable and serial access to the board.

This project also includes a VS Code dev container based on `espressif/idf`, which can be used if you prefer a containerized ESP-IDF environment.

## Build and Flash

From an ESP-IDF shell:

```sh
idf.py set-target esp32
idf.py build
idf.py -p /dev/ttyUSB0 flash monitor
```

Replace `/dev/ttyUSB0` with the serial port for your board.

## Using the Web UI

After boot, the device starts a SoftAP named like:

```text
Matronome-XXXX
```

The default SoftAP password is:

```text
matro1234
```

Connect to that network and open:

```text
http://192.168.4.1/
```

The UI lets you start and stop the metronome, adjust tempo and meter, enable or disable sound, configure buzzer tone and duration, select active LEDs, scan Wi-Fi networks, and save station credentials.

When station credentials are saved, the ESP32 keeps the SoftAP available while also trying to connect to the selected Wi-Fi network.

## API

The embedded HTTP server exposes these endpoints:

| Method | Path | Description |
| --- | --- | --- |
| `GET` | `/api/state` | Read metronome, LED, buzzer, and Wi-Fi state. |
| `POST` | `/api/metronome` | Update tempo, meter, run state, sound, LED mask, and buzzer settings. |
| `GET` | `/api/wifi/scan` | Scan nearby Wi-Fi networks. |
| `POST` | `/api/wifi` | Save station SSID and password. |
| `POST` | `/api/wifi/clear` | Clear saved station credentials. |

Example metronome update:

```sh
curl -X POST http://192.168.4.1/api/metronome \
  -H "Content-Type: application/json" \
  -d '{"running":true,"bpm":120,"beats_per_measure":4,"beat_unit":4}'
```

## Project Layout

```text
.
|-- CMakeLists.txt
|-- main/
|   |-- main.c
|   |-- metronome.c
|   |-- led_control.c
|   |-- buzzer.c
|   |-- settings_store.c
|   |-- wifi_apsta.c
|   |-- web_ui.c
|   `-- ui/
|       |-- index.html
|       |-- app.css
|       `-- app.js
`-- sdkconfig
```

## Configuration Notes

- Hardware pins, tempo limits, buzzer limits, and SoftAP settings live in `main/metronome_config.h`.
- `sdkconfig` is intentionally left trackable so builds are reproducible across machines.
- `sdkconfig.old`, `build/`, and generated firmware artifacts are ignored by Git.

## Troubleshooting

- If flashing fails, confirm the serial port and board permissions.
- If the web UI does not load, connect to the SoftAP and try `http://192.168.4.1/`.
- If saved Wi-Fi credentials are wrong, use the web UI's clear Wi-Fi action or erase NVS with `idf.py erase-flash`.
