#ifndef __HX711_H
#define __HX711_H

#include "ch32v30x.h"

/* 测试模式开关：1=使用模拟数据，0=使用真实硬件 */
#define HX711_SIMULATION_MODE   0

/* HX711校准参数（单路兼容用） */
#define HX711_OFFSET            1918
#define HX711_SCALE             2.56f

/* 滑动平均滤波窗口大小 */
#define HX711_FILTER_SIZE       10

/* 通道数量 */
#define HX711_CH_NUM            4

/* ============================================================
 * 引脚定义
 * 4 路采集节点固定接线:
 * 通道  SCK   DOUT
 *   A   PA1   PA2
 *   B   PA3   PA4
 *   C   PA5   PA6
 *   D   PA7   PB0
 * ============================================================ */
#define HX711_A_SCK_GPIO        GPIOA
#define HX711_A_SCK_PIN         GPIO_Pin_1
#define HX711_B_SCK_GPIO        GPIOA
#define HX711_B_SCK_PIN         GPIO_Pin_3
#define HX711_C_SCK_GPIO        GPIOA
#define HX711_C_SCK_PIN         GPIO_Pin_5
#define HX711_D_SCK_GPIO        GPIOA
#define HX711_D_SCK_PIN         GPIO_Pin_7

#define HX711_A_DOUT_GPIO       GPIOA
#define HX711_A_DOUT_PIN        GPIO_Pin_2
#define HX711_B_DOUT_GPIO       GPIOA
#define HX711_B_DOUT_PIN        GPIO_Pin_4
#define HX711_C_DOUT_GPIO       GPIOA
#define HX711_C_DOUT_PIN        GPIO_Pin_6
#define HX711_D_DOUT_GPIO       GPIOB
#define HX711_D_DOUT_PIN        GPIO_Pin_0

/* SCK 操作宏 */
#define HX711_A_SCK_HIGH()      GPIO_SetBits(HX711_A_SCK_GPIO, HX711_A_SCK_PIN)
#define HX711_A_SCK_LOW()       GPIO_ResetBits(HX711_A_SCK_GPIO, HX711_A_SCK_PIN)
#define HX711_B_SCK_HIGH()      GPIO_SetBits(HX711_B_SCK_GPIO, HX711_B_SCK_PIN)
#define HX711_B_SCK_LOW()       GPIO_ResetBits(HX711_B_SCK_GPIO, HX711_B_SCK_PIN)
#define HX711_C_SCK_HIGH()      GPIO_SetBits(HX711_C_SCK_GPIO, HX711_C_SCK_PIN)
#define HX711_C_SCK_LOW()       GPIO_ResetBits(HX711_C_SCK_GPIO, HX711_C_SCK_PIN)
#define HX711_D_SCK_HIGH()      GPIO_SetBits(HX711_D_SCK_GPIO, HX711_D_SCK_PIN)
#define HX711_D_SCK_LOW()       GPIO_ResetBits(HX711_D_SCK_GPIO, HX711_D_SCK_PIN)

/* 各通道 DOUT 读取宏 */
#define HX711_A_DOUT_READ()     GPIO_ReadInputDataBit(HX711_A_DOUT_GPIO, HX711_A_DOUT_PIN)
#define HX711_B_DOUT_READ()     GPIO_ReadInputDataBit(HX711_B_DOUT_GPIO, HX711_B_DOUT_PIN)
#define HX711_C_DOUT_READ()     GPIO_ReadInputDataBit(HX711_C_DOUT_GPIO, HX711_C_DOUT_PIN)
#define HX711_D_DOUT_READ()     GPIO_ReadInputDataBit(HX711_D_DOUT_GPIO, HX711_D_DOUT_PIN)

/* 兼容旧代码 */
#define HX711_SCK_GPIO          HX711_A_SCK_GPIO
#define HX711_SCK_PIN           HX711_A_SCK_PIN
#define HX711_SCK_HIGH()        HX711_A_SCK_HIGH()
#define HX711_SCK_LOW()         HX711_A_SCK_LOW()
#define HX711_DOUT_READ()       HX711_A_DOUT_READ()

/* HX711状态机状态 */
typedef enum
{
    HX711_STATE_IDLE = 0,
    HX711_STATE_WAIT_READY,
    HX711_STATE_READING,
    HX711_STATE_DONE
} HX711_State_t;

/* 函数声明 */
void HX711_Init(void);
void HX711_StateMachine(void);
uint8_t HX711_IsDataReady(void);
uint32_t HX711_GetFilteredValue(void);
void HX711_ClearDataReadyFlag(void);
int32_t HX711_GetOffset(void);
float HX711_GetScale(void);
float HX711_GetWeight(void);
void HX711_Tare(void);
void HX711_Calibrate(float known_weight);

/* 双路读取（兼容旧接口） */
void HX711_ReadDual(uint32_t *raw_a, uint32_t *raw_b);

/* 兼容保留函数名，当前仅顺序读取 4 路独立 HX711
 * raw[0..3] 对应逻辑通道 A..D */
void HX711_Read8ch(uint32_t raw[HX711_CH_NUM]);

#endif /* __HX711_H */
