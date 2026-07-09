#ifndef _BOARD_CONFIG_H_
#define _BOARD_CONFIG_H_

#include <driver/gpio.h>

/*============================================================================
 * Med-Vortex  |  ESP32-S3-N32R16V
 * 16MB Octal PSRAM / 32MB Flash
 * 纯离线医疗SPD语音智能柜控制器
 *
 * 音频硬件:
 *   麦克风: INMP441 / ICS43434  (I2S 数字麦)
 *   功放:   MAX98357A           (I2S 数字功放)
 *   模式:   Simplex (麦克风和喇叭各用独立 I2S 通道)
 *============================================================================*/

/* ---- 音频采样率 ---- */
#define AUDIO_INPUT_SAMPLE_RATE   16000
#define AUDIO_OUTPUT_SAMPLE_RATE  16000

/* ---- Simplex 模式标志 ---- */
#define AUDIO_I2S_METHOD_SIMPLEX

/* ---- INMP441 麦克风 (I2S 输入) ---- */
/*   INMP441 引脚:  WS → MIC_WS,  SCK → MIC_SCK,  SD → MIC_DIN
 *   L/R 接 GND = 左声道
 */
#define AUDIO_I2S_MIC_GPIO_WS    GPIO_NUM_4
#define AUDIO_I2S_MIC_GPIO_SCK   GPIO_NUM_5
#define AUDIO_I2S_MIC_GPIO_DIN   GPIO_NUM_6

/* ---- MAX98357A 功放 (I2S 输出) ---- */
/*   MAX98357A 引脚:  DIN → SPK_DOUT,  BCLK → SPK_BCLK,  LRC → SPK_LRCK
 *   SD 短接 Vin 使能;  GAIN 短接 GND 选增益
 */
#define AUDIO_I2S_SPK_GPIO_DOUT  GPIO_NUM_7
#define AUDIO_I2S_SPK_GPIO_BCLK  GPIO_NUM_15
#define AUDIO_I2S_SPK_GPIO_LRCK  GPIO_NUM_16

/* ---- OLED 128x32 SSD1306 (I2C) ---- */
#define DISPLAY_SDA_PIN     GPIO_NUM_41
#define DISPLAY_SCL_PIN     GPIO_NUM_42
#define DISPLAY_WIDTH       128
#define DISPLAY_HEIGHT      32
#define DISPLAY_MIRROR_X    true
#define DISPLAY_MIRROR_Y    true

/* ---- BOOT 按键 ---- */
#define BOOT_BUTTON_GPIO    GPIO_NUM_0

/* ---- UART 与 CH32 下位机通信 ---- */
/* 注意: GPIO43/44 是 ESP32-S3 默认控制台串口, 禁止占用!  */
#define MED_UART_PORT_NUM   UART_NUM_1
#define MED_UART_TX_PIN     GPIO_NUM_17
#define MED_UART_RX_PIN     GPIO_NUM_18
#define MED_UART_BAUD_RATE  115200
#define MED_UART_BUF_SIZE   1024

/* ---- RFID 读卡器 XH3650-A1 (UART2, 115200) ---- */
/*   接线: XH3650-A1 TX → GPIO20,  XH3650-A1 RX → GPIO19（可不接）
 *   波特率: 115200, 帧长12字节
 *   帧格式: 04 0C 02 30 status ?? ?? id[4] checksum
 */
#define RFID_UART_PORT_NUM  UART_NUM_2
#define RFID_UART_TX_PIN    GPIO_NUM_19
#define RFID_UART_RX_PIN    GPIO_NUM_20
#define RFID_UART_BAUD_RATE 115200
#define RFID_UART_BUF_SIZE  256

/* ---- LED 指示灯 (WS2812) ---- */
#define BUILTIN_LED_GPIO    GPIO_NUM_48

#endif /* _BOARD_CONFIG_H_ */
