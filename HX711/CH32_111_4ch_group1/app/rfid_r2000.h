#ifndef __RFID_R2000_H
#define __RFID_R2000_H

#include "debug.h"
#include "stdbool.h"

/* RFID 读写器配置 */
#define RFID_UART_PORT      UART4
#define RFID_UART_BAUD      115200

/* RFID 数据包长度 */
#define RFID_PACKET_LEN     12
#define RFID_CARD_ID_LEN    4

/* RFID 状态 */
#define RFID_STATUS_OK      0x00
#define RFID_STATUS_ERR     0x01

/* RFID 数据包结构 */
typedef struct {
    uint8_t header[4];      // 帧头: 04 0C 02 30
    uint8_t status;         // 状态: 0x00=成功
    uint8_t reserved[2];    // 保留字节
    uint8_t card_id[4];     // 4字节卡号
    uint8_t checksum;       // 校验和
} __attribute__((packed)) rfid_packet_t;

/* RFID 卡号回调函数类型 */
typedef void (*rfid_card_callback_t)(const uint8_t *card_id);

/**
 * @brief  初始化 RFID 模块
 */
void RFID_Init(void);

/**
 * @brief  注册卡号读取回调函数
 * @param  callback: 回调函数指针
 */
void RFID_RegisterCallback(rfid_card_callback_t callback);

/**
 * @brief  处理接收到的单个字节（在串口中断中调用）
 * @param  byte: 接收到的字节
 */
void RFID_ReceiveByte(uint8_t byte);

/**
 * @brief  读取卡号（轮询方式）
 * @param  card_id: 输出卡号缓冲区（4字节）
 * @return true: 读取成功, false: 无卡或读取失败
 */
bool RFID_ReadCardId(uint8_t *card_id);

/**
 * @brief  检查是否有新卡号
 * @return true: 有新卡号, false: 无新卡号
 */
bool RFID_HasNewCard(void);

/**
 * @brief  获取最新的卡号
 * @param  card_id: 输出卡号缓冲区（4字节）
 * @return true: 获取成功, false: 无新卡号
 */
bool RFID_GetLastCardId(uint8_t *card_id);

/**
 * @brief  清除新卡标志
 */
void RFID_ClearNewCardFlag(void);

/**
 * @brief  获取统计信息
 * @param  total_cards: 总读卡次数
 * @param  error_count: 错误次数
 */
void RFID_GetStats(uint32_t *total_cards, uint32_t *error_count);

#endif /* __RFID_R2000_H */
