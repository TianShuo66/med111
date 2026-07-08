#include "esp32_protocol.h"
#include "string.h"
#include "stdio.h"

/* 接收缓冲区 */
static esp32_rx_buffer_t rx_buffer;

/* 消息回调函数 */
static esp32_msg_callback_t msg_callback = NULL;

/* 统计信息 */
static uint32_t rx_frame_count = 0;
static uint32_t rx_error_count = 0;
static uint32_t tx_frame_count = 0;

/**
 * @brief  计算校验和（异或校验）
 * @param  cmd: 命令字节
 * @param  data: 数据指针
 * @param  len: 数据长度
 * @return 校验和
 */
static uint8_t calculate_xor(uint8_t cmd, const uint8_t *data, uint8_t len)
{
    uint8_t xor_val = cmd;
    for(uint8_t i = 0; i < len; i++)
    {
        xor_val ^= data[i];
    }
    return xor_val;
}

/**
 * @brief  初始化ESP32协议模块
 */
void esp32_protocol_init(void)
{
    memset(&rx_buffer, 0, sizeof(rx_buffer));
    rx_buffer.state = ESP32_RX_STATE_IDLE;
    msg_callback = NULL;
    rx_frame_count = 0;
    rx_error_count = 0;
    tx_frame_count = 0;

    printf("[esp32_protocol] Initialized (Med-Vortex protocol)\r\n");
}

/**
 * @brief  注册消息接收回调函数
 * @param  callback: 回调函数指针
 */
void esp32_protocol_register_callback(esp32_msg_callback_t callback)
{
    msg_callback = callback;
}

/**
 * @brief  重置接收状态机
 */
static void reset_rx_state(void)
{
    rx_buffer.state = ESP32_RX_STATE_IDLE;
    rx_buffer.data_len = 0;
}

/**
 * @brief  处理接收到的完整帧
 */
static void process_received_frame(void)
{
    /* 验证校验和 */
    uint8_t calc_xor = calculate_xor(rx_buffer.cmd, rx_buffer.data, rx_buffer.data_len);

    if(calc_xor != rx_buffer.xor_check)
    {
        rx_error_count++;
        printf("[esp32_protocol] XOR error: calc=0x%02X, recv=0x%02X\r\n",
               calc_xor, rx_buffer.xor_check);
        return;
    }

    /* 校验通过，调用回调函数 */
    rx_frame_count++;

    if(msg_callback != NULL)
    {
        msg_callback(rx_buffer.cmd, rx_buffer.data, rx_buffer.data_len);
    }
}

/**
 * @brief  处理接收到的单个字节（在串口中断中调用）
 * @param  byte: 接收到的字节
 */
void esp32_protocol_receive_byte(uint8_t byte)
{
    switch(rx_buffer.state)
    {
        case ESP32_RX_STATE_IDLE:
            if(byte == ESP32_FRAME_HEADER_0)
            {
                rx_buffer.state = ESP32_RX_STATE_HEADER_0;
            }
            break;

        case ESP32_RX_STATE_HEADER_0:
            if(byte == ESP32_FRAME_HEADER_1)
            {
                rx_buffer.state = ESP32_RX_STATE_HEADER_1;
                rx_buffer.data_len = 0;
            }
            else
            {
                reset_rx_state();
            }
            break;

        case ESP32_RX_STATE_HEADER_1:
            rx_buffer.cmd = byte;
            rx_buffer.state = ESP32_RX_STATE_CMD;
            break;

        case ESP32_RX_STATE_CMD:
            /* 接收数据，直到遇到帧尾 0xBB */
            if(byte == ESP32_FRAME_TAIL)
            {
                /* 帧尾到达，前一个字节是XOR校验 */
                if(rx_buffer.data_len > 0)
                {
                    rx_buffer.data_len--;  /* 最后一个字节是XOR */
                    rx_buffer.xor_check = rx_buffer.data[rx_buffer.data_len];
                }
                else
                {
                    rx_buffer.xor_check = 0;
                }
                process_received_frame();
                reset_rx_state();
            }
            else
            {
                /* 继续接收数据 */
                if(rx_buffer.data_len < ESP32_FRAME_MAX_PAYLOAD)
                {
                    rx_buffer.data[rx_buffer.data_len++] = byte;
                }
                else
                {
                    /* 溢出，丢弃当前帧 */
                    rx_error_count++;
                    printf("[esp32_protocol] Frame overflow, discarding\r\n");
                    reset_rx_state();
                }
            }
            break;

        default:
            reset_rx_state();
            break;
    }
}

/**
 * @brief  发送协议帧
 * @param  cmd: 命令字节
 * @param  data: 数据指针
 * @param  len: 数据长度
 * @return 0: 成功, -1: 失败
 */
int esp32_protocol_send_frame(uint8_t cmd, const uint8_t *data, uint8_t len)
{
    /* 检查参数 */
    if(len > ESP32_FRAME_MAX_PAYLOAD)
    {
        printf("[esp32_protocol] Data too long: %d\r\n", len);
        return -1;
    }

    /* 发送帧头 */
    USART_SendData(USART3, ESP32_FRAME_HEADER_0);
    while(USART_GetFlagStatus(USART3, USART_FLAG_TXE) == RESET);

    USART_SendData(USART3, ESP32_FRAME_HEADER_1);
    while(USART_GetFlagStatus(USART3, USART_FLAG_TXE) == RESET);

    /* 发送命令 */
    USART_SendData(USART3, cmd);
    while(USART_GetFlagStatus(USART3, USART_FLAG_TXE) == RESET);

    /* 发送数据 */
    for(uint8_t i = 0; i < len; i++)
    {
        USART_SendData(USART3, data[i]);
        while(USART_GetFlagStatus(USART3, USART_FLAG_TXE) == RESET);
    }

    /* 计算并发送XOR校验 */
    uint8_t xor_val = calculate_xor(cmd, data, len);
    USART_SendData(USART3, xor_val);
    while(USART_GetFlagStatus(USART3, USART_FLAG_TXE) == RESET);

    /* 发送帧尾 */
    USART_SendData(USART3, ESP32_FRAME_TAIL);
    while(USART_GetFlagStatus(USART3, USART_FLAG_TXE) == RESET);

    tx_frame_count++;
    return 0;
}

/**
 * @brief  发送简单命令（无数据或单字节数据）
 * @param  cmd: 命令字节
 * @param  data: 单字节数据
 * @return 0: 成功, -1: 失败
 */
int esp32_protocol_send_cmd(uint8_t cmd, uint8_t data)
{
    return esp32_protocol_send_frame(cmd, &data, 1);
}

/**
 * @brief  发送重量回传
 * @param  weight_g: 重量（克）
 * @return 0: 成功, -1: 失败
 */
int esp32_protocol_send_weight(uint16_t weight_g)
{
    uint8_t data[2];
    data[0] = (weight_g >> 8) & 0xFF;  /* 高字节 */
    data[1] = weight_g & 0xFF;         /* 低字节 */

    return esp32_protocol_send_frame(ESP32_CMD_WEIGHT_REPLY, data, 2);
}

/**
 * @brief  发送环境数据回传
 * @param  temperature: 温度（℃）
 * @param  humidity: 湿度（%）
 * @return 0: 成功, -1: 失败
 */
int esp32_protocol_send_env(float temperature, float humidity)
{
    uint8_t data[4];

    /* 温度 x10，大端序 */
    int16_t temp_x10 = (int16_t)(temperature * 10);
    data[0] = (temp_x10 >> 8) & 0xFF;
    data[1] = temp_x10 & 0xFF;

    /* 湿度 x10，大端序 */
    int16_t humi_x10 = (int16_t)(humidity * 10);
    data[2] = (humi_x10 >> 8) & 0xFF;
    data[3] = humi_x10 & 0xFF;

    return esp32_protocol_send_frame(ESP32_CMD_ENV_REPLY, data, 4);
}

/**
 * @brief  发送余量回传
 * @param  remain: 余量
 * @return 0: 成功, -1: 失败
 */
int esp32_protocol_send_remain(uint16_t remain)
{
    uint8_t data[2];
    data[0] = (remain >> 8) & 0xFF;  /* 高字节 */
    data[1] = remain & 0xFF;         /* 低字节 */

    return esp32_protocol_send_frame(ESP32_CMD_REMAIN_REPLY, data, 2);
}

/**
 * @brief  发送鉴权结果
 * @param  user_id: 用户ID
 * @param  auth_result: 鉴权结果（1=通过，0=失败）
 * @return 0: 成功, -1: 失败
 */
int esp32_protocol_send_auth_result(uint16_t user_id, uint8_t auth_result)
{
    uint8_t data[3];
    data[0] = (user_id >> 8) & 0xFF;  /* 用户ID高字节 */
    data[1] = user_id & 0xFF;         /* 用户ID低字节 */
    data[2] = auth_result;            /* 鉴权结果 */

    return esp32_protocol_send_frame(ESP32_CMD_AUTH_RESULT, data, 3);
}

/**
 * @brief  发送RFID异常告警
 * @return 0: 成功, -1: 失败
 */
int esp32_protocol_send_rfid_anomaly(void)
{
    uint8_t data = 0x01;
    return esp32_protocol_send_frame(ESP32_CMD_RFID_ANOMALY, &data, 1);
}

/**
 * @brief  发送余量预警
 * @return 0: 成功, -1: 失败
 */
int esp32_protocol_send_low_stock_warn(void)
{
    return esp32_protocol_send_frame(ESP32_CMD_LOW_STOCK_WARN, NULL, 0);
}

/**
 * @brief  获取协议统计信息
 * @param  rx_frames: 接收帧计数
 * @param  rx_errors: 接收错误计数
 * @param  tx_frames: 发送帧计数
 */
void esp32_protocol_get_stats(uint32_t *rx_frames, uint32_t *rx_errors, uint32_t *tx_frames)
{
    if(rx_frames) *rx_frames = rx_frame_count;
    if(rx_errors) *rx_errors = rx_error_count;
    if(tx_frames) *tx_frames = tx_frame_count;
}
