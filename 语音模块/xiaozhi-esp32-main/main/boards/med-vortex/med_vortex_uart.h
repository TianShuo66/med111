#ifndef _MED_VORTEX_UART_H_
#define _MED_VORTEX_UART_H_

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/*============================================================================
 * Med-Vortex UART 异步解析器
 *
 * 帧格式:  55 AA [CMD] [DATA...] [XOR] BB
 *   - 帧头: 0x55 0xAA
 *   - CMD:  命令字节
 *   - DATA: 可变长度数据
 *   - XOR:  CMD^DATA[0]^...^DATA[n] 异或校验
 *   - 帧尾: 0xBB
 *
 * UART DMA 模式, 1024字节接收缓冲
 *============================================================================*/

/* 帧解析状态 */
typedef enum {
    UART_STATE_WAIT_HEAD1 = 0,  /* 等待 0x55 */
    UART_STATE_WAIT_HEAD2,      /* 等待 0xAA */
    UART_STATE_RECV_DATA,       /* 接收数据到 0xBB */
} med_uart_state_t;

/* 解析后的帧 */
#define MED_UART_MAX_PAYLOAD  64

typedef struct {
    uint8_t  cmd;                           /* 命令字节 */
    uint8_t  data[MED_UART_MAX_PAYLOAD];    /* 数据载荷 */
    uint8_t  data_len;                      /* 数据长度(不含cmd和xor) */
    bool     valid;                         /* XOR 校验是否通过 */
} med_uart_frame_t;

/* 帧接收回调: 当完整帧解析成功后调用 */
typedef void (*med_uart_frame_cb_t)(const med_uart_frame_t *frame, void *user_data);

/**
 * @brief 初始化 UART 驱动 (DMA 模式)
 *        绑定到 Core 0 高优先级任务
 */
void med_uart_init(void);

/**
 * @brief 注册帧接收回调
 */
void med_uart_set_callback(med_uart_frame_cb_t cb, void *user_data);

/**
 * @brief 发送原始帧 (自动添加帧头/帧尾/XOR校验)
 *
 * @param cmd   命令字节
 * @param data  数据载荷 (可为 NULL)
 * @param len   数据长度
 * @return int  实际发送字节数, <0 表示错误
 */
int med_uart_send_frame(uint8_t cmd, const uint8_t *data, uint8_t len);

/**
 * @brief 发送固定5字节指令 (55 AA cmd data BB, XOR=cmd^data)
 */
int med_uart_send_cmd(uint8_t cmd, uint8_t data);

/**
 * @brief 获取心跳计数 (连续无心跳超过阈值认为下位机离线)
 */
uint32_t med_uart_get_heartbeat_age_ms(void);

/**
 * @brief 检查下位机是否在线
 */
bool med_uart_is_online(void);

#ifdef __cplusplus
}
#endif

#endif /* _MED_VORTEX_UART_H_ */
