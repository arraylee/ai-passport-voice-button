// components/bsp/include/bsp_display.h
// ST7789P3 240x320 显示:SPI 面板初始化 + 厂商专属寄存器 + LEDC 背光调光。
#pragma once

#include "esp_err.h"
#include "esp_lcd_types.h"
#include <stdbool.h>
#include <stdint.h>

// 初始化 SPI 总线、面板、厂商寄存器、背光 LEDC。成功后屏幕已上电但内容未定。
esp_err_t bsp_display_init(void);

// 取底层面板句柄。想直接 esp_lcd_panel_draw_bitmap 画,或接 LVGL 以外的 GUI 时用。
// 未初始化返回 NULL。
esp_lcd_panel_handle_t bsp_display_panel(void);

// 取底层 panel io 句柄(LVGL 接入需要)。未初始化返回 NULL。
esp_lcd_panel_io_handle_t bsp_display_io(void);

// 背光亮度 0..100(%)。LEDC PWM,0=全灭。
void bsp_display_backlight(uint8_t percent);

// ---------------------------------------------------------------------------
// LVGL 接入(可选层)。必须先 bsp_display_init() 成功后再调。
// 不想用 LVGL 的开发者可忽略本段,直接用 bsp_display_panel() 自己画。
// ---------------------------------------------------------------------------
// 前向声明:LVGL 里 lv_display_t 是 `typedef struct _lv_display_t lv_display_t;`,
// 故此处用 struct 形式即可,避免本头文件强行 include lvgl.h。
struct _lv_display_t;

// 启动 LVGL 与其渲染任务,返回 lv_display_t*。失败返回 NULL。
struct _lv_display_t *bsp_lvgl_init(void);

// LVGL 非线程安全:在【非 LVGL 任务】里操作任何 lv_* 对象前后必须加解锁。
bool bsp_lvgl_lock(int timeout_ms);
void bsp_lvgl_unlock(void);

void bsp_lvgl_arm_first_frame(void);
bool bsp_lvgl_first_frame_ready(void);
/* Request under LVGL lock AFTER binding/updating objects. Independent of the
 * boot/backlight first-frame flag. Ticket0 is invalid. Completion requires a
 * subsequent REFR_READY and successful final SPI-DMA barrier; never infer it
 * from an old boot flag or from storage/decode completion. */
uint32_t bsp_lvgl_present_ticket(void);
/* Under LVGL lock: heartbeat dirties one pixel, preserving normal dirty areas. */
uint32_t bsp_lvgl_heartbeat_ticket(void);
bool bsp_lvgl_presented(uint32_t ticket);
bool bsp_lvgl_suspend(int timeout_ms);
void bsp_lvgl_resume(void);
esp_err_t bsp_display_sleep(void);
esp_err_t bsp_display_wake(void);
void bsp_display_sleep_hold(void);
void bsp_display_sleep_unhold(void);
