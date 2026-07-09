#include "med_vortex_voice.h"
#include "med_vortex_asr.h"
#include "med_vortex_task.h"
#include "config.h"

#include <string.h>
#include <esp_log.h>
#include <esp_partition.h>
#include <esp_heap_caps.h>
#include <spi_flash_mmap.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

/* ESP-TTS */
#include "esp_tts.h"
#include "esp_tts_voice.h"
#include "esp_tts_voice_template.h"

#define TAG "MedVoice"

/*============================================================================
 * Med-Vortex TTS 语音合成实现
 *
 * 流程:
 *   1. 从 voice_data Flash 分区 mmap 加载语音库
 *   2. esp_tts_parse_chinese() 解析文本
 *   3. esp_tts_stream_play() 循环获取 PCM 片段
 *   4. 通过 AudioCodec->OutputData() 送入 I2S
 *
 * 互锁:
 *   播报前: med_asr_pause() 暂停识别, xAudioI2SMutex 加锁
 *   播报后: xAudioI2SMutex 释放, med_asr_resume() 恢复识别
 *============================================================================*/

static esp_tts_handle_t    *s_tts_handle = NULL;
static esp_tts_voice_t     *s_voice      = NULL;
static spi_flash_mmap_handle_t s_mmap_handle = 0;
static volatile bool        s_speaking   = false;
static volatile bool        s_stop_req   = false;

/* 从 board.cc 获取 AudioCodec 输出接口 */
extern void med_voice_output_pcm(const int16_t *data, int samples);

bool med_voice_init(void)
{
    ESP_LOGI(TAG, "=== 初始化 TTS 语音合成 ===");

    /* 1. 查找 voice_data 分区 */
    const esp_partition_t *part = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "voice_data");

    if (!part) {
        ESP_LOGE(TAG, "未找到 voice_data 分区! 请检查分区表");
        ESP_LOGW(TAG, "TTS 将以静默模式运行 (只输出日志, 不播放)");
        return false;
    }

    ESP_LOGI(TAG, "voice_data 分区: offset=0x%lx size=%lu KB",
             part->address, part->size / 1024);

    /* 2. mmap 映射到内存 */
    const void *voice_data_ptr = NULL;
    esp_err_t err = esp_partition_mmap(part, 0, part->size,
                                       ESP_PARTITION_MMAP_DATA,
                                       &voice_data_ptr, &s_mmap_handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "voice_data mmap 失败: %s", esp_err_to_name(err));
        return false;
    }

    /* 3. 初始化语音集 */
    s_voice = esp_tts_voice_set_init(&esp_tts_voice_template, (void *)voice_data_ptr);
    if (!s_voice) {
        ESP_LOGE(TAG, "语音集初始化失败!");
        return false;
    }

    /* 4. 创建 TTS 实例 */
    s_tts_handle = esp_tts_create(s_voice);
    if (!s_tts_handle) {
        ESP_LOGE(TAG, "TTS 实例创建失败!");
        esp_tts_voice_set_free(s_voice);
        s_voice = NULL;
        return false;
    }

    ESP_LOGI(TAG, "=== TTS 初始化完成 ===");
    return true;
}

bool med_voice_speak(const char *text, int speed)
{
    if (!text || text[0] == '\0') return false;

    /* 无 TTS 实例时, 只输出日志 */
    if (!s_tts_handle) {
        ESP_LOGI(TAG, "[静默] TTS: %s", text);
        vTaskDelay(pdMS_TO_TICKS(500));  /* 模拟播报时间 */
        return true;
    }

    ESP_LOGI(TAG, "TTS 播报 (speed=%d): %s", speed, text);

    s_speaking = true;
    s_stop_req = false;

    /* 互锁: 暂停 ASR, 获取 I2S */
    med_asr_pause();
    if (xAudioI2SMutex) {
        xSemaphoreTake(xAudioI2SMutex, portMAX_DELAY);
    }

    /* 解析中文文本 */
    if (esp_tts_parse_chinese(s_tts_handle, text)) {
        int len[1] = {0};

        do {
            /* 流式获取 PCM 数据 */
            short *pcm = esp_tts_stream_play(s_tts_handle, len, (unsigned int)speed);

            if (len[0] > 0 && pcm && !s_stop_req) {
                /* 输出到 I2S (通过 AudioCodec) */
                med_voice_output_pcm(pcm, len[0]);
            }
        } while (len[0] > 0 && !s_stop_req);

        /* 重置流状态 */
        esp_tts_stream_reset(s_tts_handle);
    } else {
        ESP_LOGW(TAG, "TTS 解析失败: %s", text);
    }

    /* 释放互锁 */
    if (xAudioI2SMutex) {
        xSemaphoreGive(xAudioI2SMutex);
    }
    med_asr_resume();

    s_speaking = false;
    s_stop_req = false;

    return true;
}

void med_voice_stop(void)
{
    if (s_speaking) {
        ESP_LOGW(TAG, "TTS 强制停止");
        s_stop_req = true;
    }
}

bool med_voice_is_speaking(void)
{
    return s_speaking;
}

void med_voice_deinit(void)
{
    if (s_tts_handle) {
        esp_tts_destroy(s_tts_handle);
        s_tts_handle = NULL;
    }
    if (s_voice) {
        esp_tts_voice_set_free(s_voice);
        s_voice = NULL;
    }
    if (s_mmap_handle) {
        spi_flash_munmap(s_mmap_handle);
        s_mmap_handle = 0;
    }
}
