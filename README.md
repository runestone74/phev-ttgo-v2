# phev-ttgo v2 (previous MITSING-Link)

ESP-IDF v5.x firmware that bridges a **Mitsubishi Outlander PHEV** (car WiFi AP `REMOTE...`) to **MQTT** over **4G LTE Cat-1** or WiFi.
It is the successor of [phev-remote/phev-ttgo](https://github.com/phev-remote/phev-ttgo) (TTGO T-Call / SIM800 2G, 2020) and uses the
updated [phev-remote/phevcore](https://github.com/phev-remote/phevcore) (git submodule in `third_party/phevcore`, pinned to `4f4dfee`, March 2026).

It speaks the **same MQTT contract as v1**, so it pairs with [phev-hass-v2](https://github.com/runestone74/phev-hass-v2) (Home Assistant integration + dashboard), which also keeps supporting v1 modules that are still in the field. Updates, community discussion, and legacy module support are shared on [MITSING-Link on Facebook](https://www.facebook.com/mitsinglink/).

> Status: builds in CI for all three profiles and the protocol core is unit tested on the host. Not yet tested in a car.

## Board profiles

| Profile | Board | MCU | Uplink | GNSS | Notes |
|---|---|---|---|---|---|
| `t_sim7670g_s3` | LilyGO T-SIM7670G-S3 | ESP32-S3 (16 MB flash, PSRAM) | SIM7670G LTE Cat-1 (B1/3/7/8/20/28) | yes | Recommended |
| `t_sim_a7670e` | LilyGO T-SIM-A7670E | ESP32 | A7670E LTE Cat-1 (EU bands) | no (E-variant) | Closest to the old T-Call form factor |
| `wifi_only` | Any ESP32 / ESP32-S3 dev board | ESP32 | Home WiFi | no | For cars parked within home WiFi range |

Why LTE Cat-1 and not 5G: the bridge moves a few kbit/s of MQTT. 2G/3G are being shut down in many countries, and 5G/RedCap ESP32 boards are not yet affordable. Cat-1 is the long-lived, low-cost choice.

### Default pins (from LilyGO `utilities.h`, change in `idf.py menuconfig` -> *phev-ttgo v2*)

| Signal | T-SIM7670G-S3 | T-SIM-A7670E |
|---|---|---|
| ESP TX -> modem RX | GPIO11 | GPIO26 |
| ESP RX <- modem TX | GPIO10 | GPIO27 |
| PWRKEY | GPIO18 | GPIO4 |
| DTR / RI | GPIO9 / GPIO3 | GPIO25 / GPIO33 |
| RESET | GPIO17 | GPIO5 |
| Modem power enable | - | GPIO12 |
| GNSS enable | GPIO4 | - |
| 12 V divider ADC | GPIO5 (ADC1) | GPIO34 (ADC1) |
| Setup button | GPIO0 (BOOT) | GPIO0 (BOOT) |

## Wiring and 12 V protection

```
 Car 12 V (fused 2 A, ideally ignition/accessory or an always-on socket)
   |
   +--> 12 V -> 5 V buck converter (>= 2 A peak, LTE bursts) --> board USB-C / 5V pin
   |
   +--> R1 47 k --+-- R2 10 k --> GND          (ratio 5.7; 14.4 V -> 2.53 V at the ADC)
                  |
                  +--> 12 V ADC pin (add 100 nF to GND)
```

* Use a buck with low quiescent current (< 1 mA) since it may stay connected while parked.
* The **12 V guard** (`components/phev_v2_core/phev_v2_power.c`) never lets the module drain the starter battery:
  * `<= low_12v_sleep_mv` (default **11 800 mV**) -> deep sleep, wake every hour to re-check.
  * `<= critical_12v_mv` (default **11 400 mV**) -> radios off, deep sleep 6 h (also checked at boot before the modem is powered).
  * Recovery needs **+300 mV hysteresis** (e.g. back to normal at >= 12 100 mV). Out-of-range readings are treated as sensor faults.
  * When idle (no car updates or commands) for `idle_sleep_s` (default 600 s) the module deep-sleeps 15 min (30 min if the car AP is out of range). Active HVAC keeps it awake.
* Adjust the divider ratio with `CONFIG_PHEV_12V_DIVIDER_X1000`.

## MQTT contract (shared with v1 and phev-hass-v2)

Default prefix `/ttgo/devices`, device id e.g. `demo` (both configurable in the setup portal).

| Topic | Dir | Payload |
|---|---|---|
| `<prefix>/<id>/availability` | pub, retained | `online` on connect, LWT `offline` |
| `<prefix>/<id>/version` | pub, retained | e.g. `2.0.0` |
| `<prefix>/<id>/status` | pub, retained | JSON below |
| `<prefix>/<id>/commands` | sub | legacy v1 `{"requests":[...]}` |
| `<prefix>/<id>/control` | sub | `""` reboot, `forceota` HTTPS OTA, `sleep` deep sleep |
| `homeassistant/<component>/phev_<id>_<object>/config` | pub, retained | optional HA Discovery (battery, 12 V battery, HVAC mode, charging, connectivity) |

Status:

```json
{"schemaVersion":2,"status":{"dateSync":"2026-12-21T16:00:00Z",
 "battery":{"percent":78,"charging":false,"chargeTimeRemaining":0},
 "hvac":{"operating":false,"mode":"off","time":0},
 "battery12vMv":12650,
 "modem":{"rssiDbm":-78,"rat":"LTE","operator":"Example"},
 "doors":{"frontLeft":false,"frontRight":false,"rearLeft":false,"rearRight":false,"hood":false,"trunk":false,"locked":true},
 "lights":{"headlights":false,"parking":false,"hazard":false,"interior":false},
 "gps":{"lat":0.0,"lon":0.0,"accuracyM":0.0,"fix":false}}}
```

Unknown numbers are sent as `null`. Commands (exactly as v1 / phev-hass):

```json
{"requests":[{"updateRegister":{"register":2,"value":[33]}},{"operation":{"airCon":"on"}}]}
```

Register 2: `33` cool, `34` heat, `35` defrost (optional 2nd value = duration). Operations: `airCon`, `headLights`, `parkingLights` with `on`/`off`. Other registers are passed through to phevcore.

## Setup (no recompiling)

1. Flash (below) and power the board. On first boot (or hold **BOOT** for 5 s at power-up) it opens the WiFi AP **`PHEV-REMOTE-SETUP`** (password `phev-setup`, change via `CONFIG_PHEV_SETUP_AP_PASSWORD`).
2. Join it; the captive portal opens `http://192.168.4.1/`.
3. Enter device id, car WiFi SSID/password (`REMOTE...`, from the car's sticker/app pairing), APN (`YOUR_APN`) or home WiFi, MQTT URI (`mqtts://broker.example.com:8883`), user/password, topic prefix, 12 V thresholds and OTA URL. Settings are validated and stored in NVS.

## Meshtastic UART profile (`meshtastic_uart`)

No SIM and no IP uplink: an ESP32 in the car stays connected to the Outlander PHEV WiFi AP all the time and
talks to any **stock Meshtastic node** over a 3-wire UART. Home Assistant (`phev-hass-v2`, Meshtastic transport)
receives the same lines through the home node's MQTT JSON uplink.

### Wiring (3 wires)

![Meshtastic UART wiring](docs/images/meshtastic-wiring-uart.svg)

Full guide with board pin tables, Serial Module settings, 12 V power notes and troubleshooting: [docs/meshtastic-wiring.md](docs/meshtastic-wiring.md). System overview: [topology diagram](docs/images/meshtastic-system-topology.svg).

| ESP32 (default) | Meshtastic node |
|---|---|
| GPIO17 (TX) | Serial Module RXD pin |
| GPIO16 (RX) | Serial Module TXD pin |
| GND | GND |

3.3 V logic on both sides; do not connect 5 V to the data pins. Pins, UART port and baud rate are set in
`menuconfig` → *phev-ttgo v2* → *Meshtastic UART* (`PHEV_MESH_*`).

### Meshtastic Serial Module settings (node in the car)

- Serial Module: **enabled**, mode **`TEXTMSG`**, echo off.
- RXD/TXD GPIOs: the free pins on your node that you wired above.
- Baud: **38400** (default here; must match `CONFIG_PHEV_MESH_BAUD`).
- Use a **private encrypted channel** (own PSK) shared only by the car node and your home node; in TEXTMSG mode
  the Serial Module sends and receives on the primary channel (index 0).
- Home node: MQTT uplink with **JSON enabled** so the lines reach your broker.

### Text protocol (shared byte-for-byte with phev-hass-v2)

```
car -> mesh  PHEV S bat=<0..100|?> chg=<0|1> rem=<min> hvac=<0|1> mode=<off|cool|heat|defrost> t=<min> v12=<mV|?> lk=<0|1>
car -> mesh  PHEV A <cmd> ok  |  PHEV A <cmd> err=<pin|car|badcmd>
mesh -> car  PHEV C [pin=<PIN> ]<cmd>
```

`<cmd>`: `heat`, `cool`, `defrost`, `off`, `lights=on`, `lights=off`, `parking=on`, `parking=off`,
`status` (sends a fresh `PHEV S` line), `reboot`, `sleep`. A sender prefix such as `N0CALL-9: PHEV C heat` is
accepted. Example status line: `PHEV S bat=78 chg=0 rem=0 hvac=0 mode=off t=0 v12=12650 lk=1`.

The optional command PIN (`mesh_pin`, 0–16 letters/digits) and the periodic status interval
(`mesh_status_interval_s`, default 300 s) are set in the `PHEV-REMOTE-SETUP` captive portal and stored in NVS.
With a PIN set, commands without the matching `pin=` are answered `err=pin`. `err=car` means the car AP is
not reachable. The 12 V guard still applies: below the low/critical threshold the module deep-sleeps.

Build: `idf.py -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;boards/sdkconfig.meshtastic_uart" set-target esp32 build`.

## Build and flash

```bash
git clone --recursive <this repo> && cd phev-ttgo-v2
. $IDF_PATH/export.sh                 # ESP-IDF v5.3+
BOARD=t_sim7670g_s3 TARGET=esp32s3    # or t_sim_a7670e/esp32, wifi_only/esp32 (or esp32s3)
idf.py -B build_$BOARD -D SDKCONFIG=build_$BOARD/sdkconfig \
  -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;boards/sdkconfig.$BOARD" set-target $TARGET build
idf.py -B build_$BOARD -p /dev/ttyACM0 flash monitor
```

Host unit tests (no ESP-IDF needed): `make test`.

## TLS, OTA and rollback

* MQTT over TLS is verified with the ESP-IDF certificate bundle by default. For a self-signed broker, disable `PHEV_MQTT_USE_CRT_BUNDLE`, enable `PHEV_MQTT_CUSTOM_CA` and put your CA in `main/certs/mqtt_ca.pem`.
* Publish `forceota` to `<prefix>/<id>/control` to download `ota_url` (HTTPS only). The new image boots as *pending verify* and is only marked valid once it reaches the MQTT broker; otherwise the bootloader rolls back.

## Layout

```
components/phev_v2_core/   pure C: status/command JSON, register-29, HA discovery, modem parsers, 12 V guard, config validation
components/phevcore/       ESP-IDF wrapper for third_party/phevcore (submodule)
main/                      ESP-IDF app: modem_lte, mqtt_bridge, car_wifi, prov_portal, ota_https, power_adc, main
boards/                    sdkconfig overlays per board
tests/host_test.c          host unit tests (make test)
```

## Pairing with phev-hass-v2

Point phev-hass-v2 at the same broker and add the device id. It detects v2 modules by `schemaVersion: 2` / the `availability` topic and still handles v1 modules (status/events/register 29) on the same prefix. If you only want plain MQTT entities, leave *Home Assistant discovery* on in the portal.

## License

See upstream projects for their licenses (phevcore is included as a submodule).

## Support

If you find this project useful and want to support ongoing development, you can [buy me a coffee on Ko-fi](https://ko-fi.com/runestone74).
