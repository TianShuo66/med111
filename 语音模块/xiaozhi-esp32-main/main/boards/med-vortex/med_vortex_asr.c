#include "med_vortex_asr.h"
#include "med_vortex_task.h"
#include "config.h"

#include <string.h>
#include <esp_log.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/event_groups.h>

#include "esp_afe_sr_iface.h"
#include "esp_afe_sr_models.h"
#include "esp_afe_config.h"
#include "esp_mn_iface.h"
#include "esp_mn_models.h"
#include "esp_mn_speech_commands.h"
#include "model_path.h"

#define TAG "MedASR"

/* ---- 内部状态 ---- */
static const esp_afe_sr_iface_t *afe_handle  = NULL;
static esp_afe_sr_data_t        *afe_data    = NULL;
static const esp_mn_iface_t     *multinet    = NULL;
static model_iface_data_t       *mn_data     = NULL;
static srmodel_list_t           *sr_models   = NULL;

static med_asr_result_cb_t   s_result_cb  = NULL;
static med_asr_wakeup_cb_t   s_wakeup_cb  = NULL;
static volatile bool         s_running    = false;
static volatile bool         s_paused     = false;
static TaskHandle_t          s_feed_task  = NULL;
static TaskHandle_t          s_detect_task = NULL;

/* ---- 两阶段状态 ---- */
typedef enum {
    ASR_STAGE_WAKEWORD = 0,
    ASR_STAGE_COMMAND,
} asr_stage_t;

static volatile asr_stage_t s_stage = ASR_STAGE_WAKEWORD;

/* ---- 命令词注册 ---- */
static void register_commands(void)
{
    esp_mn_commands_clear();

    /* 操作命令 */
    esp_mn_commands_add(MED_CMD_QUERY_WEIGHT, "cha zhong liang");
    esp_mn_commands_add(MED_CMD_QUERY_STOCK,  "cha yu liang");
    esp_mn_commands_add(MED_CMD_QUERY_ENV,    "cha wen du");
    esp_mn_commands_add(MED_CMD_QUERY_ENV,    "cha shi du");
    esp_mn_commands_add(MED_CMD_REBOOT,       "chong qi");
    esp_mn_commands_add(MED_CMD_HELP,         "bang zhu");

    /* 耗材位置查询 — 一号柜 */
    esp_mn_commands_add(MED_CMD_QUERY_JIUJING,        "jiu jing");
    esp_mn_commands_add(MED_CMD_QUERY_KAISAILU,       "kai sai lu");
    esp_mn_commands_add(MED_CMD_QUERY_YIJUNFEN,       "yi jun fen");
    esp_mn_commands_add(MED_CMD_QUERY_YIJUNFEN,       "pi fu yi jun fen");

    /* 耗材位置查询 — 二号柜 */
    esp_mn_commands_add(MED_CMD_QUERY_DIANFU,         "dian fu");
    esp_mn_commands_add(MED_CMD_QUERY_SHUANGYANGSHUI, "shuang yang shui");

    /* 耗材位置查询 — 三号柜 */
    esp_mn_commands_add(MED_CMD_QUERY_SHENGLIYENSHUI, "sheng li yan shui");
    esp_mn_commands_add(MED_CMD_QUERY_MIANQIAN,       "mian qian");
    esp_mn_commands_add(MED_CMD_QUERY_SHOUTAO,        "shou tao");
    esp_mn_commands_add(MED_CMD_QUERY_SHOUTAO,        "yi ci xing shou tao");

    esp_mn_error_t *err = esp_mn_commands_update(multinet, mn_data);
    if (err) {
        for (int i = 0; i < err->num; i++) {
            ESP_LOGW(TAG, "命令词注册失败: %s", err->phrases[i]->string);
        }
    }
    multinet->print_active_speech_commands(mn_data);
    ESP_LOGI(TAG, "命令词注册完成");
}

/* ---- AFE Feed 任务 ---- */
static void audio_feed_task(void *arg)
{
    extern bool med_asr_read_audio(int16_t *buf, int samples);

    int feed_chunksize = afe_handle->get_feed_chunksize(afe_data);
    int feed_channel   = afe_handle->get_feed_channel_num(afe_data);
    int audio_size     = feed_chunksize * feed_channel * sizeof(int16_t);

    int16_t *buf = (int16_t *)heap_caps_malloc(audio_size, MALLOC_CAP_SPIRAM);
    if (!buf) {
        ESP_LOGE(TAG, "feed 缓冲区分配失败");
        vTaskDelete(NULL);
        return;
    }

    ESP_LOGI(TAG, "Feed 任务启动 chunksize=%d channels=%d Core=%d",
             feed_chunksize, feed_channel, xPortGetCoreID());

    while (s_running) {
        if (s_paused) {
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        if (med_asr_read_audio(buf, feed_chunksize * feed_channel)) {
            afe_handle->feed(afe_data, buf);
        } else {
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }

    heap_caps_free(buf);
    vTaskDelete(NULL);
}

/* ---- AFE Detect 任务（两阶段）---- */
static void audio_detect_task(void *arg)
{
    ESP_LOGI(TAG, "Detect 任务启动 Core=%d", xPortGetCoreID());

    while (s_running) {
        if (s_paused) {
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }

        afe_fetch_result_t *res = afe_handle->fetch(afe_data);
        if (!res || res->ret_value == ESP_FAIL) continue;

        /* 阶段1：等待唤醒词 */
        if (s_stage == ASR_STAGE_WAKEWORD) {
            if (res->wakeup_state == WAKENET_DETECTED) {
                ESP_LOGI(TAG, ">>> 唤醒词检测到 <<<");
                if (s_wakeup_cb) s_wakeup_cb();
                s_stage = ASR_STAGE_COMMAND;
                afe_handle->disable_wakenet(afe_data);
                multinet->clean(mn_data);
                ESP_LOGI(TAG, "进入命令识别（6秒窗口）");
            }
            continue;
        }

        /* 阶段2：命令词识别 */
        esp_mn_state_t mn_state = multinet->detect(mn_data, res->data);

        if (mn_state == ESP_MN_STATE_DETECTED) {
            esp_mn_results_t *result = multinet->get_results(mn_data);
            if (result && result->num > 0) {
                int   cmd_id = result->command_id[0];
                float prob   = result->prob[0];
                ESP_LOGI(TAG, ">>> 命令: cmd_id=%d prob=%.2f", cmd_id, prob);
                if (s_result_cb) s_result_cb(cmd_id, prob);
            }
            s_stage = ASR_STAGE_WAKEWORD;
            afe_handle->enable_wakenet(afe_data);
        }

        if (mn_state == ESP_MN_STATE_TIMEOUT) {
            ESP_LOGI(TAG, "命令识别超时，回到唤醒词等待");
            s_stage = ASR_STAGE_WAKEWORD;
            afe_handle->enable_wakenet(afe_data);
        }
    }

    vTaskDelete(NULL);
}

/* ---- 公开接口 ---- */
void med_asr_set_callback(med_asr_result_cb_t cb)        { s_result_cb  = cb; }
void med_asr_set_wakeup_callback(med_asr_wakeup_cb_t cb) { s_wakeup_cb  = cb; }
void med_asr_set_unknown_callback(med_asr_unknown_cb_t cb) { (void)cb; }  /* 本版本不使用，保留符号 */

void med_asr_pause(void)
{
    s_paused = true;
    ESP_LOGI(TAG, "ASR 已暂停");
}

void med_asr_resume(void)
{
    s_paused = false;
    ESP_LOGI(TAG, "ASR 已恢复");
}

void med_asr_enter_command_stage(void)
{
    if (!afe_handle || !afe_data) {
        ESP_LOGW(TAG, "ASR 未初始化，跳过 enter_command_stage");
        return;
    }
    s_stage = ASR_STAGE_COMMAND;
    afe_handle->disable_wakenet(afe_data);
    multinet->clean(mn_data);
    ESP_LOGI(TAG, "直接进入命令词识别阶段（刷卡触发，6秒窗口）");
}

bool med_asr_is_running(void)
{
    return s_running && !s_paused;
}

void med_asr_init(void)
{
    ESP_LOGI(TAG, "=== 初始化离线 ASR（唤醒词 + 命令词）===");

    /* 1. 加载模型 */
    sr_models = esp_srmodel_init("model");
    if (!sr_models) {
        ESP_LOGE(TAG, "模型加载失败");
        return;
    }

    /* 2. 配置 AFE（单麦，启用 WakeNet）*/
    afe_config_t *afe_cfg = afe_config_init("M", sr_models,
                                             AFE_TYPE_SR, AFE_MODE_HIGH_PERF);
    if (!afe_cfg) {
        ESP_LOGE(TAG, "AFE 配置失败");
        return;
    }
    afe_cfg->aec_init      = false;
    afe_cfg->se_init       = false;
    afe_cfg->wakenet_init  = true;
    afe_cfg->memory_alloc_mode      = AFE_MEMORY_ALLOC_MORE_PSRAM;
    afe_cfg->afe_perferred_core     = 1;
    afe_cfg->afe_perferred_priority = 5;

    afe_handle = esp_afe_handle_from_config(afe_cfg);
    afe_data   = afe_handle->create_from_config(afe_cfg);
    afe_config_free(afe_cfg);
    if (!afe_data) {
        ESP_LOGE(TAG, "AFE 创建失败");
        return;
    }

    char *wn_name = esp_srmodel_filter(sr_models, ESP_WN_PREFIX, NULL);
    if (wn_name) ESP_LOGI(TAG, "唤醒词模型: %s", wn_name);

    /* 3. 初始化 MultiNet */
    char *mn_name = esp_srmodel_filter(sr_models, ESP_MN_PREFIX, ESP_MN_CHINESE);
    if (!mn_name) {
        ESP_LOGE(TAG, "未找到中文 MultiNet 模型");
        return;
    }
    multinet = esp_mn_handle_from_name(mn_name);
    mn_data  = multinet->create(mn_name, 6000);
    if (!mn_data) {
        ESP_LOGE(TAG, "MultiNet 创建失败");
        return;
    }

    /* 4. 注册命令词 */
    esp_mn_commands_alloc(multinet, mn_data);
    register_commands();

    /* 5. 启动任务 */
    s_running = true;
    s_paused  = false;
    s_stage   = ASR_STAGE_WAKEWORD;

    xTaskCreatePinnedToCore(audio_feed_task,   "med_asr_feed",
                            4096,  NULL, 5, &s_feed_task,   1);
    xTaskCreatePinnedToCore(audio_detect_task, "med_asr_detect",
                            16384, NULL, 8, &s_detect_task, 1);

    ESP_LOGI(TAG, "=== ASR 初始化完成，说\"你好小智\"唤醒 ===");
}
