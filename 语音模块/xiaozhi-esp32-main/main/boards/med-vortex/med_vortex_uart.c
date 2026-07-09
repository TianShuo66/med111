#include "med_vortex_uart.h"
#include "config.h"

#include <string.h>
#include <esp_log.h>
#include <driver/uart.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#define TAG "MedUART"

/*============================================================================
 * Med-Vortex UART 异步解析器实现
 * - UART DMA 模式, 1024 字节缓冲
 * - XOR 异或校验
 * - Core 0 高优先级 DMA 解析任务
 *============================================================================*/

/* 内部状态 */
static med_uart_state_t   s_state     = UART_STATE_WAIT_HEAD1;
static uint8_t            s_raw_buf[MED_UART_MAX_PAYLOAD + 4];  /* 临时原始缓冲 */
static uint8_t            s_raw_len   = 0;
static med_uart_frame_cb_t s_frame_cb = NULL;
static void               *s_user_data = NULL;
static uint32_t           s_last_heartbeat_tick = 0;

/* 心跳相关 */
#define HEARTBEAT_TIMEOUT_MS  5000

void med_uart_set_callback(med_uart_frame_cb_t cb, void *user_data)
{
    s_frame_cb  = cb;
    s_user_data = user_data;
}

uint32_t med_uart_get_heartbeat_age_ms(void)
{
    return (xTaskGetTickCount() - s_last_heartbeat_tick) * portTICK_PERIOD_MS;
}

bool med_uart_is_online(void)
{
    return med_uart_get_heartbeat_age_ms() < HEARTBEAT_TIMEOUT_MS;
}

/**
 * @brief 解析一个完整帧
 *        raw_buf 内容: [CMD] [DATA...] [XOR]  (不含帧头帧尾)
 */
static void parse_frame(const uint8_t *raw, uint8_t len)
{
    if (len < 2) return;  /* 至少 CMD + XOR */

    med_uart_frame_t frame;
    memset(&frame, 0, sizeof(frame));

    frame.cmd = raw[0];

    /* 最后一个字节是 XOR 校验 */
    uint8_t xor_calc = 0;
    for (uint8_t i = 0; i < len - 1; i++) {
        xor_calc ^= raw[i];
    }
    uint8_t xor_recv = raw[len - 1];

    frame.valid = (xor_calc == xor_recv);

    if (!frame.valid) {
        ESP_LOGW(TAG, "帧校验失败 CMD=0x%02X calc=0x%02X recv=0x%02X",
                 frame.cmd, xor_calc, xor_recv);
        return;
    }

    /* 载荷: raw[1] ~ raw[len-2] */
    frame.data_len = len - 2;  /* 去掉 CMD 和 XOR */
    if (frame.data_len > MED_UART_MAX_PAYLOAD) {
        frame.data_len = MED_UART_MAX_PAYLOAD;
    }
    memcpy(frame.data, &raw[1], frame.data_len);

    /* 更新心跳时间 */
    s_last_heartbeat_tick = xTaskGetTickCount();

    /* 分发回调 */
    if (s_frame_cb) {
        s_frame_cb(&frame, s_user_data);
    }
}

/**
 * @brief 逐字节状态机解析
 */
static void feed_byte(uint8_t byte)
{
    switch (s_state) {
    case UART_STATE_WAIT_HEAD1:
        if (byte == 0x55) {
            s_state = UART_STATE_WAIT_HEAD2;
        }
        break;
    case UART_STATE_WAIT_HEAD2:
        if (byte == 0xAA) {
            s_state   = UART_STATE_RECV_DATA;
            s_raw_len = 0;
        } else {
            s_state = UART_STATE_WAIT_HEAD1;
        }
        break;
    case UART_STATE_RECV_DATA:
        if (byte == 0xBB) {
            /* 帧尾到达, 解析帧 */
            parse_frame(s_raw_buf, s_raw_len);
            s_state   = UART_STATE_WAIT_HEAD1;
            s_raw_len = 0;
        } else {
            if (s_raw_len < sizeof(s_raw_buf)) {
                s_raw_buf[s_raw_len++] = byte;
            } else {
                /* 溢出, 丢弃当前帧 */
                ESP_LOGW(TAG, "帧数据溢出, 丢弃");
                s_state   = UART_STATE_WAIT_HEAD1;
                s_raw_len = 0;
            }
        }
        break;
    }
}

/**
 * @brief UART 接收任务 (绑定 Core 0)
 */
static void uart_rx_task(void *arg)
{
    uint8_t rx_buf[MED_UART_BUF_SIZE];

    ESP_LOGI(TAG, "UART RX 任务启动, Core=%d", xPortGetCoreID());

    while (1) {
        int len = uart_read_bytes(MED_UART_PORT_NUM, rx_buf, sizeof(rx_buf),
                                  pdMS_TO_TICKS(100));
        if (len > 0) {
            for (int i = 0; i < len; i++) {
                feed_byte(rx_buf[i]);
            }
        }

        /* 检查心跳超时 (已禁用打印，节省日志) */
        /* if (!med_uart_is_online() && s_last_heartbeat_tick > 0) {
            ESP_LOGW(TAG, "下位机心跳超时 %lu ms", med_uart_get_heartbeat_age_ms());
        } */
    }
}

void med_uart_init(void)
{
    ESP_LOGI(TAG, "初始化 UART%d  TX=%d RX=%d BAUD=%d",
             MED_UART_PORT_NUM, MED_UART_TX_PIN, MED_UART_RX_PIN, MED_UART_BAUD_RATE);

    uart_config_t uart_cfg = {
        .baud_rate  = MED_UART_BAUD_RATE,
        .data_bits  = UART_DATA_8_BITS,
        .parity     = UART_PARITY_DISABLE,
        .stop_bits  = UART_STOP_BITS_1,
        .flow_ctrl  = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    ESP_ERROR_CHECK(uart_param_config(MED_UART_PORT_NUM, &uart_cfg));
    ESP_ERROR_CHECK(uart_set_pin(MED_UART_PORT_NUM,
                                 MED_UART_TX_PIN, MED_UART_RX_PIN,
                                 UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));
    /* 安装驱动, 使用 DMA 缓冲 */
    ESP_ERROR_CHECK(uart_driver_install(MED_UART_PORT_NUM,
                                        MED_UART_BUF_SIZE * 2,  /* rx buf */
                                        MED_UART_BUF_SIZE,      /* tx buf */
                                        0, NULL, 0));

    s_last_heartbeat_tick = xTaskGetTickCount();

    /* 创建 RX 任务, 绑定 Core 0, 优先级较高 */
    xTaskCreatePinnedToCore(uart_rx_task, "med_uart_rx",
                            4096, NULL, 12, NULL, 0);
}

int med_uart_send_frame(uint8_t cmd, const uint8_t *data, uint8_t len)
{
    /* 帧格式: 55 AA [CMD] [DATA...] [XOR] BB */
    uint8_t tx_buf[MED_UART_MAX_PAYLOAD + 5];
    uint8_t idx = 0;

    tx_buf[idx++] = 0x55;
    tx_buf[idx++] = 0xAA;
    tx_buf[idx++] = cmd;

    uint8_t xor_val = cmd;
    for (uint8_t i = 0; i < len && i < MED_UART_MAX_PAYLOAD; i++) {
        tx_buf[idx++] = data[i];
        xor_val ^= data[i];
    }
    tx_buf[idx++] = xor_val;
    tx_buf[idx++] = 0xBB;

    return uart_write_bytes(MED_UART_PORT_NUM, tx_buf, idx);
}

int med_uart_send_cmd(uint8_t cmd, uint8_t data)
{
    return med_uart_send_frame(cmd, &data, 1);
}
