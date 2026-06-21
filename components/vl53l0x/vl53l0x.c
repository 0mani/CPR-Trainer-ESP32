/**
 * @file vl53l0x.c
 * @brief VL53L0X single-shot ranging driver (ESP-IDF i2c_master API).
 *
 * The VL53L0X has no public register map in its datasheet; the register
 * constants below are the well-known values used by ST's published API and
 * the widely-used open implementations. This driver implements just enough of
 * the data-init + single-ranging flow to get reliable distance readings, with
 * explicit timeouts and range-status reporting rather than silent failure.
 */
#include "vl53l0x.h"
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "vl53l0x";

/* --- Register addresses (subset used for single-shot ranging) --- */
#define REG_SYSRANGE_START                  0x00
#define REG_RESULT_INTERRUPT_STATUS         0x13
#define REG_RESULT_RANGE_STATUS             0x14
#define REG_SYSTEM_INTERRUPT_CLEAR          0x0B
#define REG_MSRC_CONFIG_CONTROL             0x60
#define REG_IDENTIFICATION_MODEL_ID         0xC0
#define REG_VHV_CONFIG_PAD_SCL_SDA_EXTSUP   0x89
#define REG_I2C_MODE                        0x88

#define VL53L0X_EXPECTED_MODEL_ID           0xEE
#define RANGE_TIMEOUT_MS                    50

/* --- Low-level I2C helpers --------------------------------------------- */

static esp_err_t reg_write_u8(vl53l0x_t *d, uint8_t reg, uint8_t val)
{
    uint8_t buf[2] = { reg, val };
    return i2c_master_transmit(d->dev, buf, sizeof(buf), pdMS_TO_TICKS(50));
}

static esp_err_t reg_read(vl53l0x_t *d, uint8_t reg, uint8_t *data, size_t len)
{
    return i2c_master_transmit_receive(d->dev, &reg, 1, data, len,
                                       pdMS_TO_TICKS(50));
}

static esp_err_t reg_read_u8(vl53l0x_t *d, uint8_t reg, uint8_t *val)
{
    return reg_read(d, reg, val, 1);
}

static esp_err_t reg_read_u16(vl53l0x_t *d, uint8_t reg, uint16_t *val)
{
    uint8_t b[2];
    esp_err_t err = reg_read(d, reg, b, 2);
    if (err == ESP_OK) {
        *val = ((uint16_t)b[0] << 8) | b[1];   /* device is big-endian */
    }
    return err;
}

/* --- Public API -------------------------------------------------------- */

esp_err_t vl53l0x_init(vl53l0x_t *dev, i2c_master_bus_handle_t bus, uint8_t i2c_addr)
{
    if (!dev || !bus) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(dev, 0, sizeof(*dev));

    i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address  = i2c_addr,
        .scl_speed_hz    = 400000,
    };
    esp_err_t err = i2c_master_bus_add_device(bus, &cfg, &dev->dev);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "failed to add I2C device: %s", esp_err_to_name(err));
        return err;
    }

    /* Confirm we are actually talking to a VL53L0X before going further. */
    uint8_t model_id = 0;
    err = reg_read_u8(dev, REG_IDENTIFICATION_MODEL_ID, &model_id);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "model-id read failed: %s", esp_err_to_name(err));
        return err;
    }
    if (model_id != VL53L0X_EXPECTED_MODEL_ID) {
        ESP_LOGE(TAG, "unexpected model id 0x%02X (expected 0x%02X)",
                 model_id, VL53L0X_EXPECTED_MODEL_ID);
        return ESP_ERR_NOT_FOUND;
    }

    /* Data init: select 2.8 V I/O and capture the stop variable used to
     * bracket each ranging cycle. This is the minimal subset of ST's
     * DataInit() needed for reliable single-shot operation. */
    uint8_t v = 0;
    reg_read_u8(dev, REG_VHV_CONFIG_PAD_SCL_SDA_EXTSUP, &v);
    reg_write_u8(dev, REG_VHV_CONFIG_PAD_SCL_SDA_EXTSUP, v | 0x01); /* 2.8V */

    reg_write_u8(dev, REG_I2C_MODE, 0x00);   /* standard I2C */
    reg_write_u8(dev, 0x80, 0x01);
    reg_write_u8(dev, 0xFF, 0x01);
    reg_write_u8(dev, 0x00, 0x00);
    reg_read_u8(dev, 0x91, &dev->stop_variable);
    reg_write_u8(dev, 0x00, 0x01);
    reg_write_u8(dev, 0xFF, 0x00);
    reg_write_u8(dev, 0x80, 0x00);

    /* Disable signal-rate-check limit (MSRC) for a simpler default profile. */
    uint8_t msrc = 0;
    reg_read_u8(dev, REG_MSRC_CONFIG_CONTROL, &msrc);
    reg_write_u8(dev, REG_MSRC_CONFIG_CONTROL, msrc | 0x12);

    dev->initialized = true;
    ESP_LOGI(TAG, "VL53L0X initialised at 0x%02X", i2c_addr);
    return ESP_OK;
}

esp_err_t vl53l0x_read_single(vl53l0x_t *dev, vl53l0x_measurement_t *out)
{
    if (!dev || !dev->initialized || !out) {
        return ESP_ERR_INVALID_ARG;
    }

    /* Kick off a single-shot range, bracketed by the stop variable. */
    reg_write_u8(dev, 0x80, 0x01);
    reg_write_u8(dev, 0xFF, 0x01);
    reg_write_u8(dev, 0x00, 0x00);
    reg_write_u8(dev, 0x91, dev->stop_variable);
    reg_write_u8(dev, 0x00, 0x01);
    reg_write_u8(dev, 0xFF, 0x00);
    reg_write_u8(dev, 0x80, 0x00);

    reg_write_u8(dev, REG_SYSRANGE_START, 0x01);

    /* Wait for the start bit to clear (ranging accepted), with a timeout. */
    int64_t start = esp_timer_get_time();
    uint8_t sysrange = 0x01;
    do {
        if ((esp_timer_get_time() - start) > RANGE_TIMEOUT_MS * 1000) {
            ESP_LOGW(TAG, "timeout waiting for range start");
            return ESP_ERR_TIMEOUT;
        }
        if (reg_read_u8(dev, REG_SYSRANGE_START, &sysrange) != ESP_OK) {
            return ESP_FAIL;
        }
    } while (sysrange & 0x01);

    /* Wait for the data-ready interrupt status. */
    start = esp_timer_get_time();
    uint8_t int_status = 0;
    do {
        if ((esp_timer_get_time() - start) > RANGE_TIMEOUT_MS * 1000) {
            ESP_LOGW(TAG, "timeout waiting for measurement");
            return ESP_ERR_TIMEOUT;
        }
        if (reg_read_u8(dev, REG_RESULT_INTERRUPT_STATUS, &int_status) != ESP_OK) {
            return ESP_FAIL;
        }
    } while ((int_status & 0x07) == 0);

    /* Range result lives at RESULT_RANGE_STATUS + 10 (big-endian mm). */
    uint16_t mm = 0;
    esp_err_t err = reg_read_u16(dev, REG_RESULT_RANGE_STATUS + 10, &mm);
    if (err != ESP_OK) {
        return err;
    }

    /* The upper bits of RESULT_RANGE_STATUS encode the device range status. */
    uint8_t range_status_reg = 0;
    reg_read_u8(dev, REG_RESULT_RANGE_STATUS, &range_status_reg);
    uint8_t range_status = (range_status_reg >> 3) & 0x0F;

    /* Clear the interrupt so the next measurement can run. */
    reg_write_u8(dev, REG_SYSTEM_INTERRUPT_CLEAR, 0x01);

    out->distance_mm  = mm;
    out->range_status = range_status;
    out->valid        = (range_status == 0);
    return ESP_OK;
}
