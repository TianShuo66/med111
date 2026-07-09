#include "med_vortex_task.h"
#include "med_vortex_uart.h"
#include "med_vortex_oled.h"
#include "med_vortex_tts.h"
#include "med_vortex_voice.h"
#include "med_vortex_asr.h"
#include "med_vortex_test.h"
#include "med_faq.h"
#include "med_item_db.h"
#include "med_rfid.h"
#include "voice_dict.h"
#include "config.h"

/* ================================================================
 * 测试模式开关:
 *   1 = 串口测试模式 (用 USB-TTL 在 GPIO17/18 输入命令)
 *   0 = 正常模式 (ASR 语音识别 + UART 与 CH32 通信 + TTS 播报)
 * ================================================================ */
#define MED_VORTEX_TEST_MODE  0

#include <string.h>
#include <stdio.h>
#include <math.h>
#include <esp_log.h>
#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/semphr.h>
#include <freertos/event_groups.h>

#define TAG "MedTask"
#define TEXT_BUF_LEN  64
#define CHECKOUT_MAX_ITEMS 16
/*============================================================================
 * Med-Vortex 核心业务任务实现
 *
 * 整合:
 *  - 离线 ASR 命令词处理
 *  - 医疗 SPD 业务闭环 (鉴权/0x65校验/位置查询)
 *  - 三级音频抢占
 *  - UART 帧分发
 *  - 超时管理
 *============================================================================*/

/* ---- 全局变量 ---- */
volatile uint8_t  current_op_cabinet = 0;
SemaphoreHandle_t xAudioI2SMutex     = NULL;
volatile uint16_t g_session_user_id  = 0;
char              g_session_user_name[32] = {0};

/* ---- 内部状态 ---- */
static med_system_state_t s_state = MED_STATE_IDLE;
static SemaphoreHandle_t  s_state_mutex = NULL;
static EventGroupHandle_t s_event_group = NULL;
static TaskHandle_t       s_main_task_handle = NULL;
static esp_timer_handle_t s_timeout_timer = NULL;

/* 当前播报优先级 */
static volatile med_audio_prio_t s_current_speak_prio = MED_AUDIO_PRIO_P2;

/* TTS 播报请求队列 (简化: 只维护一个待播报文本) */
#define TTS_TEXT_BUF_SIZE 256
static char s_tts_text[TTS_TEXT_BUF_SIZE];
static volatile med_audio_prio_t s_tts_pending_prio = MED_AUDIO_PRIO_P2;
static volatile bool s_tts_pending = false;

/* 事件位 */
#define EVT_UART_FRAME_READY    (1 << 0)
#define EVT_TTS_REQUEST         (1 << 1)
#define EVT_TIMEOUT             (1 << 2)
#define EVT_ASR_CMD_READY       (1 << 3)
#define EVT_RFID_AUTH           (1 << 4)

/* ASR 命令缓冲 */
static volatile int s_asr_cmd_id = -1;

/* RFID 鉴权缓冲 */
static volatile bool     s_rfid_auth_ok   = false;
static volatile uint16_t s_rfid_user_id   = 0;
static char              s_rfid_user_name[32] = {0};

/* UART 回传数据缓冲 */
static med_uart_frame_t s_last_frame;
static SemaphoreHandle_t s_frame_mutex = NULL;

/* ---- 前向声明 ---- */
static void on_uart_frame(const med_uart_frame_t *frame, void *user_data);
static void timeout_cb(void *arg);
static void process_asr_command(int cmd_id);
static void process_uart_frame(const med_uart_frame_t *frame);
static void start_auth_timeout(uint32_t ms);
static void cancel_timeout(void);

/* ==== 堆诊断 ==== */
void med_vortex_print_heap_info(void)
{
    size_t internal_free = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    size_t spiram_free   = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    size_t internal_min  = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);

    ESP_LOGI(TAG, "=== 堆内存诊断 ===");
    ESP_LOGI(TAG, "  内部SRAM剩余: %u KB (%u bytes)", internal_free / 1024, internal_free);
    ESP_LOGI(TAG, "  内部SRAM历史最低: %u KB", internal_min / 1024);
    ESP_LOGI(TAG, "  PSRAM剩余: %u KB (%u bytes)", spiram_free / 1024, spiram_free);

    if (internal_free < 200 * 1024) {
        ESP_LOGW(TAG, "!! 警告: 内部SRAM不足200KB, 当前 %u KB !!", internal_free / 1024);
    }
}

/* ==== 状态管理 ==== */
med_system_state_t med_vortex_get_state(void)
{
    return s_state;
}

void med_vortex_set_state(med_system_state_t state)
{
    if (s_state_mutex) xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    s_state = state;
    if (s_state_mutex) xSemaphoreGive(s_state_mutex);
}

void med_vortex_reset_to_idle(void)
{
    cancel_timeout();
    current_op_cabinet = 0;
    g_session_user_id = 0;
    g_session_user_name[0] = '\0';
    med_asr_pause();
    med_vortex_set_state(MED_STATE_IDLE);
    med_oled_set_mode(MED_OLED_STANDBY);
    ESP_LOGI(TAG, "复位到待机状态");
}

/* ==== 超时管理 ==== */
static void timeout_cb(void *arg)
{
    if (s_event_group) {
        xEventGroupSetBits(s_event_group, EVT_TIMEOUT);
    }
}

static void start_auth_timeout(uint32_t ms)
{
    cancel_timeout();
    esp_timer_start_once(s_timeout_timer, (uint64_t)ms * 1000);
    ESP_LOGI(TAG, "鉴权超时定时器启动: %lu ms", ms);
}

static void cancel_timeout(void)
{
    esp_timer_stop(s_timeout_timer);
}

/* ==== TTS 播报 (带抢占) ==== */
void med_vortex_speak(const char *text, med_audio_prio_t prio)
{
    if (!text || text[0] == '\0') return;

    if (prio == MED_AUDIO_PRIO_P0 && s_current_speak_prio < MED_AUDIO_PRIO_P0) {
        ESP_LOGW(TAG, "P0 紧急抢占当前播报");
        med_voice_stop();
    }

    if (prio < s_current_speak_prio && s_tts_pending) {
        ESP_LOGD(TAG, "低优先级播报被忽略 (P%d < P%d)", prio, s_current_speak_prio);
        return;
    }

    strncpy(s_tts_text, text, TTS_TEXT_BUF_SIZE - 1);
    s_tts_text[TTS_TEXT_BUF_SIZE - 1] = '\0';
    s_tts_pending_prio = prio;
    s_tts_pending = true;

    if (s_event_group) {
        xEventGroupSetBits(s_event_group, EVT_TTS_REQUEST);
    }
}

/* ==== UART 帧回调 ==== */
static void on_uart_frame(const med_uart_frame_t *frame, void *user_data)
{
    if (!frame->valid) return;

    if (s_frame_mutex) xSemaphoreTake(s_frame_mutex, portMAX_DELAY);
    memcpy(&s_last_frame, frame, sizeof(med_uart_frame_t));
    if (s_frame_mutex) xSemaphoreGive(s_frame_mutex);

    if (s_event_group) {
        xEventGroupSetBits(s_event_group, EVT_UART_FRAME_READY);
    }
}

/* 前向声明 */
void med_vortex_on_asr_result(int cmd_id);

/* ==== ASR 结果回调 ==== */
static void med_asr_on_result(int cmd_id, float confidence)
{
    ESP_LOGI(TAG, "ASR 识别结果: cmd=%d conf=%.2f", cmd_id, confidence);
    med_vortex_on_asr_result(cmd_id);
}

/* ==== RFID 鉴权回调 ==== */
static void on_rfid_auth(bool ok, uint16_t user_id, const char *name)
{
    s_rfid_auth_ok  = ok;
    s_rfid_user_id  = user_id;
    if (name) {
        strncpy(s_rfid_user_name, name, sizeof(s_rfid_user_name) - 1);
        s_rfid_user_name[sizeof(s_rfid_user_name) - 1] = '\0';
    } else {
        strncpy(s_rfid_user_name, "未知用户", sizeof(s_rfid_user_name) - 1);
        s_rfid_user_name[sizeof(s_rfid_user_name) - 1] = '\0';
    }
    if (s_event_group) {
        xEventGroupSetBits(s_event_group, EVT_RFID_AUTH);
    }
}

/* ==== 唤醒词回调 ==== */
static void med_asr_on_wakeup(void)
{
    ESP_LOGI(TAG, ">>> 唤醒词触发 <<<");
    med_oled_set_mode(MED_OLED_LISTENING);
    med_vortex_speak("\xe6\x88\x91\xe5\x9c\xa8", MED_AUDIO_PRIO_P2);  /* 我在 */
}

/* ==== FAQ 未识别命令回调 ==== */
static void med_asr_on_unknown(const char *raw_text)
{
    if (!raw_text || raw_text[0] == '\0') return;
    ESP_LOGI(TAG, "未识别命令, 查 FAQ: %s", raw_text);

    const char *answer = med_faq_query(raw_text);
    if (answer) {
        med_vortex_speak(answer, MED_AUDIO_PRIO_P2);
    } else {
        med_vortex_speak("抱歉，我没有理解您的问题。请尝试说：帮助。",
                         MED_AUDIO_PRIO_P2);
    }
}

/* ==== 测试用: 帧注入接口 (供 med_vortex_test.c 调用) ==== */
void med_vortex_on_uart_frame_inject(const med_uart_frame_t *frame)
{
    on_uart_frame(frame, NULL);
}

/* ==== ASR 命令回调 ==== */
void med_vortex_on_asr_result(int cmd_id)
{
    s_asr_cmd_id = cmd_id;
    if (s_event_group) {
        xEventGroupSetBits(s_event_group, EVT_ASR_CMD_READY);
    }
}

/* ==== 耗材位置静态表 ==== */
typedef struct { int cmd_id; const char *name_cn; uint8_t cabinet; uint8_t row; uint8_t col; } item_loc_t;
static const item_loc_t s_item_locs[] = {
    /* 一号柜 */
    {MED_CMD_QUERY_JIUJING,     "酒精",         1, 1, 1},
    {MED_CMD_QUERY_KAISAILU,    "开塞露",       1, 1, 2},
    {MED_CMD_QUERY_YIJUNFEN,    "皮肤抑菌粉",   1, 1, 3},
    /* 二号柜 */
    {MED_CMD_QUERY_DIANFU,      "碘伏",         2, 1, 1},
    {MED_CMD_QUERY_SHUANGYANGSHUI, "双氧水",    2, 1, 2},
    /* 三号柜 */
    {MED_CMD_QUERY_SHENGLIYENSHUI, "生理盐水",  3, 1, 1},
    {MED_CMD_QUERY_MIANQIAN,    "棉签",         3, 1, 2},
    {MED_CMD_QUERY_SHOUTAO,     "一次性手套",   3, 1, 3},
};
#define ITEM_LOCS_NUM  (sizeof(s_item_locs) / sizeof(s_item_locs[0]))

/* ==== ASR 命令处理 ==== */
/*
 * 命令词 ID 映射 (需与 ASR 模型词表一致):
 *   0 = 查询实时重量
 *   1 = 查询耗材余量
 *   2 = 查询环境数值
 *   3 = 重启语音助理
 *   4 = 帮助/FAQ查询
 *  10+ = 耗材位置查询 (刷卡后生效)
 */
static void process_asr_command(int cmd_id)
{
    ESP_LOGI(TAG, "处理 ASR 命令 ID=%d, 当前状态=%d", cmd_id, s_state);

    /* 待机守卫: 非重启命令在待机时忽略 */
    if (s_state == MED_STATE_IDLE && cmd_id != MED_CMD_REBOOT) {
        ESP_LOGD(TAG, "待机中，命令 %d 忽略", cmd_id);
        return;
    }

    switch (cmd_id) {
    case MED_CMD_QUERY_WEIGHT: /* 查重量 */
        med_vortex_speak(med_status_get(MED_STATUS_QUERYING), MED_AUDIO_PRIO_P2);
        med_uart_send_cmd(0x02, 0x00);
        med_vortex_set_state(MED_STATE_WAIT_REPLY);
        start_auth_timeout(5000);
        break;

    case MED_CMD_QUERY_STOCK: /* 查余量 */
        med_vortex_speak(med_status_get(MED_STATUS_QUERYING), MED_AUDIO_PRIO_P2);
        med_uart_send_cmd(0x03, 0x00);
        med_vortex_set_state(MED_STATE_WAIT_REPLY);
        start_auth_timeout(5000);
        break;

    case MED_CMD_QUERY_ENV: /* 查温度/湿度 */
        med_vortex_speak(med_status_get(MED_STATUS_QUERYING), MED_AUDIO_PRIO_P2);
        med_uart_send_cmd(0x04, 0x00);
        med_vortex_set_state(MED_STATE_WAIT_REPLY);
        start_auth_timeout(5000);
        break;

    case MED_CMD_REBOOT: /* 重启 */
        med_oled_set_mode(MED_OLED_INFO);
        med_oled_set_text("Rebooting...", "");
        vTaskDelay(pdMS_TO_TICKS(500));
        esp_restart();
        break;

    case MED_CMD_HELP: /* 帮助 */
        med_oled_set_mode(MED_OLED_INFO);
        med_oled_set_text("智能助手", "请提问");
        med_vortex_speak(
            "请先刷卡验证身份，再直接说耗材名称。",
            MED_AUDIO_PRIO_P2);
        break;

    default:
        /* 检查是否为耗材查询命令 (ID >= 10) */
        if (cmd_id >= MED_CMD_QUERY_ITEM_BASE) {
            /* 未鉴权则静默拒绝 */
            if (g_session_user_id == 0) {
                ESP_LOGD(TAG, "未鉴权，耗材查询命令 %d 静默拒绝", cmd_id);
                return;
            }
            /* 查本地静态表 */
            for (int i = 0; i < (int)ITEM_LOCS_NUM; i++) {
                if (s_item_locs[i].cmd_id == cmd_id) {
                    char buf[TTS_TEXT_BUF_SIZE];
                    char oled_buf[TEXT_BUF_LEN];
                    snprintf(buf, sizeof(buf), "%s在%d号柜第%d排第%d个",
                             s_item_locs[i].name_cn,
                             s_item_locs[i].cabinet,
                             s_item_locs[i].row,
                             s_item_locs[i].col);
                    med_vortex_speak(buf, MED_AUDIO_PRIO_P2);
                    snprintf(oled_buf, sizeof(oled_buf), "%d号柜 排%d 格%d",
                             s_item_locs[i].cabinet,
                             s_item_locs[i].row,
                             s_item_locs[i].col);
                    med_oled_set_mode(MED_OLED_INFO);
                    med_oled_set_text(s_item_locs[i].name_cn, oled_buf);
                    return;
                }
            }
            med_vortex_speak("抱歉，未找到该耗材的位置信息。", MED_AUDIO_PRIO_P2);
        } else {
            ESP_LOGW(TAG, "未知 ASR 命令 ID=%d", cmd_id);
        }
        break;
    }
}

/* ==== UART 帧分发处理 ==== */
static void process_uart_frame(const med_uart_frame_t *frame)
{
    ESP_LOGI(TAG, "处理 UART 帧 CMD=0x%02X, 数据长度=%d", frame->cmd, frame->data_len);

    switch (frame->cmd) {

    /* ---- 0x62: 动态鉴权回传 ---- */
    /* 格式: [result][user_id_h][user_id_l][name_len][name...] */
    /* result=0x00:通过, result=0x01:失败 */
    case 0x62: {
        cancel_timeout();
        if (frame->data_len < 1) break;

        uint8_t result = frame->data[0];

        if (result != 0x00) {
            ESP_LOGW(TAG, "动态鉴权失败 result=0x%02X", result);
            med_vortex_speak(med_status_get(MED_STATUS_AUTH_FAIL), MED_AUDIO_PRIO_P0);
            med_oled_set_alarm("权限不足");
            vTaskDelay(pdMS_TO_TICKS(2000));
            med_oled_clear_alarm();
            med_vortex_reset_to_idle();
            break;
        }

        /* 鉴权通过: 解析用户 ID 和姓名 */
        uint16_t user_id = 0;
        if (frame->data_len >= 3) {
            user_id = (frame->data[1] << 8) | frame->data[2];
        }
        char name_buf[32] = "用户";
        if (frame->data_len >= 5) {
            uint8_t nl = frame->data[3];
            if (nl > frame->data_len - 4) nl = frame->data_len - 4;
            if (nl > 0 && nl < sizeof(name_buf)) {
                memcpy(name_buf, &frame->data[4], nl);
                name_buf[nl] = '\0';
            }
        }

        ESP_LOGI(TAG, "动态鉴权通过: uid=%d name=%s", user_id, name_buf);

        char buf[TTS_TEXT_BUF_SIZE];
        snprintf(buf, sizeof(buf), "%s，%s", name_buf,
                 med_status_get(MED_STATUS_AUTH_OK));
        med_vortex_speak(buf, MED_AUDIO_PRIO_P2);
        med_oled_set_mode(MED_OLED_AUTH);
        med_oled_set_text(name_buf, "鉴权通过");

        med_vortex_set_state(MED_STATE_IDLE);
        break;
    }

    /* ---- 0x65: 管制耗材二合一校验异常 ---- */
    case 0x65: {
        if (frame->data_len < 1) break;
        uint8_t anomaly_flag = frame->data[0];

        /* 仅 3 号柜激活 */
        if (current_op_cabinet != 0x13) {
            ESP_LOGI(TAG, "0x65 异常帧忽略: 当前柜号=0x%02X (非3号柜)", current_op_cabinet);
            break;
        }

        if (anomaly_flag == 0x01) {
            ESP_LOGW(TAG, "!! 管制品RFID异常 → P0最高优先级 !!");

            UBaseType_t orig_prio = uxTaskPriorityGet(NULL);
            vTaskPrioritySet(NULL, configMAX_PRIORITIES - 1);

            med_vortex_set_state(MED_STATE_ALARM);
            med_oled_set_alarm("RFID异常");

            /* 循环播报3次 */
            for (int i = 0; i < 3; i++) {
                med_vortex_speak(med_status_get(MED_STATUS_RFID_ANOMALY), MED_AUDIO_PRIO_P0);
                vTaskDelay(pdMS_TO_TICKS(3000));
            }

            vTaskPrioritySet(NULL, orig_prio);
            med_oled_clear_alarm();
            med_vortex_set_state(MED_STATE_IDLE);
        }
        break;
    }

    /* ---- 0xB1: 重量回传 ---- */
    case 0xB1: {
        cancel_timeout();
        if (frame->data_len < 2) break;

        uint16_t weight_g = (frame->data[0] << 8) | frame->data[1];

        char buf[TTS_TEXT_BUF_SIZE];
        if (weight_g > 1000) {
            float kg = weight_g / 1000.0f;
            char *num_str = med_vortex_num_to_cn(kg, true);
            snprintf(buf, sizeof(buf), "%s%s%s",
                     med_status_get(MED_STATUS_WEIGHT_PREFIX), num_str,
                     med_status_get(MED_STATUS_KG));
        } else {
            char *num_str = med_vortex_num_to_cn((float)weight_g, false);
            snprintf(buf, sizeof(buf), "%s%s%s",
                     med_status_get(MED_STATUS_WEIGHT_PREFIX), num_str,
                     med_status_get(MED_STATUS_GRAM));
        }
        med_vortex_speak(buf, MED_AUDIO_PRIO_P2);
        med_oled_set_mode(MED_OLED_INFO);

        char oled_buf[TEXT_BUF_LEN];
        snprintf(oled_buf, sizeof(oled_buf), "%u g", weight_g);
        med_oled_set_text("重量", oled_buf);
        med_vortex_set_state(MED_STATE_IDLE);
        break;
    }

    /* ---- 0xB2: 温湿度回传 ---- */
    case 0xB2: {
        cancel_timeout();
        if (frame->data_len < 4) break;

        int16_t temp_x10 = (int16_t)((frame->data[0] << 8) | frame->data[1]);
        int16_t humi_x10 = (int16_t)((frame->data[2] << 8) | frame->data[3]);

        float temp = temp_x10 / 10.0f;
        float humi = humi_x10 / 10.0f;

        char *temp_str = med_vortex_num_to_cn(temp, true);
        char buf[TTS_TEXT_BUF_SIZE];
        snprintf(buf, sizeof(buf), "%s%s度，",
                 med_status_get(MED_STATUS_TEMP_PREFIX), temp_str);

        char *humi_str = med_vortex_num_to_cn(humi, true);
        char buf2[128];
        snprintf(buf2, sizeof(buf2), "%s%s%%",
                 med_status_get(MED_STATUS_HUMID_PREFIX), humi_str);
        strncat(buf, buf2, sizeof(buf) - strlen(buf) - 1);

        med_vortex_speak(buf, MED_AUDIO_PRIO_P2);
        med_oled_set_mode(MED_OLED_INFO);

        char oled_buf2[TEXT_BUF_LEN];
        snprintf(oled_buf2, sizeof(oled_buf2), "T:%.1fC H:%.1f%%", temp, humi);
        med_oled_set_text("环境", oled_buf2);
        med_vortex_set_state(MED_STATE_IDLE);
        break;
    }

    /* ---- 0xB4: 余量回传 ---- */
    case 0xB4: {
        cancel_timeout();
        if (frame->data_len < 2) break;

        uint16_t remain = (frame->data[0] << 8) | frame->data[1];

        char *num_str = med_vortex_num_to_cn((float)remain, false);
        char buf[TTS_TEXT_BUF_SIZE];
        snprintf(buf, sizeof(buf), "%s%s",
                 med_status_get(MED_STATUS_REMAIN_PREFIX), num_str);

        med_vortex_speak(buf, MED_AUDIO_PRIO_P2);
        med_oled_set_mode(MED_OLED_INFO);

        char oled_buf[TEXT_BUF_LEN];
        snprintf(oled_buf, sizeof(oled_buf), "余量: %u", remain);
        med_oled_set_text("耗材", oled_buf);
        med_vortex_set_state(MED_STATE_IDLE);
        break;
    }

    /* ---- 0x51: 余量预警 ---- */
    case 0x51: {
        ESP_LOGW(TAG, "余量预警帧 → P1 强制插播");
        med_vortex_speak(med_status_get(MED_STATUS_LOW_STOCK), MED_AUDIO_PRIO_P1);
        med_oled_set_mode(MED_OLED_INFO);
        med_oled_set_text("预警", "余量不足");
        break;
    }

    /* ---- 0x66: 结算清单 ---- */
    case 0x66: {
        cancel_timeout();
        if (frame->data_len < 1) break;

        uint8_t item_count = frame->data[0];
        if (item_count == 0 || frame->data_len < 1 + item_count * 2) break;

        char buf[TTS_TEXT_BUF_SIZE];
        snprintf(buf, sizeof(buf), "%s：", med_status_get(MED_STATUS_LIST_PREFIX));

        const char *checkout_items[CHECKOUT_MAX_ITEMS];
        uint8_t     checkout_counts[CHECKOUT_MAX_ITEMS];
        uint8_t     valid_items = 0;

        for (uint8_t i = 0; i < item_count && i < CHECKOUT_MAX_ITEMS; i++) {
            uint16_t item_id = (frame->data[1 + i * 2] << 8) | frame->data[2 + i * 2];
            const med_item_entry_t *item = med_item_lookup(item_id);
            if (item) {
                checkout_items[valid_items] = item->name;
                checkout_counts[valid_items] = 1;
                valid_items++;

                if (valid_items > 1 && i == item_count - 1) {
                    strncat(buf, med_status_get(MED_STATUS_LIST_CONJUNCTION),
                            sizeof(buf) - strlen(buf) - 1);
                } else if (valid_items > 1) {
                    strncat(buf, "，", sizeof(buf) - strlen(buf) - 1);
                }
                strncat(buf, item->name, sizeof(buf) - strlen(buf) - 1);
            }
        }
        strncat(buf, "。", sizeof(buf) - strlen(buf) - 1);

        med_vortex_speak(buf, MED_AUDIO_PRIO_P2);

        if (valid_items > 0) {
            med_oled_set_checkout_list(checkout_items, checkout_counts, valid_items);
        }
        break;
    }

    /* ---- 0xB0: 位置查询回传 ---- */
    case 0xB0: {
        cancel_timeout();
        if (frame->data_len < 3) break;

        uint16_t item_id  = (frame->data[0] << 8) | frame->data[1];
        uint8_t  cab_num  = frame->data[2];

        const med_item_entry_t *item = med_item_lookup(item_id);
        const char *name = item ? item->name : "未知耗材";

        char *cab_str = med_vortex_num_to_cn((float)cab_num, false);
        char buf[TTS_TEXT_BUF_SIZE];
        snprintf(buf, sizeof(buf), "%s%s%s%s",
                 name, med_status_get(MED_STATUS_ITEM_LOCATION_PREFIX),
                 cab_str, med_status_get(MED_STATUS_ITEM_LOCATION_SUFFIX));

        med_vortex_speak(buf, MED_AUDIO_PRIO_P2);
        med_oled_set_mode(MED_OLED_INFO);

        char oled_buf2[TEXT_BUF_LEN];
        snprintf(oled_buf2, sizeof(oled_buf2), "%d号柜", cab_num);
        med_oled_set_text(name, oled_buf2);
        med_vortex_set_state(MED_STATE_IDLE);
        break;
    }

    /* ---- 心跳帧或其他 ---- */
    default:
        ESP_LOGD(TAG, "未处理的帧 CMD=0x%02X", frame->cmd);
        break;
    }
}

/* ==== 主任务 ==== */
static void med_vortex_main_task(void *arg)
{
    ESP_LOGI(TAG, "Med-Vortex 主任务启动, Core=%d", xPortGetCoreID());

    med_vortex_print_heap_info();

    /* 开机显示待机界面，不播欢迎词 */
    med_oled_set_mode(MED_OLED_STANDBY);
    med_oled_set_text("请刷卡", "等待鉴权");

    while (1) {
        EventBits_t bits = xEventGroupWaitBits(
            s_event_group,
            EVT_UART_FRAME_READY | EVT_TTS_REQUEST | EVT_TIMEOUT |
            EVT_ASR_CMD_READY | EVT_RFID_AUTH,
            pdTRUE,
            pdFALSE,
            pdMS_TO_TICKS(1000)
        );

        /* ---- RFID 鉴权处理 ---- */
        if (bits & EVT_RFID_AUTH) {
            bool  auth_ok   = s_rfid_auth_ok;
            uint16_t uid    = s_rfid_user_id;
            char name_copy[32];
            strncpy(name_copy, s_rfid_user_name, sizeof(name_copy) - 1);
            name_copy[sizeof(name_copy) - 1] = '\0';

            if (!auth_ok) {
                /* 鉴权失败 */
                med_asr_pause();
                med_vortex_speak("身份验证失败", MED_AUDIO_PRIO_P1);
                /* 清空积压 ASR 事件 */
                xEventGroupClearBits(s_event_group, EVT_ASR_CMD_READY);
                s_asr_cmd_id = -1;
                continue;
            }

            /* 鉴权成功: 建立会话 */
            g_session_user_id = uid;
            strncpy(g_session_user_name, name_copy, sizeof(g_session_user_name) - 1);
            g_session_user_name[sizeof(g_session_user_name) - 1] = '\0';

            /* 通知主控开始会话: 0x63 [uid_h][uid_l][name_len][name...] */
            {
                uint8_t nl = (uint8_t)strlen(name_copy);
                uint8_t auth_payload[3 + 31];
                auth_payload[0] = (uint8_t)(uid >> 8);
                auth_payload[1] = (uint8_t)(uid & 0xFF);
                auth_payload[2] = nl;
                memcpy(&auth_payload[3], name_copy, nl);
                med_uart_send_frame(0x63, auth_payload, (uint8_t)(3 + nl));
            }

            char greet_buf[TTS_TEXT_BUF_SIZE];
            snprintf(greet_buf, sizeof(greet_buf),
                     "%s，您好！请问需要什么耗材？", name_copy);
            med_oled_set_mode(MED_OLED_AUTH);
            med_oled_set_text(name_copy, "请说耗材名称");

            /* 清空积压 ASR 事件，再恢复 ASR */
            xEventGroupClearBits(s_event_group, EVT_ASR_CMD_READY);
            s_asr_cmd_id = -1;
            med_asr_resume();
            med_vortex_set_state(MED_STATE_WAIT_QUERY);
            start_auth_timeout(60000);

            med_vortex_speak(greet_buf, MED_AUDIO_PRIO_P2);
            /* 问候语播完后再进入命令词阶段，避免 6 秒窗口在播报期间空耗 */
            med_asr_enter_command_stage();
        }

        /* ---- ASR 命令处理 ---- */
        if (bits & EVT_ASR_CMD_READY) {
            int cmd_id = s_asr_cmd_id;
            s_asr_cmd_id = -1;
            process_asr_command(cmd_id);
        }

        /* ---- UART 帧处理 ---- */
        if (bits & EVT_UART_FRAME_READY) {
            med_uart_frame_t frame;
            if (s_frame_mutex) xSemaphoreTake(s_frame_mutex, portMAX_DELAY);
            memcpy(&frame, &s_last_frame, sizeof(frame));
            if (s_frame_mutex) xSemaphoreGive(s_frame_mutex);

            process_uart_frame(&frame);
        }

        /* ---- TTS 播报请求 ---- */
        if (bits & EVT_TTS_REQUEST) {
            if (s_tts_pending) {
                med_system_state_t resume_state = s_state;
                s_current_speak_prio = s_tts_pending_prio;
                med_vortex_set_state(MED_STATE_SPEAKING);

                ESP_LOGI(TAG, "TTS 播报 [P%d]: %s", s_current_speak_prio, s_tts_text);

                int speed = (s_current_speak_prio == MED_AUDIO_PRIO_P0)
                            ? MED_TTS_SPEED_FAST : MED_TTS_SPEED_NORMAL;

                med_voice_speak(s_tts_text, speed);

                s_tts_pending = false;
                s_current_speak_prio = MED_AUDIO_PRIO_P2;

                if (s_state == MED_STATE_SPEAKING) {
                    med_vortex_set_state(resume_state);
                }
            }
        }

        /* ---- 超时处理 ---- */
        if (bits & EVT_TIMEOUT) {
            ESP_LOGW(TAG, "操作超时, 当前状态=%d", s_state);
            if (s_state == MED_STATE_WAIT_QUERY) {
                /* 60s 无操作则说姓名+退出提示 */
                char bye_buf[TTS_TEXT_BUF_SIZE];
                snprintf(bye_buf, sizeof(bye_buf),
                         "%s，会话已超时，感谢使用。", g_session_user_name);
                med_vortex_speak(bye_buf, MED_AUDIO_PRIO_P2);
                vTaskDelay(pdMS_TO_TICKS(2000));
                med_vortex_reset_to_idle();
                med_oled_set_text("请刷卡", "等待鉴权");
            } else if (s_state == MED_STATE_WAIT_AUTH ||
                       s_state == MED_STATE_WAIT_AUTH_65 ||
                       s_state == MED_STATE_WAIT_REPLY) {
                med_vortex_speak(med_status_get(MED_STATUS_TIMEOUT), MED_AUDIO_PRIO_P2);
                vTaskDelay(pdMS_TO_TICKS(2000));
                med_vortex_reset_to_idle();
                med_oled_set_text("请刷卡", "等待鉴权");
            }
        }
    }
}

/* ==== 初始化 ==== */
void med_vortex_init(void)
{
    ESP_LOGI(TAG, "========================================");
    ESP_LOGI(TAG, " Med-Vortex 医疗SPD智能柜系统 v1.0");
    ESP_LOGI(TAG, "========================================");

    /* 创建同步原语 */
    s_state_mutex = xSemaphoreCreateMutex();
    s_frame_mutex = xSemaphoreCreateMutex();
    xAudioI2SMutex = xSemaphoreCreateBinary();
    xSemaphoreGive(xAudioI2SMutex);
    s_event_group = xEventGroupCreate();

    /* 初始化子模块 */
    med_tts_init();
    med_oled_init();
    med_faq_init();
    med_item_db_init();

#if MED_VORTEX_TEST_MODE
    ESP_LOGW(TAG, ">>> 测试模式已启用 <<<");
    ESP_LOGW(TAG, ">>> 请用 USB-TTL 连接 GPIO%d(TX)/GPIO%d(RX) <<<",
             MED_UART_TX_PIN, MED_UART_RX_PIN);
    med_test_init();
#else
    /* 正常模式: 启动 UART + TTS + ASR */
    med_uart_init();
    med_uart_set_callback(on_uart_frame, NULL);

    med_voice_init();

    med_asr_set_callback(med_asr_on_result);
    med_asr_set_wakeup_callback(med_asr_on_wakeup);
    med_asr_set_unknown_callback(med_asr_on_unknown);
    med_asr_init();
    med_asr_pause();

    med_rfid_set_callback(on_rfid_auth);
    med_rfid_init();
#endif

    /* 创建超时定时器 */
    esp_timer_create_args_t timer_args = {
        .callback        = timeout_cb,
        .arg             = NULL,
        .dispatch_method = ESP_TIMER_TASK,
        .name            = "med_timeout",
    };
    ESP_ERROR_CHECK(esp_timer_create(&timer_args, &s_timeout_timer));

    med_vortex_print_heap_info();

    /* 创建主任务, 绑定 Core 1, 栈 16384 */
    xTaskCreatePinnedToCore(
        med_vortex_main_task,
        "med_vortex_task",
        16384,
        NULL,
        5,
        &s_main_task_handle,
        1
    );

    ESP_LOGI(TAG, "Med-Vortex 系统初始化完成");
}