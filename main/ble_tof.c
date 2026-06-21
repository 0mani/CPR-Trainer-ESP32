/**
 * @file ble_tof.c
 * @brief NimBLE GATT server: one custom service, one notify characteristic
 *        carrying the ToF distance in millimetres (little-endian uint16).
 *
 * Handles advertising, connect/disconnect (re-advertise on drop), and
 * subscription tracking so notifications are only sent when a client is
 * actually listening.
 */
#include "ble_tof.h"
#include "app_config.h"
#include <string.h>

#include "esp_log.h"
#include "nvs_flash.h"

#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

static const char *TAG = "ble_tof";

/* 128-bit custom UUIDs (randomly generated for this demo).
 * Service: 0xA1B2... / Characteristic: 0xA1B3... */
static const ble_uuid128_t SVC_UUID = BLE_UUID128_INIT(
    0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0xb2, 0xa1, 0x00, 0x00);
static const ble_uuid128_t CHR_UUID = BLE_UUID128_INIT(
    0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0xb3, 0xa1, 0x00, 0x00);

static uint8_t  s_own_addr_type;
static uint16_t s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
static uint16_t s_chr_val_handle;
static bool     s_subscribed = false;

static void start_advertising(void);

/* GATT access callback: the characteristic is notify-only, so a direct read
 * just returns the last value isn't required; we keep it minimal. */
static int chr_access_cb(uint16_t conn, uint16_t attr,
                         struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    /* Notify-only characteristic; nothing to do for direct read/write. */
    return 0;
}

static const struct ble_gatt_svc_def gatt_svcs[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &SVC_UUID.u,
        .characteristics = (struct ble_gatt_chr_def[]) {
            {
                .uuid       = &CHR_UUID.u,
                .access_cb  = chr_access_cb,
                .flags      = BLE_GATT_CHR_F_NOTIFY,
                .val_handle = &s_chr_val_handle,
            },
            { 0 } /* terminator */
        },
    },
    { 0 } /* terminator */
};

static int gap_event_cb(struct ble_gap_event *event, void *arg)
{
    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status == 0) {
            s_conn_handle = event->connect.conn_handle;
            ESP_LOGI(TAG, "client connected");
        } else {
            ESP_LOGW(TAG, "connect failed; re-advertising");
            start_advertising();
        }
        return 0;

    case BLE_GAP_EVENT_DISCONNECT:
        ESP_LOGI(TAG, "client disconnected; re-advertising");
        s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
        s_subscribed  = false;
        start_advertising();
        return 0;

    case BLE_GAP_EVENT_SUBSCRIBE:
        if (event->subscribe.attr_handle == s_chr_val_handle) {
            s_subscribed = event->subscribe.cur_notify;
            ESP_LOGI(TAG, "notifications %s",
                     s_subscribed ? "enabled" : "disabled");
        }
        return 0;

    case BLE_GAP_EVENT_ADV_COMPLETE:
        start_advertising();
        return 0;

    default:
        return 0;
    }
}

static void start_advertising(void)
{
    struct ble_gap_adv_params adv_params = { 0 };
    struct ble_hs_adv_fields  fields     = { 0 };

    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    fields.name             = (uint8_t *)APP_BLE_DEVICE_NAME;
    fields.name_len         = strlen(APP_BLE_DEVICE_NAME);
    fields.name_is_complete = 1;

    int rc = ble_gap_adv_set_fields(&fields);
    if (rc != 0) {
        ESP_LOGE(TAG, "adv_set_fields failed: %d", rc);
        return;
    }

    adv_params.conn_mode = BLE_GAP_CONN_MODE_UND;
    adv_params.disc_mode = BLE_GAP_DISC_MODE_GEN;

    rc = ble_gap_adv_start(s_own_addr_type, NULL, BLE_HS_FOREVER,
                           &adv_params, gap_event_cb, NULL);
    if (rc != 0) {
        ESP_LOGE(TAG, "adv_start failed: %d", rc);
    } else {
        ESP_LOGI(TAG, "advertising as \"%s\"", APP_BLE_DEVICE_NAME);
    }
}

static void on_sync(void)
{
    int rc = ble_hs_util_ensure_addr(0);
    if (rc != 0) {
        ESP_LOGE(TAG, "ensure_addr failed: %d", rc);
        return;
    }
    rc = ble_hs_id_infer_auto(0, &s_own_addr_type);
    if (rc != 0) {
        ESP_LOGE(TAG, "infer_auto failed: %d", rc);
        return;
    }
    start_advertising();
}

static void on_reset(int reason)
{
    ESP_LOGW(TAG, "BLE host reset, reason=%d", reason);
}

static void host_task(void *param)
{
    nimble_port_run();            /* blocks until nimble_port_stop() */
    nimble_port_freertos_deinit();
}

esp_err_t ble_tof_start(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);

    ESP_ERROR_CHECK(nimble_port_init());

    ble_hs_cfg.sync_cb  = on_sync;
    ble_hs_cfg.reset_cb = on_reset;

    ble_svc_gap_init();
    ble_svc_gatt_init();

    int rc = ble_gatts_count_cfg(gatt_svcs);
    if (rc != 0) { return ESP_FAIL; }
    rc = ble_gatts_add_svcs(gatt_svcs);
    if (rc != 0) { return ESP_FAIL; }

    rc = ble_svc_gap_device_name_set(APP_BLE_DEVICE_NAME);
    if (rc != 0) { return ESP_FAIL; }

    nimble_port_freertos_init(host_task);
    return ESP_OK;
}

void ble_tof_notify(uint16_t distance_mm)
{
    if (!s_subscribed || s_conn_handle == BLE_HS_CONN_HANDLE_NONE) {
        return;   /* no listener — nothing to do */
    }

    uint8_t payload[2];
    payload[0] = (uint8_t)(distance_mm & 0xFF);        /* little-endian */
    payload[1] = (uint8_t)((distance_mm >> 8) & 0xFF);

    struct os_mbuf *om = ble_hs_mbuf_from_flat(payload, sizeof(payload));
    if (om == NULL) {
        return;
    }
    ble_gatts_notify_custom(s_conn_handle, s_chr_val_handle, om);
}

bool ble_tof_is_subscribed(void)
{
    return s_subscribed;
}
