#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    VB_BTN_UP = 0,    // Top physical button (0-150 mV)
    VB_BTN_MID = 1,   // Middle physical button (150-447 mV)
    VB_BTN_DOWN = 2,  // Bottom physical button / Confirm (447-1900 mV)
} vb_button_t;

typedef enum {
    VB_OS_MAC = 0,
    VB_OS_WIN = 1,
    VB_OS_COUNT = 2,
} vb_os_t;

typedef enum {
    VB_IME_SYSTEM = 0, // Mac Dictation / Windows Win+H (no install needed)
    VB_IME_WETYPE = 1, // WeChat Input Method (Mac / Windows)
    VB_IME_AI = 2,     // Doubao / Shandianshuo / Typeless / Wispr Flow
    VB_IME_COUNT = 3,
} vb_ime_t;

typedef enum {
    VB_MODE_HOLD = 0,   // Long-press UP to talk, release to stop
    VB_MODE_TOGGLE = 1, // Short-press UP to start, press again to stop
    VB_MODE_COUNT = 2,
} vb_mode_t;

typedef enum {
    VB_SEND_ENTER = 0,     // Enter (0x28)
    VB_SEND_MOD_ENTER = 1, // Mac Cmd+Enter / Win Ctrl+Enter
    VB_SEND_OFF = 2,       // Disable middle-button send
    VB_SEND_COUNT = 3,
} vb_send_key_t;

typedef enum {
    VB_BRIGHT_LOW = 0,  // 20%
    VB_BRIGHT_MID = 1,  // 50%
    VB_BRIGHT_HIGH = 2, // 85%
    VB_BRIGHT_COUNT = 3,
} vb_brightness_t;

typedef enum {
    VB_PWR_ACTIVE = 0, // Full configured brightness + animation
    VB_PWR_DIM = 1,    // 8% dim backlight, pause animation (after 15s idle)
    VB_PWR_SLEEP = 2,  // 0% backlight + LCD SLPIN, BLE stays connected (after 45s idle)
} vb_power_stage_t;

typedef enum {
    VB_PAGE_GUIDE_OS = 0,
    VB_PAGE_GUIDE_IME,
    VB_PAGE_GUIDE_MODE,
    VB_PAGE_GUIDE_PAIR,
    VB_PAGE_GUIDE_SETUP,
    VB_PAGE_GUIDE_TEST,
    VB_PAGE_HOME,
    VB_PAGE_SETTINGS,
    VB_PAGE_APP_SWITCH,
} vb_page_t;

typedef enum {
    VB_HID_KIND_TAP = 0,
    VB_HID_KIND_DOUBLE_TAP,
    VB_HID_KIND_NATIVE_HOLD,
    VB_HID_KIND_SIM_HOLD_TAP,
    VB_HID_KIND_SIM_HOLD_DOUBLE_TAP,
} vb_hid_kind_t;

typedef struct {
    vb_hid_kind_t kind;
    uint8_t modifier;
    uint8_t keycode;
} vb_hid_spec_t;

typedef enum {
    VB_ACT_NONE = 0,
    VB_ACT_HID_TAP,            // Send single voice tap (modifier + keycode)
    VB_ACT_HID_DOUBLE_TAP,     // Send double voice tap (modifier + keycode)
    VB_ACT_HID_HOLD_START,     // Send key-down and hold until release
    VB_ACT_HID_HOLD_END,       // Release all held keys
    VB_ACT_HID_SEND_MSG,       // Send message key (Enter or Cmd/Ctrl+Enter)
    VB_ACT_HID_SWITCH_OPEN,    // Hold Cmd/Alt + tap Tab (keep Cmd/Alt held)
    VB_ACT_HID_SWITCH_NEXT,    // Tap Tab while keeping Cmd/Alt held
    VB_ACT_HID_SWITCH_PREV,    // Tap Shift+Tab while keeping Cmd/Alt held
    VB_ACT_HID_SWITCH_CONFIRM, // Release Cmd/Alt to activate selected app
    VB_ACT_HID_SWITCH_CANCEL,  // Tap Esc then release Cmd/Alt to cancel
} vb_hid_action_t;

typedef enum {
    VB_FEEDBACK_NONE = 0,
    VB_FEEDBACK_NEED_BT,
    VB_FEEDBACK_SEND_FAIL,
    VB_FEEDBACK_SENT_START,
    VB_FEEDBACK_SENT_STOP,
    VB_FEEDBACK_MSG_SENT,
    VB_FEEDBACK_SEND_DISABLED,
    VB_FEEDBACK_APP_SWITCHED,
    VB_FEEDBACK_APP_CANCELED,
    VB_FEEDBACK_SAVED,
} vb_feedback_t;

typedef struct {
    vb_hid_action_t hid;
    bool save_config;
    bool brightness_changed;
} vb_result_t;

typedef struct {
    uint8_t os;
    uint8_t ime;
    uint8_t mode;
    uint8_t send_key;
    uint8_t brightness;
    uint8_t onboarded;
} vb_config_t;

typedef struct {
    vb_config_t cfg;
    vb_page_t page;
    uint8_t focus;        // Cursor index on current page
    bool connected;
    bool speaking;        // True while hold-speaking or toggle-active
    bool hold_active;     // True while physical UP hold triggered speech
    bool toggle_active;   // Local toggle visual indicator
    bool switch_active;   // True while Cmd/Alt is virtually held for app switcher
    uint32_t switch_last_ms;
    uint8_t trial_count;  // Completed speech actions in guide test
    vb_feedback_t feedback;
    uint32_t feedback_until_ms;
} vb_state_t;

#define VB_CFG_V3_BLOB_SIZE 10
#define VB_CFG_BLOB_SIZE    12
#define VB_HOLD_TALK_MS     260u
#define VB_HOLD_SWITCH_MS   360u
#define VB_LONG_BACK_MS     800u
#define VB_SWITCH_TIMEOUT_MS 12000u
#define VB_FEEDBACK_MS      1000u
#define VB_IDLE_DIM_MS      15000u
#define VB_IDLE_SLEEP_MS    45000u
#define VB_DIM_PERCENT      8u
#define VB_SETTINGS_COUNT   7u

uint16_t vb_crc16(const uint8_t *data, unsigned len);
void vb_config_default(vb_config_t *cfg);
void vb_config_encode(const vb_config_t *cfg, uint8_t out[VB_CFG_BLOB_SIZE]);
bool vb_config_decode(const uint8_t in[VB_CFG_BLOB_SIZE], vb_config_t *cfg);
bool vb_config_decode_v3(const uint8_t in[VB_CFG_V3_BLOB_SIZE], vb_config_t *cfg);

uint8_t vb_brightness_percent(uint8_t level);
vb_power_stage_t vb_power_stage(uint32_t last_activity_ms, uint32_t now_ms, bool speaking);

void vb_state_init(vb_state_t *s, const vb_config_t *cfg);
vb_hid_spec_t vb_hid_spec(const vb_config_t *cfg);
vb_hid_spec_t vb_send_key_spec(const vb_config_t *cfg);
uint8_t vb_switch_modifier(const vb_config_t *cfg);
bool vb_page_uses_up_hold(const vb_state_t *s);

vb_result_t vb_on_short_press(vb_state_t *s, vb_button_t btn, uint32_t now_ms);
vb_result_t vb_on_long_start(vb_state_t *s, vb_button_t btn, uint32_t now_ms);
vb_result_t vb_on_long_release(vb_state_t *s, vb_button_t btn, uint32_t now_ms);
vb_result_t vb_on_tick(vb_state_t *s, uint32_t now_ms);
void vb_on_hid_result(vb_state_t *s, vb_hid_action_t act, bool ok, uint32_t now_ms);
void vb_on_connection_change(vb_state_t *s, bool connected);
vb_feedback_t vb_active_feedback(const vb_state_t *s, uint32_t now_ms);
