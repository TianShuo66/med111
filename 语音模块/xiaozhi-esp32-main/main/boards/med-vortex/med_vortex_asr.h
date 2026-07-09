#ifndef _MED_VORTEX_ASR_H_
#define _MED_VORTEX_ASR_H_

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/*============================================================================
 * Med-Vortex 离线 ASR 模块 (唤醒词 + 命令词 两阶段识别)
 *
 * 流程:
 *   待机 → WakeNet 检测 "你好小智" → 唤醒回调 → TTS "我在"
 *        → MultiNet 命令识别 (6秒窗口) → 命令回调 → 回到待机
 *
 * 使用 ESP-SR:
 *   - AFE 单麦降噪前端 + WakeNet9 唤醒词
 *   - MultiNet6 中文命令词识别
 *============================================================================*/

/* 操作命令 ID */
#define MED_CMD_QUERY_WEIGHT      0
#define MED_CMD_QUERY_STOCK       1
#define MED_CMD_QUERY_ENV         2
#define MED_CMD_REBOOT            3
#define MED_CMD_HELP              4

/* 耗材位置查询命令词 (范围: 10-99，刷卡后才生效) */
#define MED_CMD_QUERY_ITEM_BASE        10
/* 一号柜 */
#define MED_CMD_QUERY_JIUJING          10   /* 酒精       1-1 */
#define MED_CMD_QUERY_KAISAILU         11   /* 开塞露     1-2 */
#define MED_CMD_QUERY_YIJUNFEN         12   /* 皮肤抑菌粉 1-3 */
/* 二号柜 */
#define MED_CMD_QUERY_DIANFU           13   /* 碘伏       2-1 */
#define MED_CMD_QUERY_SHUANGYANGSHUI   14   /* 双氧水     2-2 */
/* 三号柜 */
#define MED_CMD_QUERY_SHENGLIYENSHUI   15   /* 生理盐水   3-1 */
#define MED_CMD_QUERY_MIANQIAN         16   /* 棉签       3-2 */
#define MED_CMD_QUERY_SHOUTAO          17   /* 一次性手套 3-3 */

#define MED_CMD_COUNT  18

/* ASR 命令结果回调 */
typedef void (*med_asr_result_cb_t)(int cmd_id, float confidence);

/* 唤醒词检测回调 */
typedef void (*med_asr_wakeup_cb_t)(void);

/* 未识别命令回调 (用于 FAQ 问答) */
typedef void (*med_asr_unknown_cb_t)(const char *raw_text);

/**
 * @brief 初始化离线 ASR (唤醒词 + 命令词)
 */
void med_asr_init(void);

/**
 * @brief 注册命令识别结果回调
 */
void med_asr_set_callback(med_asr_result_cb_t cb);

/**
 * @brief 注册唤醒词检测回调
 */
void med_asr_set_wakeup_callback(med_asr_wakeup_cb_t cb);

/**
 * @brief 注册未识别命令回调 (触发 FAQ 查询)
 */
void med_asr_set_unknown_callback(med_asr_unknown_cb_t cb);

/**
 * @brief 暂停 ASR (TTS 播报时调用)
 */
void med_asr_pause(void);

/**
 * @brief 恢复 ASR
 */
void med_asr_resume(void);

/**
 * @brief ASR 是否正在运行
 */
bool med_asr_is_running(void);

/**
 * @brief 跳过唤醒词，直接进入命令词识别阶段（刷卡鉴权成功后调用）
 *
 * 调用后 ASR 立即进入 6 秒命令词识别窗口，用户无需先说唤醒词。
 * 若 ASR 当前处于暂停状态，stage 仍会被设置，恢复后立即生效。
 */
void med_asr_enter_command_stage(void);

#ifdef __cplusplus
}
#endif

#endif /* _MED_VORTEX_ASR_H_ */
