# Design notes

Short rationale for the engineering choices in this project — the kind of
reasoning that matters more than the line count.

## Two tasks, one queue

Sampling and transmitting are decoupled on purpose. `sensor_task` owns the
sensor's timing (a fixed 20 Hz cadence via `vTaskDelayUntil`, which avoids
drift), and `ble_notify_task` owns the radio. They communicate through a
bounded `xQueue`. Consequences:

- A slow or blocked BLE operation can never stall sensor sampling.
- A sensor timeout can never stall the radio.
- Back-pressure is explicit: if the consumer falls behind, `sensor_task` drops
  the **oldest** queued sample and enqueues the newest, so a subscriber always
  sees fresh data rather than a growing backlog of stale readings.

## Range-status, not just distance

`vl53l0x_read_single()` returns the device's range status alongside the
distance, and `sensor_task` only forwards `valid` readings. Out-of-range or
failed measurements are logged, not streamed — a connected client never
receives a misleading "0 mm" or stale value.

## Bounded waits everywhere

Every wait on the sensor has an explicit timeout (`RANGE_TIMEOUT_MS`), so a
wiring fault or a wedged sensor surfaces as a logged warning instead of a hung
task. No unbounded busy-loops.

## Notify-only, subscription-aware

The BLE characteristic is notify-only and `ble_tof_notify()` is a no-op unless
a client is both connected and subscribed. On disconnect the device
automatically re-advertises, so reconnection needs no power cycle.

## Why NimBLE

NimBLE is the smaller of the two ESP-IDF host stacks and is sufficient for a
single-service peripheral like this. Bluedroid would also work but carries more
footprint than this demo needs.

## Deliberately out of scope

Continuous-ranging mode, VL53L0X SPAD/offset calibration, multi-sensor XSHUT
addressing, pairing/bonding security, and OTA. Each is a reasonable next step;
none is needed to demonstrate the core sensor-to-BLE pipeline.
