/**
 * @file vl53l0x.h
 * @brief Minimal VL53L0X time-of-flight sensor driver for ESP-IDF.
 *
 * Provides single-shot ranging over I2C. Intentionally small: it covers
 * device identification, the data-init sequence, and single measurements with
 * range-status checking. Continuous mode and full SPAD/tuning calibration are
 * out of scope for this demo (see README).
 */
#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"
#include "driver/i2c_master.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Default 7-bit I2C address of the VL53L0X. */
#define VL53L0X_I2C_ADDR_DEFAULT 0x29

/** Opaque device handle. */
typedef struct {
    i2c_master_dev_handle_t dev;   /**< I2C device handle (bus-managed). */
    uint8_t  stop_variable;        /**< Captured during init, used per range. */
    bool     initialized;
} vl53l0x_t;

/** Result of a single ranging measurement. */
typedef struct {
    uint16_t distance_mm;  /**< Measured distance in millimetres. */
    uint8_t  range_status; /**< 0 == valid; non-zero == sensor range error. */
    bool     valid;        /**< Convenience flag: true when range_status == 0. */
} vl53l0x_measurement_t;

/**
 * @brief Attach the sensor to an existing I2C master bus and initialise it.
 *
 * @param dev      Out: device handle, populated on success.
 * @param bus      An already-configured I2C master bus handle.
 * @param i2c_addr 7-bit device address (use VL53L0X_I2C_ADDR_DEFAULT).
 * @return ESP_OK on success, or an esp_err_t describing the failure.
 */
esp_err_t vl53l0x_init(vl53l0x_t *dev, i2c_master_bus_handle_t bus, uint8_t i2c_addr);

/**
 * @brief Perform one single-shot ranging measurement (blocking).
 *
 * @param dev  Initialised device handle.
 * @param out  Out: measurement result.
 * @return ESP_OK if a measurement completed (check out->valid for range
 *         validity), ESP_ERR_TIMEOUT if the sensor did not signal completion.
 */
esp_err_t vl53l0x_read_single(vl53l0x_t *dev, vl53l0x_measurement_t *out);

#ifdef __cplusplus
}
#endif
