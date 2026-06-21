/**
 * @file main.c
 * @brief Entry point. Brings up the I2C bus and the VL53L0X, starts the BLE
 *        GATT server, and wires two FreeRTOS tasks together through a queue:
 *
 *          sensor_task  --(distance mm)-->  xQueue  -->  ble_notify_task
 *
 * Keeping sensor sampling and BLE notification on separate tasks means neither
 * blocks the other: a slow BLE stack operation can never stall sampling, and a
 * sensor timeout can never stall the radio.
 */
#include "app_config.h"
#include "ble_tof.h"
#include "vl53l0x.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "driver/i2c_master.h"
#include "esp_log.h"

static const char *TAG = "app";

static QueueHandle_t s_distance_queue;
static vl53l0x_t     s_sensor;

/* Periodically range the sensor and push valid readings onto the queue. */
static void sensor_task(void *arg)
{
    TickType_t last_wake = xTaskGetTickCount();
    const TickType_t period = pdMS_TO_TICKS(APP_SAMPLE_PERIOD_MS);

    for (;;) {
        vl53l0x_measurement_t m;
        esp_err_t err = vl53l0x_read_single(&s_sensor, &m);

        if (err == ESP_OK && m.valid) {
            /* Non-blocking send; if the consumer is behind, drop the oldest. */
            if (xQueueSend(s_distance_queue, &m.distance_mm, 0) == errQUEUE_FULL) {
                uint16_t discard;
                xQueueReceive(s_distance_queue, &discard, 0);
                xQueueSend(s_distance_queue, &m.distance_mm, 0);
            }
            ESP_LOGI(TAG, "distance = %u mm", m.distance_mm);
        } else if (err == ESP_OK) {
            ESP_LOGD(TAG, "out-of-range (status %u)", m.range_status);
        } else {
            ESP_LOGW(TAG, "read failed: %s", esp_err_to_name(err));
        }

        vTaskDelayUntil(&last_wake, period);
    }
}

/* Block on the queue and forward each reading to BLE notify. */
static void ble_notify_task(void *arg)
{
    uint16_t distance_mm;
    for (;;) {
        if (xQueueReceive(s_distance_queue, &distance_mm, portMAX_DELAY) == pdTRUE) {
            ble_tof_notify(distance_mm);
        }
    }
}

static esp_err_t i2c_bus_init(i2c_master_bus_handle_t *bus_out)
{
    i2c_master_bus_config_t bus_cfg = {
        .clk_source                   = I2C_CLK_SRC_DEFAULT,
        .i2c_port                     = APP_I2C_PORT,
        .scl_io_num                   = APP_I2C_SCL_GPIO,
        .sda_io_num                   = APP_I2C_SDA_GPIO,
        .glitch_ignore_cnt            = 7,
        .flags.enable_internal_pullup = true,
    };
    return i2c_new_master_bus(&bus_cfg, bus_out);
}

void app_main(void)
{
    /* 1. I2C bus */
    i2c_master_bus_handle_t bus;
    ESP_ERROR_CHECK(i2c_bus_init(&bus));

    /* 2. Sensor */
    esp_err_t err = vl53l0x_init(&s_sensor, bus, VL53L0X_I2C_ADDR_DEFAULT);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "sensor init failed (%s) — check wiring/address",
                 esp_err_to_name(err));
        return;   /* nothing useful to do without the sensor */
    }

    /* 3. Queue between the two tasks */
    s_distance_queue = xQueueCreate(APP_QUEUE_LEN, sizeof(uint16_t));
    if (s_distance_queue == NULL) {
        ESP_LOGE(TAG, "queue alloc failed");
        return;
    }

    /* 4. BLE */
    ESP_ERROR_CHECK(ble_tof_start());

    /* 5. Tasks (pinned to core 1; the NimBLE host runs on core 0) */
    xTaskCreatePinnedToCore(sensor_task,     "sensor", 4096, NULL, 5, NULL, 1);
    xTaskCreatePinnedToCore(ble_notify_task, "ble_tx", 4096, NULL, 4, NULL, 1);

    ESP_LOGI(TAG, "running: sampling at %d Hz, advertising as \"%s\"",
             APP_SAMPLE_RATE_HZ, APP_BLE_DEVICE_NAME);
}
