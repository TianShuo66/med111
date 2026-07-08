/*
 * CH32H417 主控固件
 * 8路称重聚合 | 物品个数换算 | 语音/联网/RFID/SHT30
 *
 * UART 分配:
 *   USART1 PA9(TX)          调试 printf (115200)
 *   USART2 PD5(TX)/PD6(RX) ESP32-S3 语音模块 115200  (55AA..BB帧)
 *   USART3 PB10(TX)/PB11(RX) group1 聚合板  115200  (MedNetLink)
 *   USART4 PC10(TX)/PC11(RX) ESP32 联网模块 115200  (JSON推送)
 *   USART5 PC12(TX)/PD2(RX)  XH3650-A1 RFID 9600
 * I2C:
 *   I2C1 PB8(SCL)/PB9(SDA)  SHT30 0x44
 */
#include "debug.h"
#include "ch32h417.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

/* ================================================================
 * 宏定义
 * ================================================================ */
#define RX_RING_SIZE        256U
#define MAIN_LOOP_MS        10U
#define NET_PUSH_PERIOD_MS  1000U
#define SHT30_ADDR          0x44U
#define SHT30_I2C_TIMEOUT   10000U

/* WS2812B：SPI1 MOSI PA7 AF5，约 3.125MHz */
#define WS2812_LEDS         16U      /* 8 通道 × 2 颗 */
#define WS2812_RESET_BYTES  30U      /* >50μs 低电平 */
#define LOW_STOCK_G         100      /* 低于此克数触发告警 */
#define PICK_DROP_G         30       /* 重量减少此值认为已拣选 */
#define RFID_FRAME_LEN      12U
#define AUTH_TIMEOUT_MS     10000U

/* 物品配置：每路对应一种耗材，填单件重量(克) */
#define ITEM_CH_NUM   8U
typedef struct { uint16_t weight_g; const char *name; } item_cfg_t;
static const item_cfg_t s_item_cfg[ITEM_CH_NUM] = {
    {5,   "纱布"},      /* ch0 A */
    {10,  "棉签"},      /* ch1 B */
    {50,  "绷带"},      /* ch2 C */
    {20,  "注射器"},    /* ch3 D */
    {5,   "口罩"},      /* ch4 E */
    {10,  "手套"},      /* ch5 F */
    {100, "导尿管"},    /* ch6 G */
    {50,  "留置针"},    /* ch7 H */
};

/* 授权卡表：填写实际卡号 */
typedef struct {
    uint8_t  card_id[4];
    uint16_t user_id;
    const char *name;
    uint8_t  auth_level;  /* 1=普通 2=管制 */
} auth_card_t;
static const auth_card_t s_auth_cards[] = {
    {{0x00,0x00,0x00,0x00}, 1001, "张伟", 2},
    {{0x00,0x00,0x00,0x00}, 1002, "李芳", 2},
    {{0xC1,0x14,0xAE,0x0A}, 1003, "王磊", 1},
    {{0x00,0x00,0x00,0x00}, 1004, "刘洋", 1},
};
#define AUTH_CARDS_NUM  (sizeof(s_auth_cards)/sizeof(s_auth_cards[0]))

/* ================================================================
 * LED 状态（必须在 screen_rx_isr_byte 之前声明）
 * ================================================================ */
typedef enum { LED_OFF=0, LED_GREEN_DIM, LED_RED_BREATH, LED_BLUE_PICK } led_mode_t;
static led_mode_t s_led_mode[8];
static uint8_t    s_breath_val = 0U;
static uint8_t    s_breath_up  = 1U;
static int32_t    s_pick_base[8];
static uint8_t    s_leds_dirty = 1U;
static uint8_t    s_ws_buf[WS2812_RESET_BYTES + WS2812_LEDS * 12U + WS2812_RESET_BYTES];

/* 前向声明 */
static void wn_send_frame(uint8_t type, const uint8_t *payload, uint8_t len);

/* 提前声明 — 供 ISR 函数使用 */
static int32_t  s_weight_g[ITEM_CH_NUM];

/* ================================================================
 * UART 环形缓冲
 * ================================================================ */
static volatile uint8_t  s_voice_rx[RX_RING_SIZE];
static volatile uint16_t s_voice_rx_w = 0U, s_voice_rx_r = 0U;

static volatile uint8_t  s_weight_rx[RX_RING_SIZE];
static volatile uint16_t s_weight_rx_w = 0U, s_weight_rx_r = 0U;

static volatile uint8_t  s_rfid_rx[RX_RING_SIZE];
static volatile uint16_t s_rfid_rx_w = 0U, s_rfid_rx_r = 0U;

/* ISR 写入接口（非static，供 ch32h417_it.c 调用） */
void voice_rx_isr_byte(uint8_t b) {
    uint16_t n = (uint16_t)((s_voice_rx_w + 1U) % RX_RING_SIZE);
    if(n != s_voice_rx_r) { s_voice_rx[s_voice_rx_w] = b; s_voice_rx_w = n; }
}
void weight_rx_isr_byte(uint8_t b) {
    uint16_t n = (uint16_t)((s_weight_rx_w + 1U) % RX_RING_SIZE);
    if(n != s_weight_rx_r) { s_weight_rx[s_weight_rx_w] = b; s_weight_rx_w = n; }
}
void rfid_rx_isr_byte(uint8_t b) {
    uint16_t n = (uint16_t)((s_rfid_rx_w + 1U) % RX_RING_SIZE);
    if(n != s_rfid_rx_r) { s_rfid_rx[s_rfid_rx_w] = b; s_rfid_rx_w = n; }
}

/* 网络/屏幕命令解析（来自 USART6 或屏幕板）
 * 支持：
 *   {"cmd":"tare"}                    全部去皮
 *   {"cmd":"tare_clear"}              清除去皮
 *   {"cmd":"tare_ch","ch":N}          单路去皮（0~7）
 *   {"cmd":"calibrate_weight","ch":N,"weight":W} 运行时校准
 *   {"cmd":"query"}                   立即推送一次数据
 */
static char s_screen_line[128];
static int  s_screen_ll = 0;
volatile uint8_t g_screen_tare_req = 0;

static int json_int(const char *s, const char *key) {
    const char *p = strstr(s, key);
    if(!p) return -1;
    p += strlen(key);
    while(*p == ':' || *p == ' ') p++;
    return (int)strtol(p, NULL, 10);
}

void screen_rx_isr_byte(uint8_t b) {
    if(b == '\n' || b == '\r') {
        if(s_screen_ll > 2) {
            s_screen_line[s_screen_ll] = '\0';
            if(strstr(s_screen_line, "\"pick\"")) {
                int pch = json_int(s_screen_line, "\"ch\"");
                if(pch >= 0 && pch < 8) {
                    s_led_mode[pch] = LED_BLUE_PICK;
                    s_pick_base[pch] = s_weight_g[pch];
                    s_leds_dirty = 1U;
                    printf("[LED] pick ch%d base=%ld g\r\n", pch, (long)s_pick_base[pch]);
                }
            } else if(strstr(s_screen_line, "\"tare_clear\"")) {
                wn_send_frame(0x13, 0, 0);  /* MED_NET_MSG_CLEAR_TARE */
                printf("[CMD] clear_tare\r\n");
            } else if(strstr(s_screen_line, "\"tare_ch\"")) {
                int ch = json_int(s_screen_line, "\"ch\"");
                if(ch >= 0 && ch < 8) {
                    uint8_t p[1] = {(uint8_t)ch};
                    wn_send_frame(0x15, p, 1);  /* 单路去皮（group1扩展命令） */
                    printf("[CMD] tare_ch %d\r\n", ch);
                }
            } else if(strstr(s_screen_line, "\"calibrate_weight\"")) {
                int ch = json_int(s_screen_line, "\"ch\"");
                int wt = json_int(s_screen_line, "\"weight\"");
                if(ch >= 0 && ch < 8 && wt > 0) {
                    uint8_t p[3] = {(uint8_t)ch,
                                    (uint8_t)(wt & 0xFF),
                                    (uint8_t)((wt >> 8) & 0xFF)};
                    wn_send_frame(0x16, p, 3);  /* 校准命令（group1扩展） */
                    printf("[CMD] calibrate ch=%d weight=%dg\r\n", ch, wt);
                }
            } else if(strstr(s_screen_line, "\"tare\"")) {
                wn_send_frame(0x12, 0, 0);  /* MED_NET_MSG_TARE */
                printf("[CMD] tare_all\r\n");
            } else if(strstr(s_screen_line, "\"query\"")) {
                g_screen_tare_req = 2;  /* 立即推送 */
            }
        }
        s_screen_ll = 0;
    } else if(s_screen_ll < (int)sizeof(s_screen_line) - 1) {
        s_screen_line[s_screen_ll++] = (char)b;
    }
}

/* ================================================================
 * 全局状态
 * ================================================================ */
/* 8路称重 */
static uint8_t  s_weight_valid = 0U;

/* 物品个数 */
static int32_t  s_item_count[ITEM_CH_NUM];

/* 环境 */
static int16_t  s_temp_x10  = 0;   /* ×10，单位0.1°C */
static int16_t  s_humi_x10  = 0;   /* ×10，单位0.1% */
static uint8_t  s_env_valid = 0U;

/* RFID 鉴权 */
static volatile uint8_t  s_waiting_auth  = 0U;
static volatile uint8_t  s_required_level = 0U;
static volatile uint8_t  s_auth_cabinet  = 0U;
static volatile uint32_t s_auth_elapsed_ms = 0U;

/* ================================================================
 * SHT30 I2C (轮询)
 * ================================================================ */
static uint8_t i2c1_wait(uint32_t event) {
    uint32_t t = SHT30_I2C_TIMEOUT;
    while(!I2C_CheckEvent(I2C1, event)) { if(--t == 0) return 0; }
    return 1;
}

static uint8_t sht30_read(int16_t *temp_x10, int16_t *humi_x10)
{
    uint8_t buf[6];
    /* 发送测量命令 0x2C 0x06 */
    I2C_GenerateSTART(I2C1, ENABLE);
    if(!i2c1_wait(I2C_EVENT_MASTER_MODE_SELECT)) return 0;
    I2C_Send7bitAddress(I2C1, (uint8_t)(SHT30_ADDR << 1), I2C_Direction_Transmitter);
    if(!i2c1_wait(I2C_EVENT_MASTER_TRANSMITTER_MODE_SELECTED)) return 0;
    I2C_SendData(I2C1, 0x2C);
    if(!i2c1_wait(I2C_EVENT_MASTER_BYTE_TRANSMITTED)) return 0;
    I2C_SendData(I2C1, 0x06);
    if(!i2c1_wait(I2C_EVENT_MASTER_BYTE_TRANSMITTED)) return 0;
    I2C_GenerateSTOP(I2C1, ENABLE);
    Delay_Ms(20);  /* 等待测量完成 */

    /* 读取6字节 */
    I2C_AcknowledgeConfig(I2C1, ENABLE);
    I2C_GenerateSTART(I2C1, ENABLE);
    if(!i2c1_wait(I2C_EVENT_MASTER_MODE_SELECT)) return 0;
    I2C_Send7bitAddress(I2C1, (uint8_t)(SHT30_ADDR << 1 | 1), I2C_Direction_Receiver);
    if(!i2c1_wait(I2C_EVENT_MASTER_RECEIVER_MODE_SELECTED)) return 0;
    for(uint8_t i = 0; i < 6; i++) {
        if(i == 5) I2C_AcknowledgeConfig(I2C1, DISABLE);
        if(!i2c1_wait(I2C_EVENT_MASTER_BYTE_RECEIVED)) return 0;
        buf[i] = I2C_ReceiveData(I2C1);
    }
    I2C_GenerateSTOP(I2C1, ENABLE);

    uint16_t tr = (uint16_t)((buf[0] << 8) | buf[1]);
    uint16_t hr = (uint16_t)((buf[3] << 8) | buf[4]);
    *temp_x10 = (int16_t)(-450 + (int32_t)1750 * tr / 65535);
    *humi_x10 = (int16_t)((int32_t)1000 * hr / 65535);
    return 1;
}

/* ================================================================
 * 物品个数换算
 * ================================================================ */
static void calc_item_counts(void)
{
    for(uint8_t i = 0; i < ITEM_CH_NUM; i++) {
        if(s_item_cfg[i].weight_g > 0 && s_weight_g[i] > 0) {
            s_item_count[i] = s_weight_g[i] / s_item_cfg[i].weight_g;
        } else {
            s_item_count[i] = 0;
        }
    }
}

/* ================================================================
 * Voice 协议：发送帧 55 AA CMD DATA... XOR BB
 * ================================================================ */
static void voice_send_byte(uint8_t b) {
    USART_SendData(USART2, b);
    while(USART_GetFlagStatus(USART2, USART_FLAG_TXE) == RESET) {}
}

static void voice_send_frame(uint8_t cmd, const uint8_t *data, uint8_t len)
{
    uint8_t xor_val = cmd;
    voice_send_byte(0x55);
    voice_send_byte(0xAA);
    voice_send_byte(cmd);
    for(uint8_t i = 0; i < len; i++) {
        voice_send_byte(data[i]);
        xor_val ^= data[i];
    }
    voice_send_byte(xor_val);
    voice_send_byte(0xBB);
}

static void voice_send_weight(void) {
    int32_t total = 0;
    for(uint8_t i = 0; i < ITEM_CH_NUM; i++) total += s_weight_g[i];
    if(total < 0) total = 0;
    uint16_t w = (uint16_t)(total > 65535 ? 65535 : total);
    uint8_t d[2] = {(uint8_t)(w >> 8), (uint8_t)(w & 0xFF)};
    voice_send_frame(0xB1, d, 2);
}

static void voice_send_env(void) {
    uint8_t d[4];
    d[0] = (uint8_t)((uint16_t)s_temp_x10 >> 8);
    d[1] = (uint8_t)((uint16_t)s_temp_x10 & 0xFF);
    d[2] = (uint8_t)((uint16_t)s_humi_x10 >> 8);
    d[3] = (uint8_t)((uint16_t)s_humi_x10 & 0xFF);
    voice_send_frame(0xB2, d, 4);
}

static void voice_send_remain(void) {
    int32_t total = 0;
    for(uint8_t i = 0; i < ITEM_CH_NUM; i++) total += s_item_count[i];
    if(total < 0) total = 0;
    uint16_t r = (uint16_t)(total > 65535 ? 65535 : total);
    uint8_t d[2] = {(uint8_t)(r >> 8), (uint8_t)(r & 0xFF)};
    voice_send_frame(0xB4, d, 2);
}

static void voice_send_auth_result(uint16_t user_id, uint8_t ok) {
    uint8_t d[3] = {(uint8_t)(user_id >> 8), (uint8_t)(user_id & 0xFF), ok};
    voice_send_frame(0x62, d, 3);
}

/* ================================================================
 * 联网模块：发送 JSON 行到 ESP32
 * ================================================================ */
static void net_send_byte(uint8_t b) {
    USART_SendData(USART8, b);
    while(USART_GetFlagStatus(USART8, USART_FLAG_TXE) == RESET) {}
}

static void net_send_str(const char *s) {
    while(*s) net_send_byte((uint8_t)*s++);
}

static void screen_send_byte(uint8_t b) {
    USART_SendData(USART6, b);
    while(USART_GetFlagStatus(USART6, USART_FLAG_TXE) == RESET) {}
}

static void screen_send_str(const char *s) {
    while(*s) screen_send_byte((uint8_t)*s++);
}

/* ================================================================
 * WS2812B 驱动 (SPI1 MOSI PA7, ~3.125MHz, 4 SPI bits/WS bit)
 * 颜色顺序：GRB
 * ================================================================ */
static void ws_encode_byte(uint8_t b, uint8_t *out)
{
    int bit;
    for(bit = 7; bit >= 0; bit -= 2)
    {
        uint8_t b1 = (b >> bit) & 1U;
        uint8_t b0 = (bit > 0) ? ((b >> (bit - 1)) & 1U) : 0U;
        *out++ = (uint8_t)((b1 ? 0xE0U : 0x80U) | (b0 ? 0x0EU : 0x08U));
    }
}

static void ws2812_set_led(uint8_t idx, uint8_t r, uint8_t g, uint8_t b)
{
    uint8_t *p;
    if(idx >= WS2812_LEDS) return;
    p = s_ws_buf + WS2812_RESET_BYTES + idx * 12U;
    ws_encode_byte(g, p);
    ws_encode_byte(r, p + 4U);
    ws_encode_byte(b, p + 8U);
}

static void ws2812_flush(void)
{
    uint16_t i;
    for(i = 0; i < (uint16_t)sizeof(s_ws_buf); i++)
    {
        while(SPI_I2S_GetFlagStatus(SPI1, SPI_I2S_FLAG_TXE) == RESET) {}
        SPI_I2S_SendData(SPI1, s_ws_buf[i]);
    }
    while(SPI_I2S_GetFlagStatus(SPI1, SPI_I2S_FLAG_BSY) != RESET) {}
}

static void ws2812_init(void)
{
    GPIO_InitTypeDef g = {0};
    SPI_InitTypeDef  s = {0};

    RCC_HB2PeriphClockCmd(RCC_HB2Periph_GPIOA, ENABLE);
    RCC_HB2PeriphClockCmd(RCC_HB2Periph_SPI1,  ENABLE);

    GPIO_PinAFConfig(GPIOA, GPIO_PinSource7, GPIO_AF5);  /* MOSI */
    g.GPIO_Pin   = GPIO_Pin_7;
    g.GPIO_Speed = GPIO_Speed_Very_High;
    g.GPIO_Mode  = GPIO_Mode_AF_PP;
    GPIO_Init(GPIOA, &g);

    GPIO_PinAFConfig(GPIOA, GPIO_PinSource5, GPIO_AF5);  /* SCK (不接线) */
    g.GPIO_Pin = GPIO_Pin_5;
    GPIO_Init(GPIOA, &g);

    s.SPI_Mode              = SPI_Mode_Master;
    s.SPI_Direction         = SPI_Direction_1Line_Tx;
    s.SPI_DataSize          = SPI_DataSize_8b;
    s.SPI_CPOL              = SPI_CPOL_Low;
    s.SPI_CPHA              = SPI_CPHA_1Edge;
    s.SPI_NSS               = SPI_NSS_Soft;
    s.SPI_BaudRatePrescaler = SPI_BaudRatePrescaler_Mode5; /* ÷64 ≈ 3.125MHz */
    s.SPI_FirstBit          = SPI_FirstBit_MSB;
    s.SPI_CRCPolynomial     = 7;
    SPI_Init(SPI1, &s);
    SPI_Cmd(SPI1, ENABLE);

    memset(s_ws_buf, 0, sizeof(s_ws_buf));
    ws2812_flush();  /* 全部熄灭 */
}

/* ================================================================
 * LED 状态机
 * ================================================================ */
static void led_apply(void)
{
    uint8_t ch;
    for(ch = 0; ch < 8U; ch++)
    {
        uint8_t led0 = ch * 2U, led1 = (uint8_t)(ch * 2U + 1U);
        switch(s_led_mode[ch])
        {
            case LED_GREEN_DIM:
                ws2812_set_led(led0, 0, 50, 0);
                ws2812_set_led(led1, 0, 50, 0);
                break;
            case LED_RED_BREATH:
                ws2812_set_led(led0, s_breath_val, 0, 0);
                ws2812_set_led(led1, s_breath_val, 0, 0);
                break;
            case LED_BLUE_PICK:
                ws2812_set_led(led0, 0, 0, 255);
                ws2812_set_led(led1, 0, 0, 255);
                break;
            default:
                ws2812_set_led(led0, 0, 0, 0);
                ws2812_set_led(led1, 0, 0, 0);
                break;
        }
    }
    ws2812_flush();
    s_leds_dirty = 0U;
}

static void led_update_from_weight(void)
{
    uint8_t ch;
    char buf[32];
    for(ch = 0; ch < 8U; ch++)
    {
        int32_t w = s_weight_g[ch];
        if(s_led_mode[ch] == LED_BLUE_PICK)
        {
            if(w < s_pick_base[ch] - PICK_DROP_G)
            {
                s_led_mode[ch] = (w < LOW_STOCK_G) ? LED_RED_BREATH : LED_GREEN_DIM;
                s_leds_dirty = 1U;
                snprintf(buf, sizeof(buf), "{\"pick_done\":%d}\r\n", (int)ch);
                screen_send_str(buf);
                printf("[LED] ch%d pick done, w=%ld g\r\n", ch, (long)w);
            }
        }
        else
        {
            led_mode_t nm = (w >= 0 && w < LOW_STOCK_G) ? LED_RED_BREATH : LED_GREEN_DIM;
            if(nm != s_led_mode[ch] && s_led_mode[ch] != LED_BLUE_PICK)
            {
                s_led_mode[ch] = nm;
                s_leds_dirty = 1U;
            }
        }
    }
}

static void net_push_data(void)
{
    char buf[32];
    net_send_str("{\"w\":[");
    for(uint8_t i = 0; i < ITEM_CH_NUM; i++) {
        snprintf(buf, sizeof(buf), "%ld", (long)s_weight_g[i]);
        net_send_str(buf);
        if(i < ITEM_CH_NUM - 1) net_send_byte(',');
    }
    net_send_str("],\"n\":[");
    for(uint8_t i = 0; i < ITEM_CH_NUM; i++) {
        snprintf(buf, sizeof(buf), "%ld", (long)s_item_count[i]);
        net_send_str(buf);
        if(i < ITEM_CH_NUM - 1) net_send_byte(',');
    }
    snprintf(buf, sizeof(buf), "],\"T\":%d,\"H\":%d}\r\n",
             (int)s_temp_x10, (int)s_humi_x10);
    net_send_str(buf);
}

static void screen_push_data(void)
{
    char buf[32];
    screen_send_str("{\"w\":[");
    for(uint8_t i = 0; i < ITEM_CH_NUM; i++) {
        snprintf(buf, sizeof(buf), "%ld", (long)s_weight_g[i]);
        screen_send_str(buf);
        if(i < ITEM_CH_NUM - 1) screen_send_byte(',');
    }
    screen_send_str("],\"n\":[");
    for(uint8_t i = 0; i < ITEM_CH_NUM; i++) {
        snprintf(buf, sizeof(buf), "%ld", (long)s_item_count[i]);
        screen_send_str(buf);
        if(i < ITEM_CH_NUM - 1) screen_send_byte(',');
    }
    snprintf(buf, sizeof(buf), "],\"T\":%d,\"H\":%d}\r\n",
             (int)s_temp_x10, (int)s_humi_x10);
    screen_send_str(buf);
}

/* ================================================================
 * MedNetLink 解析（来自 group1）
 *   帧: 5A A5 TYPE LEN PAYLOAD... CHECKSUM
 * ================================================================ */
#define WN_MAX_PAYLOAD  96U
typedef enum { WN_H0=0,WN_H1,WN_TYPE,WN_LEN,WN_DATA,WN_CS } wn_state_t;
static wn_state_t s_wn_state = WN_H0;
static uint8_t s_wn_type, s_wn_len, s_wn_idx;
static uint8_t s_wn_buf[WN_MAX_PAYLOAD];

/* ================================================================
 * 向 group1 发送 MedNetLink 命令（USART3）
 * ================================================================ */
static void wn_tx_byte(uint8_t b) {
    USART_SendData(USART3, b);
    while(USART_GetFlagStatus(USART3, USART_FLAG_TXE) == RESET) {}
}

static void wn_send_frame(uint8_t type, const uint8_t *payload, uint8_t len)
{
    uint8_t cs = (uint8_t)(type ^ len);
    uint8_t i;
    wn_tx_byte(0x5A);
    wn_tx_byte(0xA5);
    wn_tx_byte(type);
    wn_tx_byte(len);
    for(i = 0; i < len; i++) { wn_tx_byte(payload[i]); cs ^= payload[i]; }
    wn_tx_byte(cs);
}

/* 请求 group1 开启自动推送，周期 1000ms */
static void wn_enable_push(void)
{
    uint8_t cfg[3] = {0x01, 0xE8, 0x03};  /* enable=1, period=1000ms 小端 */
    wn_send_frame(0x11, cfg, 3);           /* MED_NET_MSG_SET_PUSH_CFG */
    printf("[WN] SET_PUSH_CFG sent\r\n");
}

static uint8_t wn_checksum(uint8_t type, uint8_t len, const uint8_t *p) {
    uint8_t cs = (uint8_t)(type ^ len);
    for(uint8_t i = 0; i < len; i++) cs ^= p[i];
    return cs;
}

static void wn_handle(uint8_t type, const uint8_t *p, uint8_t len)
{
    if(type != 0x91U) return;  /* 只处理 SNAPSHOT_RSP */
    /* payload: seq(2) ch_num(1) filter_n(1) flags(1) raw[n*4] weight[n*4] */
    if(len < 5U) return;
    uint8_t ch_num = p[2];
    if(ch_num > ITEM_CH_NUM) ch_num = ITEM_CH_NUM;
    uint8_t idx = 5U + ch_num * 4U;  /* skip raw values */
    if((uint8_t)(idx + ch_num * 4U) > len) return;
    for(uint8_t i = 0; i < ch_num; i++) {
        s_weight_g[i] = (int32_t)(
            (uint32_t)p[idx]     | ((uint32_t)p[idx+1] << 8) |
            ((uint32_t)p[idx+2] << 16) | ((uint32_t)p[idx+3] << 24));
        idx = (uint8_t)(idx + 4U);
    }
    s_weight_valid = 1U;
    calc_item_counts();
}

static void wn_feed(uint8_t b)
{
    switch(s_wn_state) {
    case WN_H0: if(b==0x5A) s_wn_state=WN_H1; break;
    case WN_H1: s_wn_state = (b==0xA5) ? WN_TYPE : WN_H0; break;
    case WN_TYPE: s_wn_type=b; s_wn_state=WN_LEN; break;
    case WN_LEN:
        s_wn_len=b; s_wn_idx=0;
        s_wn_state = (b==0||b>WN_MAX_PAYLOAD) ? (b>WN_MAX_PAYLOAD?WN_H0:WN_CS) : WN_DATA;
        break;
    case WN_DATA:
        s_wn_buf[s_wn_idx++]=b;
        if(s_wn_idx>=s_wn_len) s_wn_state=WN_CS;
        break;
    case WN_CS:
        if(b==wn_checksum(s_wn_type,s_wn_len,s_wn_buf))
            wn_handle(s_wn_type,s_wn_buf,s_wn_len);
        s_wn_state=WN_H0;
        break;
    }
}

static void process_weight_rx(void) {
    while(s_weight_rx_r != s_weight_rx_w) {
        uint8_t b = s_weight_rx[s_weight_rx_r];
        s_weight_rx_r = (uint16_t)((s_weight_rx_r+1)%RX_RING_SIZE);
        wn_feed(b);
    }
}

/* ================================================================
 * RFID 解析 (XH3650-A1, 12字节帧)
 *   04 0C 02 30 status ?? ?? id[4] checksum
 *   checksum = ~XOR(pkt[0..10])
 * ================================================================ */
static uint8_t  s_rfid_buf[RFID_FRAME_LEN];
static uint8_t  s_rfid_buf_idx = 0U;

static void rfid_on_card(const uint8_t *card_id)
{
    printf("[RFID] card: %02X %02X %02X %02X\r\n",
           card_id[0],card_id[1],card_id[2],card_id[3]);

    if(!s_waiting_auth) { printf("[RFID] not waiting auth, ignored\r\n"); return; }
    s_waiting_auth = 0U;

    /* 查授权表 */
    for(uint8_t i = 0; i < AUTH_CARDS_NUM; i++) {
        if(memcmp(card_id, s_auth_cards[i].card_id, 4) == 0) {
            if(s_auth_cards[i].auth_level >= s_required_level) {
                printf("[RFID] auth OK: %s\r\n", s_auth_cards[i].name);
                voice_send_auth_result(s_auth_cards[i].user_id, 1);
            } else {
                printf("[RFID] auth FAIL: level too low\r\n");
                voice_send_auth_result(s_auth_cards[i].user_id, 0);
            }
            return;
        }
    }
    printf("[RFID] unknown card\r\n");
    voice_send_auth_result(0xFFFF, 0);
}

static void rfid_feed(uint8_t b)
{
    s_rfid_buf[s_rfid_buf_idx++] = b;
    if(s_rfid_buf_idx < RFID_FRAME_LEN) return;
    s_rfid_buf_idx = 0;

    /* 校验帧头 */
    if(s_rfid_buf[0]!=0x04||s_rfid_buf[1]!=0x0C||
       s_rfid_buf[2]!=0x02||s_rfid_buf[3]!=0x30) return;
    if(s_rfid_buf[4] != 0x00) return;  /* status != OK */

    /* 校验 XOR */
    uint8_t xor_val = 0;
    for(uint8_t i = 0; i < 11; i++) xor_val ^= s_rfid_buf[i];
    if(s_rfid_buf[11] != (uint8_t)(~xor_val)) return;

    rfid_on_card(&s_rfid_buf[7]);
}

static void process_rfid_rx(void) {
    while(s_rfid_rx_r != s_rfid_rx_w) {
        uint8_t b = s_rfid_rx[s_rfid_rx_r];
        s_rfid_rx_r = (uint16_t)((s_rfid_rx_r+1)%RX_RING_SIZE);
        rfid_feed(b);
    }
}

/* ================================================================
 * Voice 协议解析（来自 ESP32-S3）
 *   帧: 55 AA CMD DATA... XOR BB
 * ================================================================ */
typedef enum { VP_H0=0,VP_H1,VP_CMD,VP_DATA,VP_XOR,VP_TAIL } vp_state_t;
static vp_state_t s_vp_state = VP_H0;
static uint8_t    s_vp_cmd, s_vp_xor;
static uint8_t    s_vp_data[64];
static uint8_t    s_vp_data_len;

static void vp_handle(uint8_t cmd, const uint8_t *data, uint8_t len)
{
    printf("[VOICE] cmd=0x%02X\r\n", cmd);
    switch(cmd) {
    case 0x01:  /* 开柜 */
        if(len < 1) break;
        s_auth_cabinet   = data[0];
        s_required_level = (data[0] == 0x03) ? 2U : 1U;
        s_waiting_auth   = 1U;
        s_auth_elapsed_ms = 0U;
        printf("[VOICE] open cabinet %d, waiting RFID (level=%d)\r\n",
               data[0], s_required_level);
        break;
    case 0x02:  /* 查重量 */
        voice_send_weight();
        break;
    case 0x03:  /* 查余量 */
        voice_send_remain();
        break;
    case 0x04:  /* 查温湿度 */
        if(s_env_valid) voice_send_env();
        else { int16_t t=0,h=0; if(sht30_read(&t,&h)){s_temp_x10=t;s_humi_x10=h;s_env_valid=1;voice_send_env();} }
        break;
    case 0x0F:  /* 全柜锁定 */
        s_waiting_auth = 0U;
        printf("[VOICE] lock all\r\n");
        break;
    }
}

static void vp_feed(uint8_t b)
{
    switch(s_vp_state) {
    case VP_H0: if(b==0x55) s_vp_state=VP_H1; break;
    case VP_H1:
        s_vp_state = (b==0xAA) ? VP_CMD : VP_H0;
        break;
    case VP_CMD:
        s_vp_cmd=b; s_vp_xor=b; s_vp_data_len=0; s_vp_state=VP_DATA;
        break;
    case VP_DATA:
        if(b==0xBB) { /* 没有数据字段，直接尾帧 */
            /* 此时 XOR 只有 CMD，但没有 XOR 字节 — 丢弃 */
            s_vp_state=VP_H0; break;
        }
        /* 先判断是否是 XOR 字节（下一字节是 0xBB） */
        if(s_vp_data_len < 64) s_vp_data[s_vp_data_len++] = b;
        s_vp_xor ^= b;
        s_vp_state = VP_XOR;
        break;
    case VP_XOR:
        /* b 是后续字节，如果是 0xBB 说明上一字节就是 XOR */
        if(b == 0xBB) {
            /* 最后一个 s_vp_data 字节是 XOR，移出 */
            uint8_t recv_xor = s_vp_data[--s_vp_data_len];
            uint8_t calc_xor = s_vp_cmd;
            for(uint8_t i=0;i<s_vp_data_len;i++) calc_xor ^= s_vp_data[i];
            if(recv_xor == calc_xor) vp_handle(s_vp_cmd, s_vp_data, s_vp_data_len);
            s_vp_state = VP_H0;
        } else {
            if(s_vp_data_len < 64) s_vp_data[s_vp_data_len++] = b;
            s_vp_xor ^= b;
            /* 保持 VP_XOR 状态继续接收 */
        }
        break;
    default: s_vp_state=VP_H0; break;
    }
}

static void process_voice_rx(void) {
    while(s_voice_rx_r != s_voice_rx_w) {
        uint8_t b = s_voice_rx[s_voice_rx_r];
        s_voice_rx_r = (uint16_t)((s_voice_rx_r+1)%RX_RING_SIZE);
        vp_feed(b);
    }
}

/* ================================================================
 * 外设初始化
 * ================================================================ */
static void usart_init_all(void)
{
    GPIO_InitTypeDef  g = {0};
    USART_InitTypeDef u = {0};

    u.USART_WordLength          = USART_WordLength_8b;
    u.USART_StopBits            = USART_StopBits_1;
    u.USART_Parity              = USART_Parity_No;
    u.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
    u.USART_Mode                = USART_Mode_Tx | USART_Mode_Rx;
    u.USART_BaudRate            = 115200;

    /* ---- USART2 PA2(TX)/PA3(RX) AF7  ESP32-S3 语音 ---- */
    RCC_HB1PeriphClockCmd(RCC_HB1Periph_USART2, ENABLE);
    RCC_HB2PeriphClockCmd(RCC_HB2Periph_GPIOA, ENABLE);
    GPIO_PinAFConfig(GPIOA, GPIO_PinSource2, GPIO_AF7);
    g.GPIO_Pin=GPIO_Pin_2; g.GPIO_Speed=GPIO_Speed_Very_High; g.GPIO_Mode=GPIO_Mode_AF_PP;
    GPIO_Init(GPIOA, &g);
    GPIO_PinAFConfig(GPIOA, GPIO_PinSource3, GPIO_AF7);
    g.GPIO_Pin=GPIO_Pin_3; g.GPIO_Mode=GPIO_Mode_IN_FLOATING;
    GPIO_Init(GPIOA, &g);
    USART_Init(USART2, &u);
    USART_ITConfig(USART2, USART_IT_RXNE, ENABLE);
    NVIC_EnableIRQ(USART2_IRQn);
    USART_Cmd(USART2, ENABLE);

    /* ---- USART3 PC10(TX)/PC11(RX) AF7  group1 称重 ---- */
    RCC_HB1PeriphClockCmd(RCC_HB1Periph_USART3, ENABLE);
    RCC_HB2PeriphClockCmd(RCC_HB2Periph_GPIOC, ENABLE);
    GPIO_PinAFConfig(GPIOC, GPIO_PinSource10, GPIO_AF7);
    g.GPIO_Pin=GPIO_Pin_10; g.GPIO_Speed=GPIO_Speed_Very_High; g.GPIO_Mode=GPIO_Mode_AF_PP;
    GPIO_Init(GPIOC, &g);
    GPIO_PinAFConfig(GPIOC, GPIO_PinSource11, GPIO_AF7);
    g.GPIO_Pin=GPIO_Pin_11; g.GPIO_Mode=GPIO_Mode_IN_FLOATING;
    GPIO_Init(GPIOC, &g);
    USART_Init(USART3, &u);
    USART_ITConfig(USART3, USART_IT_RXNE, ENABLE);
    NVIC_EnableIRQ(USART3_IRQn);
    USART_Cmd(USART3, ENABLE);

    /* ---- USART5 PC12(TX)/PD2(RX) AF8  RFID XH3650 9600 ---- */
    RCC_HB1PeriphClockCmd(RCC_HB1Periph_USART5, ENABLE);
    RCC_HB2PeriphClockCmd(RCC_HB2Periph_GPIOD, ENABLE);
    GPIO_PinAFConfig(GPIOC, GPIO_PinSource12, GPIO_AF8);
    g.GPIO_Pin=GPIO_Pin_12; g.GPIO_Speed=GPIO_Speed_Very_High; g.GPIO_Mode=GPIO_Mode_AF_PP;
    GPIO_Init(GPIOC, &g);
    GPIO_PinAFConfig(GPIOD, GPIO_PinSource2, GPIO_AF8);
    g.GPIO_Pin=GPIO_Pin_2; g.GPIO_Mode=GPIO_Mode_IN_FLOATING;
    GPIO_Init(GPIOD, &g);
    u.USART_BaudRate = 9600;
    USART_Init(USART5, &u);
    USART_ITConfig(USART5, USART_IT_RXNE, ENABLE);
    NVIC_EnableIRQ(USART5_IRQn);
    USART_Cmd(USART5, ENABLE);

    /* ---- USART6 PA0(TX)/PA1(RX) AF8  屏幕板 ---- */
    u.USART_BaudRate = 115200;
    RCC_HB1PeriphClockCmd(RCC_HB1Periph_USART6, ENABLE);
    GPIO_PinAFConfig(GPIOA, GPIO_PinSource0, GPIO_AF8);
    g.GPIO_Pin=GPIO_Pin_0; g.GPIO_Speed=GPIO_Speed_Very_High; g.GPIO_Mode=GPIO_Mode_AF_PP;
    GPIO_Init(GPIOA, &g);
    GPIO_PinAFConfig(GPIOA, GPIO_PinSource1, GPIO_AF8);
    g.GPIO_Pin=GPIO_Pin_1; g.GPIO_Mode=GPIO_Mode_IN_FLOATING;
    GPIO_Init(GPIOA, &g);
    USART_Init(USART6, &u);
    USART_ITConfig(USART6, USART_IT_RXNE, ENABLE);
    NVIC_EnableIRQ(USART6_IRQn);
    USART_Cmd(USART6, ENABLE);

    /* ---- USART8 PF7(TX)/PF6(RX) AF7  ESP32 联网 ---- */
    RCC_HB1PeriphClockCmd(RCC_HB1Periph_USART8, ENABLE);
    RCC_HB2PeriphClockCmd(RCC_HB2Periph_GPIOF, ENABLE);
    GPIO_PinAFConfig(GPIOF, GPIO_PinSource7, GPIO_AF7);
    g.GPIO_Pin=GPIO_Pin_7; g.GPIO_Speed=GPIO_Speed_Very_High; g.GPIO_Mode=GPIO_Mode_AF_PP;
    GPIO_Init(GPIOF, &g);
    GPIO_PinAFConfig(GPIOF, GPIO_PinSource6, GPIO_AF7);
    g.GPIO_Pin=GPIO_Pin_6; g.GPIO_Mode=GPIO_Mode_IN_FLOATING;
    GPIO_Init(GPIOF, &g);
    USART_Init(USART8, &u);
    USART_Cmd(USART8, ENABLE);
}

static void i2c1_init(void)
{
    GPIO_InitTypeDef g = {0};
    I2C_InitTypeDef  c = {0};

    RCC_HB1PeriphClockCmd(RCC_HB1Periph_I2C1, ENABLE);
    RCC_HB2PeriphClockCmd(RCC_HB2Periph_GPIOB, ENABLE);

    GPIO_PinAFConfig(GPIOB, GPIO_PinSource6, GPIO_AF4);
    GPIO_PinAFConfig(GPIOB, GPIO_PinSource7, GPIO_AF4);
    g.GPIO_Pin   = GPIO_Pin_6 | GPIO_Pin_7;
    g.GPIO_Speed = GPIO_Speed_Very_High;
    g.GPIO_Mode  = GPIO_Mode_AF_OD;
    GPIO_Init(GPIOB, &g);

    c.I2C_ClockSpeed    = 100000;
    c.I2C_Mode          = I2C_Mode_I2C;
    c.I2C_DutyCycle     = I2C_DutyCycle_2;
    c.I2C_OwnAddress1   = 0x00;
    c.I2C_Ack           = I2C_Ack_Enable;
    c.I2C_AcknowledgedAddress = I2C_AcknowledgedAddress_7bit;
    I2C_Init(I2C1, &c);
    I2C_Cmd(I2C1, ENABLE);
}

/* ================================================================
 * main
 * ================================================================ */
int main(void)
{
    SystemInit();
    SystemAndCoreClockUpdate();
    Delay_Init();
    USART_Printf_Init(115200);
    Delay_Ms(200);

    printf("\r\n================================\r\n");
    printf(" CH32H417 主控固件\r\n");
    printf(" USART2 PA2/PA3   -> ESP32-S3 语音\r\n");
    printf(" USART3 PC10/PC11 <- group1 称重\r\n");
    printf(" USART5 PC12/PD2  <- RFID XH3650\r\n");
    printf(" USART6 PA0/PA1   -> 屏幕板\r\n");
    printf(" USART8 PF7/PF6   -> ESP32 联网\r\n");
    printf(" I2C1   PB6/PB7   -> SHT30\r\n");
    printf("================================\r\n");

    usart_init_all();
    i2c1_init();
    ws2812_init();

    /* 先发 HELLO，再使能 group1 推送 */
    Delay_Ms(200);  /* 等 group1 上电稳定 */
    wn_send_frame(0x01, 0, 0);  /* MED_NET_MSG_HELLO_REQ */
    Delay_Ms(50);
    wn_enable_push();

    uint32_t elapsed_ms    = 0U;
    uint32_t net_elapsed   = 0U;
    uint32_t sht_elapsed   = 0U;
    uint32_t wn_hb_elapsed = 0U;
    uint32_t breath_elapsed = 0U;

    /* 首次读取环境 */
    if(sht30_read(&s_temp_x10, &s_humi_x10)) {
        s_env_valid = 1U;
        printf("[SHT30] T=%d.%dC H=%d.%d%%\r\n",
               s_temp_x10/10, (int)(s_temp_x10<0?-s_temp_x10:s_temp_x10)%10,
               s_humi_x10/10, s_humi_x10%10);
    } else {
        printf("[SHT30] init read failed\r\n");
    }

    while(1) {
        process_weight_rx();
        process_voice_rx();
        process_rfid_rx();

        /* 鉴权超时 */
        if(s_waiting_auth) {
            s_auth_elapsed_ms += MAIN_LOOP_MS;
            if(s_auth_elapsed_ms >= AUTH_TIMEOUT_MS) {
                printf("[AUTH] timeout\r\n");
                s_waiting_auth = 0U;
                voice_send_auth_result(0xFFFF, 0);
            }
        }

        sht_elapsed += MAIN_LOOP_MS;
        if(sht_elapsed >= 5000U) {           /* 每5秒读一次温湿度 */
            sht_elapsed = 0U;
            if(sht30_read(&s_temp_x10, &s_humi_x10)) s_env_valid = 1U;
        }

        /* 呼吸灯效果 + LED 刷新（每 30ms） */
        breath_elapsed += MAIN_LOOP_MS;
        if(breath_elapsed >= 30U) {
            breath_elapsed = 0U;
            if(s_breath_up) {
                s_breath_val = (s_breath_val >= 240U) ? 255U : (uint8_t)(s_breath_val + 15U);
                if(s_breath_val == 255U) s_breath_up = 0U;
            } else {
                s_breath_val = (s_breath_val <= 15U) ? 0U : (uint8_t)(s_breath_val - 15U);
                if(s_breath_val == 0U) s_breath_up = 1U;
            }
            uint8_t _i;
            for(_i = 0; _i < 8U; _i++)
                if(s_led_mode[_i] == LED_RED_BREATH) { s_leds_dirty = 1U; break; }
        }
        if(s_weight_valid) led_update_from_weight();
        if(s_leds_dirty)   led_apply();

        /* 网络 query 命令 → 立即推送一次 */
        if(g_screen_tare_req == 2) {
            g_screen_tare_req = 0;
            if(s_weight_valid) { net_push_data(); screen_push_data(); }
        }

        /* 每 10 秒重发推送配置，防止 group1 重启后数据停止 */
        wn_hb_elapsed += MAIN_LOOP_MS;
        if(wn_hb_elapsed >= 10000U) {
            wn_hb_elapsed = 0U;
            wn_enable_push();
        }

        net_elapsed += MAIN_LOOP_MS;
        if(net_elapsed >= NET_PUSH_PERIOD_MS) {
            net_elapsed = 0U;
            if(s_weight_valid) {
                net_push_data();          /* 发给联网 ESP32 */
                screen_push_data();       /* 发给屏幕板 */
            }
        }

        elapsed_ms += MAIN_LOOP_MS;
        if(elapsed_ms >= 5000U) {
            elapsed_ms = 0U;
            if(s_weight_valid) {
                printf("[WEIGHT]");
                for(uint8_t i = 0; i < ITEM_CH_NUM; i++)
                    printf(" %c:%ldg(n=%ld)", 'A'+i,
                           (long)s_weight_g[i], (long)s_item_count[i]);
                printf("\r\n");
            }
        }

        Delay_Ms(MAIN_LOOP_MS);
    }
}
