# Meshtastic wiring (`meshtastic_uart` profile)

How to wire an ESP32 running **phev-ttgo-v2** (profile `meshtastic_uart`) to a stock **Meshtastic** node, and how that node reaches Home Assistant.
All pin numbers and settings below are the firmware defaults from `main/Kconfig.projbuild` and `boards/sdkconfig.meshtastic_uart`.

> **3.3 V TTL logic only.** Never connect a 5 V UART to the data pins. TX crosses to RX, RX crosses to TX, and GND must be shared.

## 1. Hardware wiring

![Meshtastic UART Wiring](images/meshtastic-wiring-uart.svg)

### Wire-by-wire

| # | ESP32 pin | Meshtastic node pin | Signal | Wire colour (suggested) | Notes |
|---|---|---|---|---|---|
| 1 | GPIO17 (UART1 TX) | Serial Module **RXD** | ESP32 → node data | Blue | `CONFIG_PHEV_MESH_TX_GPIO=17` |
| 2 | GPIO16 (UART1 RX) | Serial Module **TXD** | node → ESP32 data | Green | `CONFIG_PHEV_MESH_RX_GPIO=16` |
| 3 | GND | GND | Common ground | Black | Required. Without it nothing works. |
| 4 | 5V (or USB) | 5V (or USB) | Power | Red | Both boards from the same buck converter output. |
| 5 | GPIO34 (optional) | n/a | 12 V sense (ADC) | Amber | Optional battery monitor, see [section 4](#4-power-and-12-v-automotive-notes). |

Firmware settings (all in `idf.py menuconfig` → *phev-ttgo v2* → *Meshtastic UART*):

| Kconfig symbol | Default | Meaning |
|---|---|---|
| `PHEV_BOARD_MESHTASTIC_UART` | selected by the profile | Enables the profile |
| `PHEV_MESH_UART_PORT` | `1` | UART peripheral (UART1) |
| `PHEV_MESH_TX_GPIO` | `17` | ESP TX → Meshtastic RXD |
| `PHEV_MESH_RX_GPIO` | `16` | ESP RX ← Meshtastic TXD |
| `PHEV_MESH_BAUD` | `38400` | Must match the Meshtastic Serial Module baud (8 data bits, no parity, 1 stop bit, no flow control) |
| `PHEV_12V_ADC_GPIO` | `34` in this profile (`-1` disables) | 12 V divider input |
| `PHEV_12V_DIVIDER_X1000` | `5700` | Divider ratio 5.7 (47 kΩ / 10 kΩ) |

> GPIO16 and GPIO17 are used by the in-package PSRAM on ESP32-WROVER modules. On such a board pick other free pins in `menuconfig`
> (and use the same pins on the Meshtastic side of the table above). GPIO34 is input-only, which is what the ADC needs.

## 2. System topology

![Meshtastic System Topology](images/meshtastic-system-topology.svg)

The ESP32 stays on the Outlander PHEV Wi-Fi access point (`REMOTE…`). It prints `PHEV S` status lines to the car Meshtastic node and
executes `PHEV C` commands it reads from it; the node carries them over a private LoRa channel to your home node, which uplinks them
as MQTT JSON to Home Assistant (`phev-hass-v2`, Meshtastic transport). The full text protocol is documented in the
[README](../README.md#meshtastic-uart-profile-meshtastic_uart).

## 3. Meshtastic node side

### 3.1 Pins on popular boards (typical examples)

> **Verify against your board's silkscreen and schematic before wiring.** These are common choices, not guarantees; revisions differ.
> Whatever pins you pick, enter the same two numbers in the Meshtastic Serial Module (`serial.rxd` / `serial.txd`).
> Meshtastic names the pins from the *node's* point of view: **RXD** is where the node receives (wire it to ESP32 TX), **TXD** is where it transmits (wire it to ESP32 RX).

| Board | Serial Module RXD (← ESP32 TX GPIO17) | Serial Module TXD (→ ESP32 RX GPIO16) | Source / remarks |
|---|---|---|---|
| LilyGO **T-Beam** v1.1 | GPIO 13 | GPIO 14 | Listed as "recommended" in the [Meshtastic Serial Module docs](https://meshtastic.org/docs/configuration/module/serial/#device-gpio-pin-reference); an alternative header pair there is RXD 35 / TXD 15 |
| **RAK4631** WisBlock + RAK19007 | RXD1 = 15 | TXD1 = 16 | From the same Meshtastic page. Set GPS Mode to `Not_Present` for this combination. On other RAK19003 variants the docs use RXD0 = 19 / TXD0 = 20 |
| **Heltec WiFi LoRa 32 V3** | GPIO 33 | GPIO 34 | Not in the Meshtastic table. These are free header pins on V3 (the firmware's GPS UART uses them). Avoid GPIO 19/20 (USB) and 43/44 (console). **Check your header.** |
| LilyGO **T-LoRa V2.1-1.6** | GPIO 13 | GPIO 14 | Not in the Meshtastic table. Free GPIOs when the SD slot is unused. LoRa uses 5/18/19/23/26/27/32/33, I²C 21/22. **Check your header.** |

### 3.2 Serial Module settings

Set these on the **car** node (Android/iOS app, web client or CLI):

| Setting | Value |
|---|---|
| Serial module | **Enabled** |
| Mode | **`TEXTMSG`** |
| Echo | **OFF** |
| RXD GPIO / TXD GPIO | the two pins from the table above |
| Baud | **38400** (`BAUD_DEFAULT` is 38400) |
| Override console serial port | Off |
| Primary channel (index 0) | A **private channel with its own PSK**, shared only by the car node and your home node. In `TEXTMSG` mode the module uses the primary channel. |

CLI example (replace the pin numbers with yours, here the T-Beam pair):

```bash
meshtastic --set serial.enabled true --set serial.mode TEXTMSG --set serial.echo false \
           --set serial.rxd 13 --set serial.txd 14 --set serial.baud BAUD_38400
```

Home node: Wi-Fi/Ethernet, **MQTT uplink enabled with JSON enabled**, same channel PSK, and "uplink enabled" on that channel.
Use placeholders like `!a1b2c3d4` for node IDs and `N0CALL-9` for example sender names in anything you publish.

## 4. Power and 12 V automotive notes

* **Fuse:** put a **1 A** inline fuse in the +12 V feed (OBD-II pin 16, or any fused 12 V tap). 1 A is enough for this profile because there is no LTE modem. The LTE profiles in the README use 2 A.
* **Buck converter:** a 12 V → 5 V automotive-grade converter, **2 A or more**, with low idle current (< 1 mA) because it may stay connected while parked. Power **both** boards from its 5 V output (USB or 5V pin).
* **Common ground:** buck GND, ESP32 GND and Meshtastic GND must all be the same node, plus the direct GND wire in the UART link (wire 3).
* **Logic level:** the ESP32 and nRF52/ESP32-based Meshtastic nodes are 3.3 V devices. Do not feed 5 V into RXD/TXD or any GPIO.
* **Optional 12 V battery monitor (GPIO34):** a divider of **R1 47 kΩ** (to fused +12 V) and **R2 10 kΩ** (to GND) gives ratio 5.7, so 14.4 V → 2.53 V at the pin, inside the ADC range configured in `main/power_adc.c` (12 dB attenuation). Add **100 nF** from the ADC node to GND. A **3.3 V Zener** to GND is an optional extra clamp (use a small leakage-grade part). The values must match `CONFIG_PHEV_12V_DIVIDER_X1000=5700`; if you use other resistors, change that number (ratio × 1000).
* **12 V guard:** below 11 800 mV (`low_12v_sleep_mv`) the module deep-sleeps, below 11 400 mV (`critical_12v_mv`) it sleeps longer, with +300 mV hysteresis to recover. Details in the README.
* Connect the LoRa antenna before powering a Meshtastic node.

## 5. Troubleshooting checklist

| Symptom | Check |
|---|---|
| No `PHEV S` lines reach the mesh | Swap the TX/RX pair (ESP32 GPIO17 must go to node **RXD**, GPIO16 to node **TXD**). Check the common GND wire. Confirm the Serial Module is **Enabled**. |
| Garbage characters / nothing parsed | Baud must be **38400** on both sides (`CONFIG_PHEV_MESH_BAUD` and the Serial Module). Both sides 8N1. |
| Node receives nothing from the ESP32 | Serial Module **mode must be `TEXTMSG`** (not `SIMPLE`), and the RXD pin number set in Meshtastic must be the pin you wired. |
| Commands from the mesh are ignored | Send `PHEV C <cmd>` on the **primary channel**; if a PIN is set use `PHEV C pin=<PIN> <cmd>`. An `err=pin` / `err=car` ack means wrong PIN / car Wi-Fi not reachable. |
| Messages repeat or loop | Serial Module **Echo must be OFF**. |
| Works on the bench, dead in the car | Check the 12 V guard: a low battery (< 11 800 mV) puts the ESP32 into deep sleep. Check fuse and buck output (5 V under load). |
| Home Assistant sees nothing | Home node MQTT uplink + **JSON enabled**, same PSK/channel on both nodes, broker reachable. |
| Random resets / boot failures | Wrong boot-strap pin used (GPIO0/2/12/15 on ESP32) or GPIO16/17 clashing with PSRAM. Use other pins. |
| 5V present but the node is hot / dead | Possible 5 V on a logic pin: disconnect and measure with a multimeter before reconnecting. |

Watch the ESP32 log with `idf.py monitor`; the line `Meshtastic UART1 @38400 baud, TX 17 RX 16` confirms the pins in use, and every received command logs `cmd '<name>' result <n>`.
