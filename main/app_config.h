/**
 * @file app_config.h
 * @brief Build-time configuration. Change pins / rate / name here only.
 */
#pragma once

/* I2C bus wiring */
#define APP_I2C_PORT        0
#define APP_I2C_SDA_GPIO    21
#define APP_I2C_SCL_GPIO    22
#define APP_I2C_FREQ_HZ     400000

/* Sensor sampling */
#define APP_SAMPLE_RATE_HZ  20          /* 20 Hz -> 50 ms period */
#define APP_SAMPLE_PERIOD_MS (1000 / APP_SAMPLE_RATE_HZ)

/* BLE advertised device name */
#define APP_BLE_DEVICE_NAME "ESP32-ToF"

/* Depth-of-queue between sensor task and BLE task */
#define APP_QUEUE_LEN       8
