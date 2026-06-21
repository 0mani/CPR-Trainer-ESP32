# ESP32 BLE ToF Distance Streamer

A small, self-contained ESP-IDF project that reads distance from a **VL53L0X
time-of-flight sensor** over I2C and streams the live measurements to any BLE
client (phone, tablet, or desktop) over a custom GATT service.

It is intentionally compact and readable — the goal is to show clean embedded
firmware structure end to end: a hardware driver, a FreeRTOS task design, and a
BLE GATT server, wired together the way a production firmware project would be.

> Built and tested on ESP-IDF **v5.2**. Single ESP32 dev board + one VL53L0X
> breakout — no other hardware required.

---

## What this demonstrates

- **I2C sensor driver** — a minimal-but-correct VL53L0X driver (init, single-shot
  ranging, range-status handling) written from scratch against the device's
  register interface, kept in its own reusable component.
- **FreeRTOS task design** — a dedicated sensor-sampling task feeding a BLE
  notify task through a thread-safe queue, with clean separation of concerns.
- **BLE GATT server** — a custom service exposing distance as a notify
  characteristic, using the NimBLE stack, with proper advertising,
  connect/disconnect handling, and notification subscription.
- **Defensive firmware practices** — bounded queues, range-status checks,
  reconnect-safe notifications, and no busy-waiting.

This mirrors the kind of work I do professionally: sensor acquisition + BLE
streaming for connected devices (including medical training hardware, where a
ToF sensor measures compression depth).

---

## Architecture

```
 VL53L0X (I2C)          ESP32                         BLE client
 ───────────      ┌──────────────────┐          ┌────────────────┐
  distance   ──▶  │  sensor_task     │          │  Phone / app   │
  (single-     I2C│   reads @ 20 Hz  │          │  subscribes to │
   shot range)    │        │         │   BLE    │  notifications │
                  │     xQueue        │  notify  │                │
                  │        ▼         │  ──────▶ │  live distance │
                  │  ble_notify_task │          │   (mm)         │
                  └──────────────────┘          └────────────────┘
```

- `sensor_task` performs a single-shot ranging cycle on the VL53L0X, validates
  the range status, and pushes the result (mm) onto a FreeRTOS queue.
- `ble_notify_task` blocks on the queue and, if a client is subscribed, sends a
  GATT notification with the latest reading.

Decoupling the two through a queue means sensor timing and BLE timing never
block each other — the same pattern used when sensor sampling and connectivity
must run independently.

---

## Hardware

| Part            | Notes                                              |
|-----------------|----------------------------------------------------|
| ESP32 dev board | Any ESP32 (tested on ESP32-WROOM-32 DevKitC)       |
| VL53L0X module  | Common GY-VL53L0X breakout                          |
| Jumper wires    | 4 wires                                            |

### Wiring (default pins — change in `main/app_config.h`)

| VL53L0X | ESP32       |
|---------|-------------|
| VCC     | 3V3         |
| GND     | GND         |
| SDA     | GPIO 21     |
| SCL     | GPIO 22     |

The VL53L0X is a 2.8 V part; most breakout boards include a regulator and level
shifting so 3V3 from the ESP32 is fine. Check your specific board.

---

## Build & flash

Requires [ESP-IDF v5.2](https://docs.espressif.com/projects/esp-idf/en/v5.2/).

```bash
# configure target (once)
idf.py set-target esp32

# build, flash, and watch the serial log
idf.py build
idf.py -p /dev/ttyUSB0 flash monitor
```

On boot you should see the sensor initialise and begin logging distances, and
the device will advertise as **`ESP32-ToF`**.

---

## Trying it from a phone

Use any BLE scanner app (e.g. **nRF Connect** on iOS/Android):

1. Scan and connect to **`ESP32-ToF`**.
2. Open the custom service (UUID in `main/ble_tof.c`).
3. Enable notifications on the distance characteristic.
4. Move your hand in front of the sensor — the value (distance in mm, as a
   little-endian `uint16`) updates live.

---

## Project layout

```
esp32-ble-tof-demo/
├── CMakeLists.txt
├── README.md
├── LICENSE
├── sdkconfig.defaults          # enables NimBLE, sets log level
├── components/
│   └── vl53l0x/                # reusable I2C sensor driver
│       ├── CMakeLists.txt
│       ├── include/vl53l0x.h
│       └── vl53l0x.c
└── main/
    ├── CMakeLists.txt
    ├── app_config.h            # pins, sample rate, device name
    ├── main.c                  # init + task creation
    ├── ble_tof.h
    └── ble_tof.c               # NimBLE GATT server
```

---

## Notes & limitations

This is a focused demo, not a product. Deliberately out of scope (but
straightforward to add): VL53L0X continuous-ranging mode, calibration/offset
correction, multiple sensors on one bus via XSHUT, bonding/pairing security,
and OTA updates. Happy to discuss any of these.

## License

MIT — see [LICENSE](LICENSE).
