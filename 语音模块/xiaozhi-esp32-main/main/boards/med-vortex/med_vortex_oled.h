#ifndef _MED_VORTEX_OLED_H_
#define _MED_VORTEX_OLED_H_

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/*============================================================================
 * Med-Vortex OLED 128x32 自定义显示状态管理
 *
 * 显示模式:
 *   STANDBY   - Logo呼吸 + "Med-Vortex / 医智漩"
 *   LISTENING - 32阶FFT频谱 + "Listening..."
 *   AUTH      - 动态加载圈 + "ID: [姓名]鉴权中"
 *   ALARM     - 1Hz反色闪烁 + "!! ALARM !! / 权限非法"
 *   CHECKOUT  - 列表滚动 + "[品名]x[数量]"
 *   INFO      - 普通文本信息显示
 *
 * 注: 实际 LVGL 渲染依赖 OledDisplay 基类, 此模块提供业务层状态控制
 *============================================================================*/

typedef enum {
    MED_OLED_STANDBY = 0,
    MED_OLED_LISTENING,
    MED_OLED_AUTH,
    MED_OLED_ALARM,
    MED_OLED_CHECKOUT,
    MED_OLED_INFO,
} med_oled_mode_t;

/**
 * @brief 初始化 OLED 显示状态管理 (创建定时器任务)
 *        需要在 OLED 硬件初始化完成后调用
 */
void med_oled_init(void);

/**
 * @brief 切换显示模式
 */
void med_oled_set_mode(med_oled_mode_t mode);

/**
 * @brief 获取当前模式
 */
med_oled_mode_t med_oled_get_mode(void);

/**
 * @brief 设置显示文本 (INFO / AUTH 模式下使用)
 *        内部拷贝, 线程安全
 */
void med_oled_set_text(const char *line1, const char *line2);

/**
 * @brief 设置告警文本 (ALARM 模式, 自动1Hz反色闪烁)
 */
void med_oled_set_alarm(const char *text);

/**
 * @brief 清除告警, 回到待机
 */
void med_oled_clear_alarm(void);

/**
 * @brief 设置取货列表 (CHECKOUT 模式)
 * @param items   品名数组 (UTF-8)
 * @param counts  数量数组
 * @param n       条目数
 */
void med_oled_set_checkout_list(const char **items, const uint8_t *counts, uint8_t n);

/**
 * @brief 喂入音频功率值, 用于频谱显示 (LISTENING 模式)
 *        由音频任务周期调用
 */
void med_oled_feed_audio_power(float power_db);

#ifdef __cplusplus
}
#endif

#endif /* _MED_VORTEX_OLED_H_ */
