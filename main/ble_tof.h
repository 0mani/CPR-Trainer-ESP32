/**
 * @file ble_tof.h
 * @brief NimBLE GATT server exposing the ToF distance as a notify characteristic.
 */
#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Initialise the NimBLE stack, register the GATT service, and start
 *        advertising. Returns once the host is configured; advertising begins
 *        from the NimBLE host task.
 */
esp_err_t ble_tof_start(void);

/**
 * @brief Push the latest distance to a subscribed client via GATT notify.
 *
 * Safe to call even when no client is connected/subscribed — it is a no-op in
 * that case. Value is sent as a little-endian uint16 (millimetres).
 *
 * @param distance_mm latest measured distance in mm.
 */
void ble_tof_notify(uint16_t distance_mm);

/** @return true when a client is connected and has enabled notifications. */
bool ble_tof_is_subscribed(void);

#ifdef __cplusplus
}
#endif
