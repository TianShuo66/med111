#ifndef _MED_VORTEX_TTS_H_
#define _MED_VORTEX_TTS_H_

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/*============================================================================
 * 医疗级 TTS 数字→中文转换引擎
 *
 * 转换规则:
 *   105   → "一百零五"
 *   150   → "一百五十"
 *   25.6  → "二十五点六"
 *   1500  → "一千五百"
 *   10000 → "一万"
 *
 * 医疗0敏感: 支持 "零/洞" 模式切换
 * 内存安全:  返回指针指向 PSRAM 静态 Buffer，无碎片
 *============================================================================*/

#define MED_TTS_BUF_SIZE  256   /* 静态输出缓冲区字节数 */

/**
 * @brief 将浮点数值转换为中文读数字符串
 *
 * @param val       数值 (支持 0~999999 范围)
 * @param is_float  true=保留1位小数(如 25.6→二十五点六);
 *                  false=按整数读
 * @return char*    指向 PSRAM 静态 Buffer 的 UTF-8 字符串，线程安全需外部加锁
 */
char* med_vortex_num_to_cn(float val, bool is_float);

/**
 * @brief 设置 "零" 的读法
 * @param use_dong  true="洞"(军事/医疗读法), false="零"(默认)
 */
void med_tts_set_zero_mode(bool use_dong);

/**
 * @brief 初始化 TTS 缓冲区(在 PSRAM 中分配)
 */
void med_tts_init(void);

#ifdef __cplusplus
}
#endif

#endif /* _MED_VORTEX_TTS_H_ */
