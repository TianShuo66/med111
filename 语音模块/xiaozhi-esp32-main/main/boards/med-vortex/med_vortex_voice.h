#ifndef _MED_VORTEX_VOICE_H_
#define _MED_VORTEX_VOICE_H_

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/*============================================================================
 * Med-Vortex TTS 语音合成模块
 *
 * 使用 ESP-TTS 中文语音合成:
 *   - 从 Flash voice_data 分区加载语音库
 *   - 流式合成, 低延迟
 *   - 支持语速控制: 告警1(快), 普通2(正常)
 *   - 与 I2S 互锁: 播报期间暂停 ASR
 *============================================================================*/

/* 语速定义 */
#define MED_TTS_SPEED_FAST    1    /* 告警播报 */
#define MED_TTS_SPEED_NORMAL  2    /* 普通播报 */
#define MED_TTS_SPEED_SLOW    3    /* 慢速 */

/**
 * @brief 初始化 TTS 语音合成
 *        从 voice_data 分区加载语音库
 * @return true=成功, false=失败
 */
bool med_voice_init(void);

/**
 * @brief 合成并播放中文文本 (阻塞, 直到播完)
 *
 * @param text   UTF-8 中文文本
 * @param speed  语速 (MED_TTS_SPEED_*)
 * @return true=播放成功, false=失败
 */
bool med_voice_speak(const char *text, int speed);

/**
 * @brief 停止当前播放 (用于 P0 抢占)
 */
void med_voice_stop(void);

/**
 * @brief TTS 是否正在播放
 */
bool med_voice_is_speaking(void);

/**
 * @brief 释放 TTS 资源
 */
void med_voice_deinit(void);

#ifdef __cplusplus
}
#endif

#endif /* _MED_VORTEX_VOICE_H_ */
