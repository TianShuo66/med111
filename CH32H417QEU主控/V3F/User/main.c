/*
 * CH32H417 主控固件
 * 8路称重聚合 | 物品个数换算 | 语音/联网/SHT30
 *
 * UART 分配:
 *   USART1 PA9(TX)           调试 printf (115200)
 *   USART2 PA2(TX)/PA3(RX)  ESP32-S3 语音模块 115200  (55AA..BB帧)
 *   USART3 PC10(TX)/PC11(RX) group1 聚合板  115200  (MedNetLink)
 *   USART6 PA0(TX)/PA1(RX)  屏幕板      115200  (JSON命令/数据显示)
 *   USART8 PF7(TX)/PF6(RX)  ESP32 联网模块 115200  (MQTT JSON推送/命令)
 * I2C:
 *   I2C1 PB6(SCL)/PB7(SDA)  SHT30 0x44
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
#define NET_PUSH_PERIOD_MS  300U
#define SHT30_ADDR          0x44U
#define SHT30_I2C_TIMEOUT   10000U

#define LOW_STOCK_COUNT     3        /* 数量低于 3 件触发预警 */

/* 物品配置：每路对应一种耗材，按单件重量/误差换算个数；
 * 坏通道可直接配置固定显示重量和固定件数。 */
#define ITEM_CH_NUM   8U
typedef struct {
    uint16_t    unit_weight_g;
    uint16_t    tolerance_g;
    uint16_t    fixed_weight_g;
    uint8_t     fixed_count;
    const char *name;
    uint8_t     row;   /* 第几排 (1~N) */
    uint8_t     col;   /* 第几个 (1~N) */
} item_cfg_t;
static const item_cfg_t s_item_cfg[ITEM_CH_NUM] = {
    {500,  50,   0,   0, "酒精",             1, 1},   /* ch0 A */
    {310,  30,   0,   0, "开塞露(甘油)",     1, 2},   /* ch1 B */
    {500, 100,   0,   0, "皮肤抑菌粉",       1, 3},   /* ch2 C */
    {100,  20,   0,   0, "碘伏",             1, 4},   /* ch3 D */
    {110,  20,   0,   0, "3%过氧化氢消毒液", 2, 1},   /* ch4 E */
    {  0,   0, 160,   2, "一次性手套",       2, 2},   /* ch5 F */
    {  0,   0, 120,   2, "棉签",             2, 3},   /* ch6 G */
    {500,  50,   0,   0, "生理盐水",         2, 4},   /* ch7 H */
};

/* 前向声明 */
static void wn_send_frame(uint8_t type, const uint8_t *payload, uint8_t len);
static void net_send_str(const char *s);

/* 提前声明 — 供 ISR 函数使用 */
static int32_t  s_weight_g[ITEM_CH_NUM];

/* ================================================================
 * UART 环形缓冲
 * ================================================================ */
static volatile uint8_t  s_voice_rx[RX_RING_SIZE];
static volatile uint16_t s_voice_rx_w = 0U, s_voice_rx_r = 0U;

static volatile uint8_t  s_weight_rx[RX_RING_SIZE];
static volatile uint16_t s_weight_rx_w = 0U, s_weight_rx_r = 0U;

/* ISR 写入接口（非static，供 ch32h417_it.c 调用） */
void voice_rx_isr_byte(uint8_t b) {
    uint16_t n = (uint16_t)((s_voice_rx_w + 1U) % RX_RING_SIZE);
    if(n != s_voice_rx_r) { s_voice_rx[s_voice_rx_w] = b; s_voice_rx_w = n; }
}
void weight_rx_isr_byte(uint8_t b) {
    uint16_t n = (uint16_t)((s_weight_rx_w + 1U) % RX_RING_SIZE);
    if(n != s_weight_rx_r) { s_weight_rx[s_weight_rx_w] = b; s_weight_rx_w = n; }
}

/* 网络/屏幕命令解析（来自 USART6 屏幕板或 USART8 联网模块）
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

static uint8_t ui_ch_to_wn_ch(uint8_t ch) {
    /* Web/UI 显示顺序与 group1/group2 底层通道顺序相反，需要映射回底层 */
    return (ch < 4U) ? (uint8_t)(ch + 4U) : (uint8_t)(ch - 4U);
}

void screen_rx_isr_byte(uint8_t b) {
    if(b == '\n' || b == '\r') {
        if(s_screen_ll > 2) {
            s_screen_line[s_screen_ll] = '\0';
            if(strstr(s_screen_line, "\"tare_clear\"")) {
                wn_send_frame(0x13, 0, 0);  /* MED_NET_MSG_CLEAR_TARE */
                printf("[CMD] clear_tare\r\n");
            } else if(strstr(s_screen_line, "\"tare_ch\"")) {
                int ch = json_int(s_screen_line, "\"ch\"");
                if(ch >= 0 && ch < 8) {
                    uint8_t wn_ch = ui_ch_to_wn_ch((uint8_t)ch);
                    uint8_t p[1] = {wn_ch};
                    wn_send_frame(0x15, p, 1);  /* 单路去皮（group1扩展命令） */
                    printf("[CMD] tare_ch ui=%d wn=%u\r\n", ch, wn_ch);
                }
            } else if(strstr(s_screen_line, "\"calibrate_weight\"")) {
                int ch = json_int(s_screen_line, "\"ch\"");
                int wt = json_int(s_screen_line, "\"weight\"");
                if(ch >= 0 && ch < 8 && wt > 0) {
                    uint8_t wn_ch = ui_ch_to_wn_ch((uint8_t)ch);
                    uint8_t p[3] = {wn_ch,
                                    (uint8_t)(wt & 0xFF),
                                    (uint8_t)((wt >> 8) & 0xFF)};
                    wn_send_frame(0x16, p, 3);  /* 校准命令（group1扩展） */
                    printf("[CMD] calibrate ui=%d wn=%u weight=%dg\r\n", ch, wn_ch, wt);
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

/* ================================================================
 * 会话 & 操作日志
 * ================================================================ */
#define LOG_MAX           32U
#define SESSION_TIMEOUT_MS 120000U

typedef struct {
    char     user[32];
    char     item[32];
    int32_t  taken;        /* 正=取走 */
    uint32_t ts_ms;
} op_log_t;

static op_log_t  s_log[LOG_MAX];
static uint8_t   s_log_head  = 0U;
static uint8_t   s_log_count = 0U;
static char      s_session_user[32] = {0};
static int32_t   s_session_base[ITEM_CH_NUM];
static uint32_t  s_session_start_ms = 0U;
static uint32_t  s_system_ms = 0U;

static void log_append(const char *user, const char *item, int32_t taken)
{
    op_log_t *e = &s_log[s_log_head];
    strncpy(e->user, user, 31); e->user[31] = '\0';
    strncpy(e->item, item, 31); e->item[31] = '\0';
    e->taken  = taken;
    e->ts_ms  = s_system_ms;
    s_log_head = (uint8_t)((s_log_head + 1U) % LOG_MAX);
    if(s_log_count < LOG_MAX) s_log_count++;
    printf("[LOG] %s %s %ld件\r\n", user, item, (long)taken);
}

/* 把最新一条日志推送到联网 ESP32 → MQTT med/cabinet/log */
static void net_push_log(const op_log_t *e)
{
    char buf[200];
    snprintf(buf, sizeof(buf),
        "LOG:{\"user\":\"%s\",\"item\":\"%s\",\"taken\":%ld,\"ts\":%lu}\r\n",
        e->user, e->item, (long)e->taken, (unsigned long)e->ts_ms);
    net_send_str(buf);
}

/* 会话结束：对比基线，生成日志并推送 */
static void session_close(void)
{
    if(s_session_user[0] == '\0') return;
    for(uint8_t i = 0; i < ITEM_CH_NUM; i++) {
        int32_t diff = s_session_base[i] - s_item_count[i]; /* 正=取走，负=补入 */
        if(diff != 0) {
            log_append(s_session_user, s_item_cfg[i].name, diff);
            net_push_log(&s_log[(s_log_head + LOG_MAX - 1U) % LOG_MAX]);
        }
    }
    printf("[SESSION] %s 结束\r\n", s_session_user);
    s_session_user[0] = '\0';
}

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
        int32_t weight = s_weight_g[i];

        if(s_item_cfg[i].fixed_count > 0U) {
            s_weight_g[i] = (int32_t)s_item_cfg[i].fixed_weight_g;
            s_item_count[i] = (int32_t)s_item_cfg[i].fixed_count;
            continue;
        }

        if(weight < 0) weight = 0;
        s_weight_g[i] = weight;

        if(s_item_cfg[i].unit_weight_g == 0U) {
            s_item_count[i] = 0;
            continue;
        }

        if(weight < (int32_t)s_item_cfg[i].unit_weight_g - (int32_t)s_item_cfg[i].tolerance_g) {
            s_item_count[i] = 0;
            continue;
        }

        s_item_count[i] =
            (weight + (int32_t)s_item_cfg[i].tolerance_g) / (int32_t)s_item_cfg[i].unit_weight_g;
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
    uint8_t cfg[3] = {0x01,
                      (uint8_t)(NET_PUSH_PERIOD_MS & 0xFFU),
                      (uint8_t)((NET_PUSH_PERIOD_MS >> 8) & 0xFFU)};
    wn_send_frame(0x11, cfg, 3);           /* MED_NET_MSG_SET_PUSH_CFG */
    printf("[WN] SET_PUSH_CFG sent (%ums)\r\n", (unsigned)NET_PUSH_PERIOD_MS);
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
        /* 接线接反：group2(E~H)接在group1口，group1(A~D)接在group2口
         * 软件交换：收到的 [0..3] 存入 [4..7]，[4..7] 存入 [0..3] */
        uint8_t dst = (i < 4) ? (i + 4) : (i - 4);
        if(dst < ITEM_CH_NUM) {
            s_weight_g[dst] = (int32_t)(
                (uint32_t)p[idx]     | ((uint32_t)p[idx+1] << 8) |
                ((uint32_t)p[idx+2] << 16) | ((uint32_t)p[idx+3] << 24));
        }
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
    case 0x63:  /* AUTH_GREET [uid_h][uid_l][name_len][name...] — 鉴权成功 */
    {
        if(len < 3) break;
        uint8_t nl = data[2];
        if(nl > len - 3U) nl = len - 3U;
        /* 如有未结束会话先结算 */
        session_close();
        /* 开启新会话 */
        memcpy(s_session_user, &data[3], nl);
        s_session_user[nl] = '\0';
        for(uint8_t i = 0; i < ITEM_CH_NUM; i++)
            s_session_base[i] = s_item_count[i];
        s_session_start_ms = s_system_ms;
        printf("[SESSION] %s 刷卡开始\r\n", s_session_user);
        break;
    }
    case 0x06:  /* SESSION_CLOSE — 会话主动结束 */
        session_close();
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
    USART_ITConfig(USART8, USART_IT_RXNE, ENABLE);
    NVIC_EnableIRQ(USART8_IRQn);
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
    printf(" USART6 PA0/PA1   -> 屏幕板\r\n");
    printf(" USART8 PF7/PF6   -> ESP32 联网\r\n");
    printf(" I2C1   PB6/PB7   -> SHT30\r\n");
    printf("================================\r\n");

    usart_init_all();
    i2c1_init();

    /* 先发 HELLO，再使能 group1 推送 */
    Delay_Ms(200);  /* 等 group1 上电稳定 */
    wn_send_frame(0x01, 0, 0);  /* MED_NET_MSG_HELLO_REQ */
    Delay_Ms(50);
    wn_enable_push();

    uint32_t elapsed_ms    = 0U;
    uint32_t net_elapsed   = 0U;
    uint32_t sht_elapsed   = 0U;
    uint32_t wn_hb_elapsed = 0U;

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

        sht_elapsed += MAIN_LOOP_MS;
        if(sht_elapsed >= 5000U) {           /* 每5秒读一次温湿度 */
            sht_elapsed = 0U;
            if(sht30_read(&s_temp_x10, &s_humi_x10)) s_env_valid = 1U;
        }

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

        /* 会话超时自动结算 */
        if(s_session_user[0] != '\0' &&
           (s_system_ms - s_session_start_ms) >= SESSION_TIMEOUT_MS) {
            printf("[SESSION] 超时自动结算\r\n");
            session_close();
        }

        Delay_Ms(MAIN_LOOP_MS);
        s_system_ms += MAIN_LOOP_MS;
    }
}
