#include <stdbool.h>
#include <stdint.h>
#include <stdatomic.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_pm.h"
#include "esp_bt.h"
#include "esp_bt_main.h"
#include "esp_gap_ble_api.h"
#include "esp_gatts_api.h"
#include "esp_hidd.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_io.h"
#include "bsp_display.h"
#include "app_state.h"
#include "ui_render.h"

static const char *TAG = "voice_button";
static const char *NAME = "AI Passport Voice";
static esp_hidd_dev_t *hid;
static atomic_bool authenticated;
static atomic_bool hid_started;
static atomic_bool adv_configured;
static atomic_uint connection_epoch;
static esp_bd_addr_t peer_address;
static adc_oneshot_unit_handle_t adc;
static adc_cali_handle_t calibration;

// Standard 8-byte HID keyboard input report (ID 1) + 1-byte LED output.
static const uint8_t keyboard_map[] = {
    0x05,0x01, 0x09,0x06, 0xa1,0x01, 0x85,0x01,
    0x05,0x07, 0x19,0xe0, 0x29,0xe7, 0x15,0x00, 0x25,0x01,
    0x75,0x01, 0x95,0x08, 0x81,0x02,
    0x95,0x01, 0x75,0x08, 0x81,0x03,
    0x95,0x05, 0x75,0x01, 0x05,0x08, 0x19,0x01, 0x29,0x05, 0x91,0x02,
    0x95,0x01, 0x75,0x03, 0x91,0x03,
    0x95,0x06, 0x75,0x08, 0x15,0x00, 0x25,0x65,
    0x05,0x07, 0x19,0x00, 0x29,0x65, 0x81,0x00, 0xc0
};
static esp_hid_raw_report_map_t maps[] = {{.data = keyboard_map, .len = sizeof(keyboard_map)}};
static esp_ble_adv_params_t advertising = {
    .adv_int_min = 0x40, .adv_int_max = 0x80, .adv_type = ADV_TYPE_IND,
    .own_addr_type = BLE_ADDR_TYPE_PUBLIC, .channel_map = ADV_CHNL_ALL,
    .adv_filter_policy = ADV_FILTER_ALLOW_SCAN_ANY_CON_ANY
};

static void advertise(void) {
    if (atomic_load(&hid_started) && atomic_load(&adv_configured)) {
        esp_err_t e = esp_ble_gap_start_advertising(&advertising);
        ESP_LOGI(TAG, "Advertising request: %s", esp_err_to_name(e));
    }
}

static void request_low_power_conn_params(esp_bd_addr_t bda) {
    esp_ble_conn_update_params_t params = {0};
    memcpy(params.bda, bda, sizeof(esp_bd_addr_t));
    params.min_int = 24;   // 30 ms
    params.max_int = 40;   // 50 ms
    params.latency = 4;    // Skip up to 4 empty idle intervals; wake immediately on TX
    params.timeout = 400;  // 4.0 s supervision timeout
    esp_err_t e = esp_ble_gap_update_conn_params(&params);
    ESP_LOGI(TAG, "Requested low-power BLE conn params: %s", esp_err_to_name(e));
}

static void gap_event(esp_gap_ble_cb_event_t event, esp_ble_gap_cb_param_t *p) {
    switch (event) {
    case ESP_GAP_BLE_ADV_DATA_SET_COMPLETE_EVT:
        atomic_store(&adv_configured, p->adv_data_cmpl.status == ESP_BT_STATUS_SUCCESS);
        advertise();
        break;
    case ESP_GAP_BLE_SEC_REQ_EVT:
        esp_ble_gap_security_rsp(p->ble_security.ble_req.bd_addr, true);
        break;
    case ESP_GAP_BLE_AUTH_CMPL_EVT:
        memcpy(peer_address, p->ble_security.auth_cmpl.bd_addr, sizeof(peer_address));
        atomic_store(&authenticated, p->ble_security.auth_cmpl.success);
        atomic_fetch_add(&connection_epoch, 1);
        ESP_LOGI(TAG, "Authentication %s", p->ble_security.auth_cmpl.success ? "OK" : "FAILED");
        if (p->ble_security.auth_cmpl.success) {
            request_low_power_conn_params(p->ble_security.auth_cmpl.bd_addr);
        } else {
            esp_ble_gap_disconnect(p->ble_security.auth_cmpl.bd_addr);
        }
        break;
    case ESP_GAP_BLE_UPDATE_CONN_PARAMS_EVT:
        ESP_LOGI(TAG, "BLE conn params updated status=%d int=%u lat=%u timeout=%u",
                 p->update_conn_params.status, p->update_conn_params.conn_int,
                 p->update_conn_params.latency, p->update_conn_params.timeout);
        break;
    default:
        break;
    }
}

static void hid_event(void *arg, esp_event_base_t base, int32_t id, void *data) {
    (void)arg; (void)base; (void)data;
    if (id == ESP_HIDD_START_EVENT) {
        atomic_store(&hid_started, true);
        advertise();
    } else if (id == ESP_HIDD_CONNECT_EVENT) {
        ESP_LOGI(TAG, "BLE link connected; awaiting authentication");
    } else if (id == ESP_HIDD_DISCONNECT_EVENT) {
        atomic_store(&authenticated, false);
        atomic_fetch_add(&connection_epoch, 1);
        ESP_LOGI(TAG, "Disconnected; resuming advertising");
        advertise();
    }
}

static void bluetooth_init(void) {
    esp_err_t nvs_err = nvs_flash_init();
    if (nvs_err == ESP_ERR_NVS_NO_FREE_PAGES || nvs_err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "Dedicated voice NVS (0x310000) needs format; erasing nvs partition only");
        ESP_ERROR_CHECK(nvs_flash_erase());
        nvs_err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(nvs_err);
    esp_bt_controller_config_t cfg = BT_CONTROLLER_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_bt_controller_init(&cfg));
    ESP_ERROR_CHECK(esp_bt_controller_enable(ESP_BT_MODE_BLE));
    ESP_ERROR_CHECK(esp_bluedroid_init());
    ESP_ERROR_CHECK(esp_bluedroid_enable());
    ESP_ERROR_CHECK(esp_ble_gap_register_callback(gap_event));
    ESP_ERROR_CHECK(esp_ble_gatts_register_callback(esp_hidd_gatts_event_handler));

    esp_ble_auth_req_t auth = ESP_LE_AUTH_REQ_SC_BOND;
    esp_ble_io_cap_t io = ESP_IO_CAP_NONE;
    uint8_t key_size = 16;
    uint8_t keys = ESP_BLE_ENC_KEY_MASK | ESP_BLE_ID_KEY_MASK;
    ESP_ERROR_CHECK(esp_ble_gap_set_security_param(ESP_BLE_SM_AUTHEN_REQ_MODE, &auth, sizeof(auth)));
    ESP_ERROR_CHECK(esp_ble_gap_set_security_param(ESP_BLE_SM_IOCAP_MODE, &io, sizeof(io)));
    ESP_ERROR_CHECK(esp_ble_gap_set_security_param(ESP_BLE_SM_MAX_KEY_SIZE, &key_size, sizeof(key_size)));
    ESP_ERROR_CHECK(esp_ble_gap_set_security_param(ESP_BLE_SM_SET_INIT_KEY, &keys, sizeof(keys)));
    ESP_ERROR_CHECK(esp_ble_gap_set_security_param(ESP_BLE_SM_SET_RSP_KEY, &keys, sizeof(keys)));
    ESP_ERROR_CHECK(esp_ble_gap_set_device_name(NAME));

    static uint8_t uuid[] = {
        0xfb,0x34,0x9b,0x5f,0x80,0x00,0x00,0x80,
        0x00,0x10,0x00,0x00,0x12,0x18,0x00,0x00
    };
    esp_ble_adv_data_t ad = {
        .include_name = true,
        .appearance = ESP_HID_APPEARANCE_KEYBOARD,
        .service_uuid_len = sizeof(uuid),
        .p_service_uuid = uuid,
        .flag = ESP_BLE_ADV_FLAG_GEN_DISC | ESP_BLE_ADV_FLAG_BREDR_NOT_SPT
    };
    ESP_ERROR_CHECK(esp_ble_gap_config_adv_data(&ad));

    esp_hid_device_config_t hc = {
        .vendor_id = 0x303a, .product_id = 0x4001, .version = 0x0302,
        .device_name = NAME, .manufacturer_name = "FoloToy",
        .serial_number = "voice-button-v0.3.2",
        .report_maps = maps, .report_maps_len = 1
    };
    ESP_ERROR_CHECK(esp_hidd_dev_init(&hc, ESP_HID_TRANSPORT_BLE, hid_event, &hid));
}

static esp_err_t send_release_reliable(unsigned epoch) {
    uint8_t zero[8] = {0};
    esp_err_t up = ESP_FAIL;
    for (int i = 0; i < 3; i++) {
        if (epoch != atomic_load(&connection_epoch) || !atomic_load(&authenticated)) break;
        up = esp_hidd_dev_input_set(hid, 0, 1, zero, sizeof(zero));
        if (up == ESP_OK) break;
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    if (up != ESP_OK && epoch == atomic_load(&connection_epoch) && esp_hidd_dev_connected(hid)) {
        ESP_LOGW(TAG, "HID release failed; disconnecting to prevent stuck key");
        esp_ble_gap_disconnect(peer_address);
    }
    return up;
}

static bool send_single_tap(unsigned epoch, uint8_t mod, uint8_t key, uint32_t hold_ms) {
    uint8_t report[8] = {0};
    esp_err_t down = ESP_OK;
    if (key != 0 && mod != 0) {
        report[0] = mod;
        down = esp_hidd_dev_input_set(hid, 0, 1, report, sizeof(report));
        if (down != ESP_OK) return false;
        vTaskDelay(pdMS_TO_TICKS(15));
        report[2] = key;
        down = esp_hidd_dev_input_set(hid, 0, 1, report, sizeof(report));
        vTaskDelay(pdMS_TO_TICKS(hold_ms));
        report[2] = 0;
        (void)esp_hidd_dev_input_set(hid, 0, 1, report, sizeof(report));
        vTaskDelay(pdMS_TO_TICKS(15));
    } else {
        report[0] = mod;
        report[2] = key;
        down = esp_hidd_dev_input_set(hid, 0, 1, report, sizeof(report));
        vTaskDelay(pdMS_TO_TICKS(hold_ms));
    }
    esp_err_t up = send_release_reliable(epoch);
    return down == ESP_OK && up == ESP_OK;
}

static bool execute_hid_action(vb_hid_action_t act, const vb_config_t *cfg) {
    if (act == VB_ACT_NONE) return true;
    if (!atomic_load(&authenticated) || !esp_hidd_dev_connected(hid)) return false;
    unsigned epoch = atomic_load(&connection_epoch);
    bool ok = false;
    if (act == VB_ACT_HID_SWITCH_OPEN || act == VB_ACT_HID_SWITCH_NEXT ||
        act == VB_ACT_HID_SWITCH_PREV || act == VB_ACT_HID_SWITCH_CONFIRM ||
        act == VB_ACT_HID_SWITCH_CANCEL) {
        uint8_t mod = vb_switch_modifier(cfg); // Mac: Left Cmd 0x08; Win: Left Alt 0x04
        if (act == VB_ACT_HID_SWITCH_OPEN) {
            uint8_t r_mod[8] = {mod, 0, 0, 0, 0, 0, 0, 0};
            uint8_t r_tab[8] = {mod, 0, 0x2Bu, 0, 0, 0, 0, 0}; // Tab = 0x2B
            esp_err_t e1 = esp_hidd_dev_input_set(hid, 0, 1, r_mod, sizeof(r_mod));
            vTaskDelay(pdMS_TO_TICKS(30));
            esp_err_t e2 = (e1 == ESP_OK) ? esp_hidd_dev_input_set(hid, 0, 1, r_tab, sizeof(r_tab)) : e1;
            vTaskDelay(pdMS_TO_TICKS(50));
            esp_err_t e3 = (e2 == ESP_OK) ? esp_hidd_dev_input_set(hid, 0, 1, r_mod, sizeof(r_mod)) : e2;
            ok = (e1 == ESP_OK && e2 == ESP_OK && e3 == ESP_OK);
            if (!ok) (void)send_release_reliable(epoch);
        } else if (act == VB_ACT_HID_SWITCH_NEXT) {
            uint8_t r_tab[8] = {mod, 0, 0x2Bu, 0, 0, 0, 0, 0};
            uint8_t r_mod[8] = {mod, 0, 0, 0, 0, 0, 0, 0};
            esp_err_t e1 = esp_hidd_dev_input_set(hid, 0, 1, r_tab, sizeof(r_tab));
            vTaskDelay(pdMS_TO_TICKS(50));
            esp_err_t e2 = esp_hidd_dev_input_set(hid, 0, 1, r_mod, sizeof(r_mod));
            ok = (e1 == ESP_OK && e2 == ESP_OK);
            if (!ok) (void)send_release_reliable(epoch);
        } else if (act == VB_ACT_HID_SWITCH_PREV) {
            uint8_t r_stab[8] = {(uint8_t)(mod | 0x02u), 0, 0x2Bu, 0, 0, 0, 0, 0}; // Shift+Tab
            uint8_t r_mod[8]  = {mod, 0, 0, 0, 0, 0, 0, 0};
            esp_err_t e1 = esp_hidd_dev_input_set(hid, 0, 1, r_stab, sizeof(r_stab));
            vTaskDelay(pdMS_TO_TICKS(50));
            esp_err_t e2 = esp_hidd_dev_input_set(hid, 0, 1, r_mod, sizeof(r_mod));
            ok = (e1 == ESP_OK && e2 == ESP_OK);
            if (!ok) (void)send_release_reliable(epoch);
        } else if (act == VB_ACT_HID_SWITCH_CONFIRM) {
            if (cfg->os == VB_OS_MAC) {
                // macOS native un-minimize trick: hold Left Option (0x04), release Left Cmd (0x08),
                // then release Left Option. Works for both normal open windows and minimized Dock windows!
                // Uses Left Option (0x04), never touching Right Option (0x40).
                uint8_t r_cmd_opt[8] = {(uint8_t)(mod | 0x04u), 0, 0, 0, 0, 0, 0, 0};
                uint8_t r_opt[8]     = {0x04u, 0, 0, 0, 0, 0, 0, 0};
                (void)esp_hidd_dev_input_set(hid, 0, 1, r_cmd_opt, sizeof(r_cmd_opt));
                vTaskDelay(pdMS_TO_TICKS(40));
                (void)esp_hidd_dev_input_set(hid, 0, 1, r_opt, sizeof(r_opt));
                vTaskDelay(pdMS_TO_TICKS(60));
            }
            ok = (send_release_reliable(epoch) == ESP_OK);
        } else {
            // Cancel: Esc (0x29) while holding mod, then release all
            uint8_t r_esc[8] = {mod, 0, 0x29u, 0, 0, 0, 0, 0};
            uint8_t r_mod[8] = {mod, 0, 0, 0, 0, 0, 0, 0};
            (void)esp_hidd_dev_input_set(hid, 0, 1, r_esc, sizeof(r_esc));
            vTaskDelay(pdMS_TO_TICKS(45));
            (void)esp_hidd_dev_input_set(hid, 0, 1, r_mod, sizeof(r_mod));
            vTaskDelay(pdMS_TO_TICKS(15));
            ok = (send_release_reliable(epoch) == ESP_OK);
        }
        ESP_LOGI(TAG, "HID switch act=%d mod=0x%02x ok=%d", act, mod, ok);
        return ok;
    }

    vb_hid_spec_t spec = (act == VB_ACT_HID_SEND_MSG) ? vb_send_key_spec(cfg) : vb_hid_spec(cfg);
    if (act == VB_ACT_HID_TAP || act == VB_ACT_HID_SEND_MSG) {
        ok = send_single_tap(epoch, spec.modifier, spec.keycode, 60);
    } else if (act == VB_ACT_HID_DOUBLE_TAP) {
        bool ok1 = send_single_tap(epoch, spec.modifier, spec.keycode, 45);
        vTaskDelay(pdMS_TO_TICKS(75));
        bool ok2 = ok1 && send_single_tap(epoch, spec.modifier, spec.keycode, 45);
        ok = ok1 && ok2;
    } else if (act == VB_ACT_HID_HOLD_START) {
        uint8_t report[8] = {spec.modifier, 0, spec.keycode, 0, 0, 0, 0, 0};
        ok = esp_hidd_dev_input_set(hid, 0, 1, report, sizeof(report)) == ESP_OK;
    } else if (act == VB_ACT_HID_HOLD_END) {
        ok = send_release_reliable(epoch) == ESP_OK;
    }
    ESP_LOGI(TAG, "HID act=%d mod=0x%02x key=0x%02x ok=%d", act, spec.modifier, spec.keycode, ok);
    return ok;
}

extern const uint8_t flower_bin[] asm("_binary_flower_bin_start");
static uint16_t *band_buf;

static void draw_full_screen(const vb_state_t *s, uint32_t now_ms) {
    if (!band_buf) {
        band_buf = heap_caps_malloc(UI_W * 16 * sizeof(uint16_t), MALLOC_CAP_DMA);
    }
    assert(band_buf != NULL);
    for (int y0 = 0; y0 < UI_H; y0 += 16) {
        ui_render_band(s, now_ms, flower_bin, y0, 16, band_buf);
        ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(bsp_display_panel(), 0, y0, UI_W, y0 + 16, band_buf));
        ESP_ERROR_CHECK(esp_lcd_panel_io_tx_param(bsp_display_io(), 0x00, NULL, 0));
    }
}

static void draw_flower_only(const vb_state_t *s, uint32_t now_ms) {
    assert(band_buf != NULL);
    for (int r0 = 0; r0 < UI_FLOWER_H; r0 += 16) {
        int rows = (r0 + 16 <= UI_FLOWER_H) ? 16 : (UI_FLOWER_H - r0);
        ui_render_flower_band(s, now_ms, flower_bin, r0, rows, band_buf);
        ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(
            bsp_display_panel(),
            UI_FLOWER_X, UI_FLOWER_Y + r0,
            UI_FLOWER_X + UI_FLOWER_W, UI_FLOWER_Y + r0 + rows,
            band_buf));
        ESP_ERROR_CHECK(esp_lcd_panel_io_tx_param(bsp_display_io(), 0x00, NULL, 0));
    }
}

static void save_config(const vb_config_t *cfg) {
    nvs_handle_t h;
    uint8_t blob[VB_CFG_BLOB_SIZE];
    vb_config_encode(cfg, blob);
    esp_err_t e = nvs_open("voice_guide", NVS_READWRITE, &h);
    if (e == ESP_OK) {
        e = nvs_set_blob(h, "cfg_v4", blob, sizeof(blob));
        if (e == ESP_OK) e = nvs_commit(h);
        nvs_close(h);
    }
    ESP_LOGI(TAG, "Saved cfg_v4 os=%u ime=%u mode=%u send=%u bright=%u onboarded=%u (%s)",
             cfg->os, cfg->ime, cfg->mode, cfg->send_key, cfg->brightness, cfg->onboarded,
             esp_err_to_name(e));
}

static void load_config(vb_config_t *cfg) {
    vb_config_default(cfg);
    nvs_handle_t h;
    if (nvs_open("voice_guide", NVS_READONLY, &h) != ESP_OK) return;

    uint8_t blob4[VB_CFG_BLOB_SIZE] = {0};
    size_t len4 = sizeof(blob4);
    if (nvs_get_blob(h, "cfg_v4", blob4, &len4) == ESP_OK && len4 == sizeof(blob4)) {
        vb_config_t parsed;
        if (vb_config_decode(blob4, &parsed)) {
            *cfg = parsed;
            nvs_close(h);
            ESP_LOGI(TAG, "Loaded cfg_v4 os=%u ime=%u mode=%u send=%u bright=%u",
                     cfg->os, cfg->ime, cfg->mode, cfg->send_key, cfg->brightness);
            return;
        }
    }

    // Seamless migration from v0.2.0 (cfg_v3)
    uint8_t blob3[VB_CFG_V3_BLOB_SIZE] = {0};
    size_t len3 = sizeof(blob3);
    if (nvs_get_blob(h, "cfg_v3", blob3, &len3) == ESP_OK && len3 == sizeof(blob3)) {
        vb_config_t migrated;
        if (vb_config_decode_v3(blob3, &migrated)) {
            *cfg = migrated;
            nvs_close(h);
            ESP_LOGI(TAG, "Migrated cfg_v3 -> cfg_v4 (os=%u ime=%u mode=%u onboarded=%u)",
                     cfg->os, cfg->ime, cfg->mode, cfg->onboarded);
            save_config(cfg);
            return;
        }
    }
    nvs_close(h);
}

static void buttons_init(void) {
    adc_oneshot_unit_init_cfg_t u = {.unit_id = ADC_UNIT_1};
    ESP_ERROR_CHECK(adc_oneshot_new_unit(&u, &adc));
    adc_oneshot_chan_cfg_t c = {.atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_DEFAULT};
    ESP_ERROR_CHECK(adc_oneshot_config_channel(adc, ADC_CHANNEL_0, &c));
    adc_cali_curve_fitting_config_t cal = {
        .unit_id = ADC_UNIT_1, .chan = ADC_CHANNEL_0,
        .atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_DEFAULT
    };
    ESP_ERROR_CHECK(adc_cali_create_scheme_curve_fitting(&cal, &calibration));
}

static int read_button(void) {
    int raw, mv;
    if (adc_oneshot_read(adc, ADC_CHANNEL_0, &raw) != ESP_OK ||
        adc_cali_raw_to_voltage(calibration, raw, &mv) != ESP_OK) {
        return -2;
    }
    if (mv < 150) return VB_BTN_UP;
    if (mv < 447) return VB_BTN_MID;
    if (mv < 1900) return VB_BTN_DOWN;
    return -1;
}

typedef struct {
    vb_page_t page;
    uint8_t focus;
    uint8_t os;
    uint8_t ime;
    uint8_t mode;
    uint8_t send_key;
    uint8_t brightness;
    uint8_t trial_count;
    bool connected;
    bool speaking;
    vb_feedback_t feedback;
} ui_key_t;

static ui_key_t make_ui_key(const vb_state_t *s, uint32_t now_ms) {
    return (ui_key_t){
        .page = s->page,
        .focus = s->focus,
        .os = s->cfg.os,
        .ime = s->cfg.ime,
        .mode = s->cfg.mode,
        .send_key = s->cfg.send_key,
        .brightness = s->cfg.brightness,
        .trial_count = s->trial_count,
        .connected = s->connected,
        .speaking = s->speaking,
        .feedback = vb_active_feedback(s, now_ms),
    };
}

static void handle_result(vb_state_t *s, vb_result_t res, uint32_t now_ms) {
    if (res.save_config) {
        save_config(&s->cfg);
    }
    if (res.brightness_changed) {
        bsp_display_backlight(vb_brightness_percent(s->cfg.brightness));
    }
    if (res.hid != VB_ACT_NONE) {
        bool ok = execute_hid_action(res.hid, &s->cfg);
        vb_on_hid_result(s, res.hid, ok, now_ms);
    }
}

void app_main(void) {
    // Enable CPU Dynamic Frequency Scaling (160 MHz <-> 40 MHz) without disabling USB-JTAG.
    esp_pm_config_t pm = {
        .max_freq_mhz = 160,
        .min_freq_mhz = 40,
        .light_sleep_enable = false,
    };
    esp_err_t pm_err = esp_pm_configure(&pm);
    ESP_LOGI(TAG, "DFS power management (160<->40MHz): %s", esp_err_to_name(pm_err));

    ESP_ERROR_CHECK(bsp_display_init());
    buttons_init();
    bluetooth_init();

    vb_config_t cfg;
    load_config(&cfg);
    vb_state_t state;
    vb_state_init(&state, &cfg);

    uint32_t now_ms = (uint32_t)(esp_timer_get_time() / 1000);
    draw_full_screen(&state, now_ms);
    bsp_display_backlight(vb_brightness_percent(state.cfg.brightness));

    ui_key_t shown = make_ui_key(&state, now_ms);
    int64_t last_anim_tick = -1;
    unsigned epoch = atomic_load(&connection_epoch);

    uint32_t last_activity_ms = now_ms;
    vb_power_stage_t pwr = VB_PWR_ACTIVE;

    int candidate = -2, stable = -2, samples = 0;
    int armed = -1;
    bool neutral = false;
    bool long_fired = false;
    bool wake_swallow_short = false;
    uint32_t press_ms = 0;

    ESP_LOGI(TAG, "Voice Button v0.3.2 ready (free_heap=%u, bright=%u%%)",
             (unsigned)esp_get_free_heap_size(), vb_brightness_percent(state.cfg.brightness));

    for (;;) {
        now_ms = (uint32_t)(esp_timer_get_time() / 1000);
        bool ready = atomic_load(&authenticated);
        unsigned now_epoch = atomic_load(&connection_epoch);
        if (epoch != now_epoch) {
            epoch = now_epoch;
            neutral = false;
            armed = -1;
            long_fired = false;
            wake_swallow_short = false;
            stable = -2;
            candidate = -2;
            samples = 0;
            vb_on_connection_change(&state, ready);
            last_activity_ms = now_ms;
            if (pwr == VB_PWR_SLEEP) {
                (void)bsp_display_wake();
                draw_full_screen(&state, now_ms);
                shown = make_ui_key(&state, now_ms);
                last_anim_tick = -1;
            }
            if (pwr != VB_PWR_ACTIVE) {
                bsp_display_backlight(vb_brightness_percent(state.cfg.brightness));
                pwr = VB_PWR_ACTIVE;
            }
            if (ready) {
                uint8_t released[8] = {0};
                (void)esp_hidd_dev_input_set(hid, 0, 1, released, sizeof(released));
            }
            ESP_LOGI(TAG, "Connection state changed: connected=%d", ready);
        }

        int value = read_button();
        if (value != candidate) {
            candidate = value;
            samples = 1;
        } else if (samples < 3) {
            samples++;
        }

        if (samples == 3 && stable != candidate) {
            int previous = stable;
            stable = candidate;
            ESP_LOGI(TAG, "Button stable=%d (prev=%d, pwr=%d)", stable, previous, pwr);
            if (stable == -1) {
                if (armed >= 0) {
                    last_activity_ms = now_ms;
                    if (long_fired) {
                        vb_result_t res = vb_on_long_release(&state, (vb_button_t)armed, now_ms);
                        handle_result(&state, res, now_ms);
                    } else if (!wake_swallow_short && previous == armed) {
                        vb_result_t res = vb_on_short_press(&state, (vb_button_t)armed, now_ms);
                        handle_result(&state, res, now_ms);
                    }
                }
                neutral = true;
                armed = -1;
                long_fired = false;
                wake_swallow_short = false;
            } else if (stable >= 0 && stable <= 2 && neutral) {
                last_activity_ms = now_ms;
                if (pwr == VB_PWR_SLEEP) {
                    ESP_LOGI(TAG, "Waking display on button %d", stable);
                    (void)bsp_display_wake();
                    now_ms = (uint32_t)(esp_timer_get_time() / 1000);
                    last_activity_ms = now_ms;
                    draw_full_screen(&state, now_ms);
                    bsp_display_backlight(vb_brightness_percent(state.cfg.brightness));
                    shown = make_ui_key(&state, now_ms);
                    last_anim_tick = -1;
                    pwr = VB_PWR_ACTIVE;
                    // Allow seamless hold-to-talk from sleep on UP; swallow short taps & MID/DOWN wake presses!
                    if (stable == VB_BTN_UP && vb_page_uses_up_hold(&state)) {
                        armed = VB_BTN_UP;
                        press_ms = (now_ms > 120) ? (now_ms - 120) : 0;
                        long_fired = false;
                        wake_swallow_short = true;
                    } else {
                        armed = -1;
                        long_fired = false;
                        wake_swallow_short = true;
                    }
                    neutral = false;
                } else {
                    if (pwr == VB_PWR_DIM) {
                        bsp_display_backlight(vb_brightness_percent(state.cfg.brightness));
                        pwr = VB_PWR_ACTIVE;
                        last_anim_tick = -1;
                    }
                    armed = stable;
                    press_ms = now_ms;
                    long_fired = false;
                    wake_swallow_short = false;
                    neutral = false;
                }
            } else {
                if (long_fired && armed == VB_BTN_UP) {
                    vb_result_t res = vb_on_long_release(&state, VB_BTN_UP, now_ms);
                    handle_result(&state, res, now_ms);
                }
                armed = -1;
                long_fired = false;
                wake_swallow_short = false;
                neutral = false;
            }
        }

        // Check active long-press thresholds while button remains held
        if (armed >= 0 && stable == armed && !long_fired) {
            last_activity_ms = now_ms;
            uint32_t held = now_ms - press_ms;
            if (armed == VB_BTN_UP && vb_page_uses_up_hold(&state) && held >= VB_HOLD_TALK_MS) {
                long_fired = true;
                vb_result_t res = vb_on_long_start(&state, VB_BTN_UP, now_ms);
                handle_result(&state, res, now_ms);
            } else if (armed == VB_BTN_DOWN && state.page == VB_PAGE_HOME && held >= VB_HOLD_SWITCH_MS) {
                long_fired = true;
                vb_result_t res = vb_on_long_start(&state, VB_BTN_DOWN, now_ms);
                handle_result(&state, res, now_ms);
            } else if (armed == VB_BTN_DOWN && state.page == VB_PAGE_APP_SWITCH && held >= 600u) {
                long_fired = true;
                vb_result_t res = vb_on_long_start(&state, VB_BTN_DOWN, now_ms);
                handle_result(&state, res, now_ms);
            } else if (armed == VB_BTN_DOWN && state.page != VB_PAGE_HOME &&
                       state.page != VB_PAGE_APP_SWITCH && held >= VB_LONG_BACK_MS) {
                long_fired = true;
                vb_result_t res = vb_on_long_start(&state, VB_BTN_DOWN, now_ms);
                handle_result(&state, res, now_ms);
            }
        }

        // Auto-cancel app switcher after 12s idle so Cmd/Alt can never stay stuck
        {
            vb_result_t tres = vb_on_tick(&state, now_ms);
            if (tres.hid != VB_ACT_NONE) {
                last_activity_ms = now_ms;
                handle_result(&state, tres, now_ms);
            }
        }

        // Evaluate 3-stage display idle power saving (never dims/sleeps while speaking, switching, or held)
        bool busy = state.speaking || state.switch_active || (armed >= 0);
        vb_power_stage_t target_pwr = vb_power_stage(last_activity_ms, now_ms, busy);
        if (target_pwr != pwr) {
            if (target_pwr == VB_PWR_DIM && pwr == VB_PWR_ACTIVE) {
                bsp_display_backlight(VB_DIM_PERCENT);
                ESP_LOGI(TAG, "Display dimmed to %u%% after idle", VB_DIM_PERCENT);
            } else if (target_pwr == VB_PWR_SLEEP) {
                (void)bsp_display_sleep();
                ESP_LOGI(TAG, "Display sleeping (BLE stays connected)");
            } else if (target_pwr == VB_PWR_ACTIVE) {
                if (pwr == VB_PWR_SLEEP) {
                    (void)bsp_display_wake();
                    draw_full_screen(&state, now_ms);
                    shown = make_ui_key(&state, now_ms);
                    last_anim_tick = -1;
                }
                bsp_display_backlight(vb_brightness_percent(state.cfg.brightness));
            }
            pwr = target_pwr;
        }

        if (pwr != VB_PWR_SLEEP) {
            ui_key_t wanted = make_ui_key(&state, now_ms);
            if (memcmp(&shown, &wanted, sizeof(ui_key_t)) != 0) {
                draw_full_screen(&state, now_ms);
                shown = wanted;
                last_anim_tick = -1;
            } else if (pwr == VB_PWR_ACTIVE && ui_page_has_flower(&state) &&
                       (int64_t)(now_ms / 200) != last_anim_tick) {
                draw_flower_only(&state, now_ms);
                last_anim_tick = (int64_t)(now_ms / 200);
            }
        }

        uint32_t delay_ms = (pwr == VB_PWR_SLEEP) ? 25u : (pwr == VB_PWR_DIM ? 20u : 10u);
        vTaskDelay(pdMS_TO_TICKS(delay_ms));
    }
}
