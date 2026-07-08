#ifndef __ESP32_PROTOCOL_H
#define __ESP32_PROTOCOL_H

#include "debug.h"

/* ============================================================================
 * Med-Vortex 串口协议帧格式定义
 * ============================================================================
 *
 * 帧格式: 55 AA [CMD] [DATA...] [XOR] BB
 *   - 帧头: 0x55 0xAA (2字节)
 *   - CMD:  命令字节 (1字节)
 *   - DATA: 可变长度数据 (0-64字节)
 *   - XOR:  CMD^DATA[0]^...^DATA[n] 异或校验 (1字节)
 *   - 帧尾: 0xBB (1字节)
 *
 * 总长度 = 2(帧头) + 1(CMD) + N(数据) + 1(XOR) + 1(帧尾) = 5 + N
 */

/* 协议帧头/帧尾定义 */
#define ESP32_FRAME_HEADER_0    0x55
#define ESP32_FRAME_HEADER_1    0xAA
#define ESP32_FRAME_TAIL        0xBB

/* 协议帧最大长度 */
#define ESP32_FRAME_MAX_PAYLOAD 64
#define ESP32_FRAME_MAX_SIZE    (ESP32_FRAME_MAX_PAYLOAD + 5)

/* 命令定义（CH32V307 → ESP32S3）*/
typedef enum {
    /* 柜门控制命令 (ESP32 → CH32) */
    ESP32_CMD_OPEN_CABINET      = 0x01,  // 打开柜门，data=柜号(0x01/0x02/0x03)
    ESP32_CMD_QUERY_WEIGHT      = 0x02,  // 查询重量
    ESP32_CMD_QUERY_REMAIN      = 0x03,  // 查询耗材余量
    ESP32_CMD_QUERY_ENV         = 0x04,  // 查询环境数据(温湿度)
    ESP32_CMD_LOCK_ALL          = 0x0F,  // 全柜锁定，data=0xFF

    /* 预警命令 (CH32 → ESP32) */
    ESP32_CMD_LOW_STOCK_WARN    = 0x51,  // 余量预警

    /* 鉴权回传 (CH32 → ESP32) */
    ESP32_CMD_AUTH_RESULT       = 0x62,  // 鉴权结果，data=[user_id_h][user_id_l][auth_result]
    ESP32_CMD_RFID_ANOMALY      = 0x65,  // RFID异常，data=0x01
    ESP32_CMD_CHECKOUT_LIST     = 0x66,  // 结算清单，data=[count][id1_h][id1_l]...

    /* 数据回传 (CH32 → ESP32) */
    ESP32_CMD_WEIGHT_REPLY      = 0xB1,  // 重量回传，data=[weight_h][weight_l] (克，大端)
    ESP32_CMD_ENV_REPLY         = 0xB2,  // 环境回传，data=[temp_h][temp_l][humi_h][humi_l] (x10，大端)
    ESP32_CMD_REMAIN_REPLY      = 0xB4,  // 余量回传，data=[remain_h][remain_l] (大端)
} esp32_cmd_t;

/* 协议帧结构 */
typedef struct {
    uint8_t header[2];      // 帧头 0x55 0xAA
    uint8_t cmd;            // 命令字节
    uint8_t data[ESP32_FRAME_MAX_PAYLOAD];  // 数据
    uint8_t xor_check;      // 异或校验
    uint8_t tail;           // 帧尾 0xBB
} __attribute__((packed)) esp32_frame_t;

/* 接收状态机 */
typedef enum {
    ESP32_RX_STATE_IDLE,
    ESP32_RX_STATE_HEADER_0,
    ESP32_RX_STATE_HEADER_1,
    ESP32_RX_STATE_CMD,
    ESP32_RX_STATE_DATA,
    ESP32_RX_STATE_XOR,
} esp32_rx_state_t;

/* 接收缓冲区 */
typedef struct {
    esp32_rx_state_t state;
    uint8_t cmd;
    uint8_t data_len;
    uint8_t data[ESP32_FRAME_MAX_PAYLOAD];
    uint8_t xor_check;
} esp32_rx_buffer_t;

/* 消息回调函数类型 */
typedef void (*esp32_msg_callback_t)(uint8_t cmd, const uint8_t *data, uint8_t len);

/* ============================================================================
 * 函数声明
 * ============================================================================ */

/**
 * @brief  初始化ESP32协议模块
 */
void esp32_protocol_init(void);

/**
 * @brief  注册消息接收回调函数
 * @param  callback: 回调函数指针
 */
void esp32_protocol_register_callback(esp32_msg_callback_t callback);

/**
 * @brief  处理接收到的单个字节（在串口中断中调用）
 * @param  byte: 接收到的字节
 */
void esp32_protocol_receive_byte(uint8_t byte);

/**
 * @brief  发送协议帧
 * @param  cmd: 命令字节
 * @param  data: 数据指针
 * @param  len: 数据长度
 * @return 0: 成功, -1: 失败
 */
int esp32_protocol_send_frame(uint8_t cmd, const uint8_t *data, uint8_t len);

/**
 * @brief  发送简单命令（无数据或单字节数据）
 * @param  cmd: 命令字节
 * @param  data: 单字节数据
 * @return 0: 成功, -1: 失败
 */
int esp32_protocol_send_cmd(uint8_t cmd, uint8_t data);

/**
 * @brief  发送重量回传
 * @param  weight_g: 重量（克）
 * @return 0: 成功, -1: 失败
 */
int esp32_protocol_send_weight(uint16_t weight_g);

/**
 * @brief  发送环境数据回传
 * @param  temperature: 温度（℃）
 * @param  humidity: 湿度（%）
 * @return 0: 成功, -1: 失败
 */
int esp32_protocol_send_env(float temperature, float humidity);

/**
 * @brief  发送余量回传
 * @param  remain: 余量
 * @return 0: 成功, -1: 失败
 */
int esp32_protocol_send_remain(uint16_t remain);

/**
 * @brief  发送鉴权结果
 * @param  user_id: 用户ID
 * @param  auth_result: 鉴权结果（1=通过，0=失败）
 * @return 0: 成功, -1: 失败
 */
int esp32_protocol_send_auth_result(uint16_t user_id, uint8_t auth_result);

/**
 * @brief  发送RFID异常告警
 * @return 0: 成功, -1: 失败
 */
int esp32_protocol_send_rfid_anomaly(void);

/**
 * @brief  发送余量预警
 * @return 0: 成功, -1: 失败
 */
int esp32_protocol_send_low_stock_warn(void);

/**
 * @brief  获取协议统计信息
 * @param  rx_frames: 接收帧计数
 * @param  rx_errors: 接收错误计数
 * @param  tx_frames: 发送帧计数
 */
void esp32_protocol_get_stats(uint32_t *rx_frames, uint32_t *rx_errors, uint32_t *tx_frames);

#endif /* __ESP32_PROTOCOL_H */
