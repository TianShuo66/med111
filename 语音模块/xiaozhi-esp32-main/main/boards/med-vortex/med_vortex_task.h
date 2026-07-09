#ifndef _MED_VORTEX_TASK_H_
#define _MED_VORTEX_TASK_H_

#include <stdint.h>
#include <stdbool.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#ifdef __cplusplus
extern "C" {
#endif

/*============================================================================
 * Med-Vortex 主任务管理
 *
 * 三级音频抢占:
 *   P0 (紧急) > P1 (业务) > P2 (普通)
 *   P0 触发立即执行 TTS 停止当前播报
 *
 * I2S 互锁: 二进制信号量 xAudioI2SMutex
 *   TTS 播报期间挂起识别任务音频获取环节
 *
 * 任务绑定:
 *   Core 0: UART DMA解析(高), OLED刷新(低), 系统维护
 *   Core 1: ASR离线识别, AFE处理, TTS计算
 *============================================================================*/

/* 音频优先级 */
typedef enum {
    MED_AUDIO_PRIO_P2 = 0,     /* 普通播报 */
    MED_AUDIO_PRIO_P1,         /* 业务强制插播 */
    MED_AUDIO_PRIO_P0,         /* 紧急告警 (最高) */
} med_audio_prio_t;

/* 系统运行状态 */
typedef enum {
    MED_STATE_IDLE = 0,         /* 待机，等待语音唤醒或RFID刷卡 */
    MED_STATE_LISTENING,        /* ASR 识别中 */
    MED_STATE_WAIT_AUTH,        /* 等待鉴权刷卡 (10s超时) */
    MED_STATE_WAIT_AUTH_65,     /* 等待鉴权+0x65监控 (仅3号柜) */
    MED_STATE_WAIT_QUERY,       /* 已鉴权，等待用户询问耗材位置 */
    MED_STATE_WAIT_REPLY,       /* 等待串口回传 */
    MED_STATE_SPEAKING,         /* TTS 播报中 */
    MED_STATE_ALARM,            /* P0 告警状态 */
} med_system_state_t;

/* 全局变量: 当前操作的柜号 */
extern volatile uint8_t current_op_cabinet;

/* 当前已鉴权用户（刷卡成功后填入，会话结束清零） */
extern volatile uint16_t g_session_user_id;
extern char              g_session_user_name[32];

/* I2S 互锁信号量 */
extern SemaphoreHandle_t xAudioI2SMutex;

/**
 * @brief 初始化 Med-Vortex 主任务系统
 *        - 初始化所有子模块 (UART, OLED, TTS, 字典)
 *        - 创建 med_vortex_task 任务 (Core 1)
 *        - 创建 ASR 识别任务 (Core 1)
 *        - 输出 heap 诊断日志
 */
void med_vortex_init(void);

/**
 * @brief 请求 TTS 播报 (线程安全, 支持优先级抢占)
 *
 * @param text  UTF-8 文本
 * @param prio  优先级
 */
void med_vortex_speak(const char *text, med_audio_prio_t prio);

/**
 * @brief 获取当前系统状态
 */
med_system_state_t med_vortex_get_state(void);

/**
 * @brief 设置当前系统状态
 */
void med_vortex_set_state(med_system_state_t state);

/**
 * @brief 重置到待机状态
 */
void med_vortex_reset_to_idle(void);

/**
 * @brief 打印堆内存诊断信息
 */
void med_vortex_print_heap_info(void);

#ifdef __cplusplus
}
#endif

#endif /* _MED_VORTEX_TASK_H_ */
