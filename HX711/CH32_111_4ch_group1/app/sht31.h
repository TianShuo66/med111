
#ifndef __SHT31_H
#define __SHT31_H

#include "ch32v30x.h"

// SHT31 I2C地址
#define SHT31_I2C_ADDR            0x44  // ADDR接地=0x44 接VCC=0x45

// 命令
#define SHT31_CMD_MEASURE_HIGH    0x2C06
#define SHT31_CMD_SOFT_RESET      0x30A2
#define SHT31_CMD_HEATER_ON     0x306D  /* 加热器开启 */
#define SHT31_CMD_HEATER_OFF    0x3066  /* 加热器关闭 */
#define SHT31_CMD_STATUS        0xF32D  /* 读取状态 */
void SHT31_Init(void);
void SHT31_SoftReset(void);
uint8_t SHT31_ReadData(float *temp, float *humi);
void SHT31_ScanI2C(void);

#endif
