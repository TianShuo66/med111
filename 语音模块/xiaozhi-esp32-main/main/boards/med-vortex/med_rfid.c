#include "med_rfid.h"
#include "config.h"

#include <string.h>
#include <esp_log.h>
#include <driver/uart.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#define TAG "MedRFID"
#define RFID_FRAME_LEN  12U

/*============================================================================
 * 授权卡表
 * auth_level: 2=主任医生(高权限), 1=普通医生/护士
 *============================================================================*/
static const med_auth_card_t s_auth_cards[] = {
    {{0xB6, 0x1B, 0x76, 0xC7}, 1001, "张伟", 2},
    {{0xE9, 0x6D, 0x9E, 0xCD}, 1002, "李芳", 2},
    {{0xA6, 0x52, 0xDA, 0xC7}, 1003, "赵敏", 1},
    {{0xB6, 0xE6, 0xB5, 0xC7}, 1004, "孙涛", 1},
    {{0xC1, 0x14, 0xAE, 0x0A}, 1005, "王磊", 1},
};
#define AUTH_CARDS_NUM  (sizeof(s_auth_cards) / sizeof(s_auth_cards[0]))

static med_rfid_auth_cb_t s_auth_cb = NULL;

static void rfid_on_frame(const uint8_t *pkt)
{
    if (pkt[0] != 0x04 || pkt[1] != 0x0C ||
        pkt[2] != 0x02 || pkt[3] != 0x30) return;
    if (pkt[4] != 0x00) return;

    uint8_t xor_val = 0;
    for (int i = 0; i < 11; i++) xor_val ^= pkt[i];
    if (pkt[11] != (uint8_t)(~xor_val)) {
        ESP_LOGW(TAG, "帧校验失败");
        return;
    }

    const uint8_t *card_id = &pkt[7];
    ESP_LOGI(TAG, "卡号: %02X %02X %02X %02X",
             card_id[0], card_id[1], card_id[2], card_id[3]);

    const med_auth_card_t *card = med_rfid_lookup(card_id);
    if (!s_auth_cb) return;

    if (card) {
        ESP_LOGI(TAG, "鉴权通过: %s (uid=%d)", card->name, card->user_id);
        s_auth_cb(true, card->user_id, card->name);
    } else {
        ESP_LOGW(TAG, "未知卡，鉴权失败");
        s_auth_cb(false, 0, NULL);
    }
}

static void rfid_rx_task(void *arg)
{
    uint8_t buf[RFID_FRAME_LEN * 2];
    uint8_t frame[RFID_FRAME_LEN];
    uint8_t idx = 0;

    ESP_LOGI(TAG, "RFID 接收任务启动");

    while (1) {
        int len = uart_read_bytes(RFID_UART_PORT_NUM, buf, sizeof(buf),
                                  pdMS_TO_TICKS(100));
        for (int i = 0; i < len; i++) {
            uint8_t b = buf[i];
            if (idx == 0 && b != 0x04) continue;
            if (idx < RFID_FRAME_LEN) frame[idx++] = b;
            if (idx == RFID_FRAME_LEN) {
                rfid_on_frame(frame);
                idx = 0;
            }
        }
    }
}

void med_rfid_set_callback(med_rfid_auth_cb_t cb) { s_auth_cb = cb; }

const med_auth_card_t *med_rfid_lookup(const uint8_t card_id[4])
{
    for (size_t i = 0; i < AUTH_CARDS_NUM; i++) {
        if (memcmp(card_id, s_auth_cards[i].card_id, 4) == 0)
            return &s_auth_cards[i];
    }
    return NULL;
}

void med_rfid_init(void)
{
    ESP_LOGI(TAG, "初始化 RFID UART%d TX=%d RX=%d baud=%d",
             RFID_UART_PORT_NUM, RFID_UART_TX_PIN,
             RFID_UART_RX_PIN, RFID_UART_BAUD_RATE);

    uart_config_t cfg = {
        .baud_rate  = RFID_UART_BAUD_RATE,
        .data_bits  = UART_DATA_8_BITS,
        .parity     = UART_PARITY_DISABLE,
        .stop_bits  = UART_STOP_BITS_1,
        .flow_ctrl  = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    ESP_ERROR_CHECK(uart_driver_install(RFID_UART_PORT_NUM,
                                        RFID_UART_BUF_SIZE, 0, 0, NULL, 0));
    ESP_ERROR_CHECK(uart_param_config(RFID_UART_PORT_NUM, &cfg));
    ESP_ERROR_CHECK(uart_set_pin(RFID_UART_PORT_NUM,
                                 RFID_UART_TX_PIN, RFID_UART_RX_PIN,
                                 UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));

    xTaskCreatePinnedToCore(rfid_rx_task, "rfid_rx",
                            2048, NULL, 6, NULL, 0);
    ESP_LOGI(TAG, "RFID 模块初始化完成");
}
