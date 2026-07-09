#include "med_vortex_oled.h"

#include <string.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#define TAG "MedOLED"

/* OLED 已移除, 此模块仅保留状态接口供业务代码调用, 不做任何显示操作 */

#define TEXT_BUF_LEN  64
#define CHECKOUT_MAX_ITEMS 16

static char s_line1[TEXT_BUF_LEN]      = "";
static char s_line2[TEXT_BUF_LEN]      = "";
static char s_alarm_text[TEXT_BUF_LEN] = "";

static char     s_checkout_names[CHECKOUT_MAX_ITEMS][TEXT_BUF_LEN];
static uint8_t  s_checkout_counts[CHECKOUT_MAX_ITEMS];
static uint8_t  s_checkout_num    = 0;
static uint8_t  s_checkout_scroll = 0;

static med_oled_mode_t   s_mode        = MED_OLED_STANDBY;
static bool              s_alarm_invert = false;
static float             s_audio_power  = -60.0f;

static SemaphoreHandle_t s_mutex = NULL;

void med_oled_init(void)
{
    s_mutex = xSemaphoreCreateMutex();
    ESP_LOGI(TAG, "OLED 已禁用 (NoDisplay 模式)");
}

void med_oled_set_mode(med_oled_mode_t mode)
{
    if (s_mutex) xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_mode = mode;
    s_alarm_invert    = false;
    s_checkout_scroll = 0;
    if (s_mutex) xSemaphoreGive(s_mutex);
}

med_oled_mode_t med_oled_get_mode(void)
{
    return s_mode;
}

void med_oled_set_text(const char *line1, const char *line2)
{
    if (s_mutex) xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (line1) { strncpy(s_line1, line1, TEXT_BUF_LEN - 1); s_line1[TEXT_BUF_LEN - 1] = '\0'; }
    if (line2) { strncpy(s_line2, line2, TEXT_BUF_LEN - 1); s_line2[TEXT_BUF_LEN - 1] = '\0'; }
    if (s_mutex) xSemaphoreGive(s_mutex);
}

void med_oled_set_alarm(const char *text)
{
    if (s_mutex) xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (text) { strncpy(s_alarm_text, text, TEXT_BUF_LEN - 1); s_alarm_text[TEXT_BUF_LEN - 1] = '\0'; }
    s_mode = MED_OLED_ALARM;
    s_alarm_invert = false;
    if (s_mutex) xSemaphoreGive(s_mutex);
}

void med_oled_clear_alarm(void)
{
    if (s_mutex) xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_mode = MED_OLED_STANDBY;
    s_alarm_invert = false;
    if (s_mutex) xSemaphoreGive(s_mutex);
}

void med_oled_set_checkout_list(const char **items, const uint8_t *counts, uint8_t n)
{
    if (s_mutex) xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_checkout_num = (n > CHECKOUT_MAX_ITEMS) ? CHECKOUT_MAX_ITEMS : n;
    for (uint8_t i = 0; i < s_checkout_num; i++) {
        strncpy(s_checkout_names[i], items[i], TEXT_BUF_LEN - 1);
        s_checkout_names[i][TEXT_BUF_LEN - 1] = '\0';
        s_checkout_counts[i] = counts[i];
    }
    s_checkout_scroll = 0;
    s_mode = MED_OLED_CHECKOUT;
    if (s_mutex) xSemaphoreGive(s_mutex);
}

void med_oled_feed_audio_power(float power_db)
{
    s_audio_power = power_db;
}

/* 以下变量仅供内部使用, 消除未使用警告 */
static inline void _suppress_unused(void) {
    (void)s_line1; (void)s_line2; (void)s_alarm_text;
    (void)s_checkout_names; (void)s_checkout_counts;
    (void)s_checkout_scroll; (void)s_alarm_invert; (void)s_audio_power;
}
