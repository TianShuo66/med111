#include "debug.h"
#include "hx711.h"
#include "med_net_link.h"
#include <string.h>

#define FILTER_N                7U
#define IIR_ALPHA               0.15f  /* 指数平滑系数：越小越平滑，响应越慢 */
#define NET_UART_BAUDRATE       115200U
#define NET_RX_RING_SIZE        256U
#define MAIN_LOOP_DELAY_MS      20U
#define SAMPLE_REFRESH_MS       200U
#define DEFAULT_PUSH_PERIOD_MS  300U
#define TEXT_REPORT_PERIOD_MS   1000U
#define OUTPUT_DEADBAND_G       2U     /* 小于该变化量时保持上一帧，抑制末端跳动 */

#define SNAPSHOT_FLAG_TARED     0x01U
#define ACQ_NODE_NAME           "CH32V307_AGG"
#define SLAVE_CH_NUM            4U
#define SLAVE_RX_RING_SIZE      128U

typedef enum
{
    NET_RX_STATE_HEADER_0 = 0,
    NET_RX_STATE_HEADER_1,
    NET_RX_STATE_TYPE,
    NET_RX_STATE_LEN,
    NET_RX_STATE_PAYLOAD,
    NET_RX_STATE_CHECKSUM
} net_rx_state_t;

typedef struct
{
    net_rx_state_t state;
    uint8_t type;
    uint8_t len;
    uint8_t index;
    uint8_t payload[MED_NET_FRAME_MAX_PAYLOAD];
} net_rx_parser_t;

static volatile uint8_t s_net_rx_ring[NET_RX_RING_SIZE];
static volatile uint16_t s_net_rx_write = 0U;
static volatile uint16_t s_net_rx_read = 0U;
static volatile uint32_t s_net_rx_overflow = 0U;

static net_rx_parser_t s_net_parser;

static uint32_t s_last_raw[HX711_CH_NUM];
static int32_t s_last_weight[HX711_CH_NUM];
static int32_t s_runtime_offset[HX711_CH_NUM];
static float   s_runtime_scale[HX711_CH_NUM];  /* 0.0 = 使用默认，非零 = 运行时校准值 */
static uint8_t s_runtime_tared = 0U;
static uint8_t s_push_enabled = 1U;
static uint16_t s_push_period_ms = DEFAULT_PUSH_PERIOD_MS;
static uint16_t s_snapshot_seq = 0U;
static uint32_t s_sample_elapsed_ms = 0U;
static uint32_t s_push_elapsed_ms = 0U;
static uint32_t s_text_elapsed_ms = 0U;
static uint8_t s_latest_valid = 0U;
static uint8_t s_host_link_seen = 0U;

/* 从节点 (group2) 接收环形缓冲区 */
static volatile uint8_t  s_slave_rx_ring[SLAVE_RX_RING_SIZE];
static volatile uint16_t s_slave_rx_write = 0U;
static volatile uint16_t s_slave_rx_read  = 0U;

/* 从节点解析器 */
static net_rx_parser_t s_slave_parser;

/* 从节点最新数据 */
static uint32_t s_remote_raw[SLAVE_CH_NUM];
static int32_t  s_remote_weight[SLAVE_CH_NUM];
static uint8_t  s_remote_valid  = 0U;
static uint8_t  s_remote_tared  = 0U;

/* IIR 低通滤波器状态（本地 4 路） */
static float   s_iir_raw[HX711_CH_NUM];
static uint8_t s_iir_valid = 0U;

/* 输出死区滤波状态（本地 4 路） */
static int32_t s_weight_out[HX711_CH_NUM];
static uint8_t s_weight_out_valid = 0U;

/* ===================== 校准参数 =====================
 * A 通道用 100g 砝码实测标定，灵敏度 658 counts/g
 * B/C/D 暂用相同灵敏度估算，需各自放砝码精确标定
 * =================================================== */
#define CH_A_OFFSET   620320UL
#define CH_A_FULL_AD  686146UL   /* 100g实测 658 c/g，基准修正 */
#define CH_A_FULL_G   100

#define CH_B_OFFSET   16757100UL
#define CH_B_FULL_AD  16779740UL /* 100g实测 226 c/g，基准修正 */
#define CH_B_FULL_G   100

#define CH_C_OFFSET   499693UL
#define CH_C_FULL_AD  522776UL   /* 100g实测 231 c/g，基准修正 */
#define CH_C_FULL_G   100

#define CH_D_OFFSET   362957UL
#define CH_D_FULL_AD  405363UL   /* 100g实测 424 c/g，基准修正 */
#define CH_D_FULL_G   100

static const uint32_t CH_OFFSET[HX711_CH_NUM]  = {
    CH_A_OFFSET, CH_B_OFFSET, CH_C_OFFSET, CH_D_OFFSET
};

static const uint32_t CH_FULL_AD[HX711_CH_NUM] = {
    CH_A_FULL_AD, CH_B_FULL_AD, CH_C_FULL_AD, CH_D_FULL_AD
};

static const uint32_t CH_FULL_G[HX711_CH_NUM]  = {
    CH_A_FULL_G, CH_B_FULL_G, CH_C_FULL_G, CH_D_FULL_G
};

static uint32_t median_avg(uint32_t *buf, uint8_t n);
static void net_uart_init(void);
static void net_parser_reset(void);
static void net_process_rx_bytes(void);
static void net_parse_byte(uint8_t byte);
static void net_handle_frame(uint8_t type, const uint8_t *payload, uint8_t len);
static void net_send_frame(uint8_t type, const uint8_t *payload, uint8_t len);
static void net_send_ack(uint8_t ack_cmd);
static void net_send_error(uint8_t failed_cmd, uint8_t error_code);
static void net_send_hello(void);
static void net_send_info(void);
static void net_send_snapshot(const uint32_t *raw, const int32_t *weight, uint8_t flags);
static uint8_t net_checksum(uint8_t type, uint8_t len, const uint8_t *payload);
static uint8_t net_try_pop_byte(uint8_t *byte);
static void net_uart_send_bytes(const uint8_t *buf, uint16_t len);
static void encode_u16_le(uint8_t *buf, uint16_t value);
static void encode_u32_le(uint8_t *buf, uint32_t value);
static void encode_s32_le(uint8_t *buf, int32_t value);
static void read_filtered_channels(uint32_t filt[HX711_CH_NUM], int32_t grams[HX711_CH_NUM]);
static void apply_runtime_tare(const uint32_t raw[HX711_CH_NUM]);
static void clear_runtime_tare(void);
static void print_text_snapshot(void);
static void mark_host_link_seen(const char *reason);

/* 从节点相关 */
static void slave_uart_init(void);
static void slave_parser_reset(void);
static void slave_send_frame(uint8_t type, const uint8_t *payload, uint8_t len);
static void slave_handle_frame(uint8_t type, const uint8_t *payload, uint8_t len);
static void slave_parse_byte(uint8_t byte);
static void slave_process_rx_bytes(void);

void med_net_uart_rx_isr_byte(uint8_t byte)
{
    uint16_t next_write;

    next_write = (uint16_t)((s_net_rx_write + 1U) % NET_RX_RING_SIZE);
    if(next_write == s_net_rx_read)
    {
        s_net_rx_overflow++;
        return;
    }

    s_net_rx_ring[s_net_rx_write] = byte;
    s_net_rx_write = next_write;
}

void slave_net_uart_rx_isr_byte(uint8_t byte)
{
    uint16_t next_write;

    next_write = (uint16_t)((s_slave_rx_write + 1U) % SLAVE_RX_RING_SIZE);
    if(next_write == s_slave_rx_read)
    {
        return;
    }

    s_slave_rx_ring[s_slave_rx_write] = byte;
    s_slave_rx_write = next_write;
}

static uint32_t median_avg(uint32_t *buf, uint8_t n)
{
    uint8_t i;
    uint8_t j;
    uint32_t tmp;
    uint32_t sum;

    for(i = 0U; i < (uint8_t)(n - 1U); i++)
    {
        for(j = 0U; j < (uint8_t)(n - 1U - i); j++)
        {
            if(buf[j] > buf[j + 1U])
            {
                tmp = buf[j];
                buf[j] = buf[j + 1U];
                buf[j + 1U] = tmp;
            }
        }
    }

    sum = 0U;
    for(i = 1U; i < (uint8_t)(n - 1U); i++)
    {
        sum += buf[i];
    }

    return (sum / (n - 2U));
}

static void net_uart_init(void)
{
    GPIO_InitTypeDef gpio_init = {0};
    USART_InitTypeDef usart_init = {0};

    /* UART4 -> CH32H417 主控
     * PC10: TX
     * PC11: RX
     */
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOC, ENABLE);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_UART4, ENABLE);

    gpio_init.GPIO_Pin = GPIO_Pin_10;
    gpio_init.GPIO_Speed = GPIO_Speed_50MHz;
    gpio_init.GPIO_Mode = GPIO_Mode_AF_PP;
    GPIO_Init(GPIOC, &gpio_init);

    gpio_init.GPIO_Pin = GPIO_Pin_11;
    gpio_init.GPIO_Mode = GPIO_Mode_IN_FLOATING;
    GPIO_Init(GPIOC, &gpio_init);

    usart_init.USART_BaudRate = NET_UART_BAUDRATE;
    usart_init.USART_WordLength = USART_WordLength_8b;
    usart_init.USART_StopBits = USART_StopBits_1;
    usart_init.USART_Parity = USART_Parity_No;
    usart_init.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
    usart_init.USART_Mode = USART_Mode_Rx | USART_Mode_Tx;
    USART_Init(UART4, &usart_init);

    USART_ITConfig(UART4, USART_IT_RXNE, ENABLE);
    NVIC_EnableIRQ(UART4_IRQn);
    USART_Cmd(UART4, ENABLE);
}

static void net_parser_reset(void)
{
    memset(&s_net_parser, 0, sizeof(s_net_parser));
    s_net_parser.state = NET_RX_STATE_HEADER_0;
}

static uint8_t net_try_pop_byte(uint8_t *byte)
{
    if(s_net_rx_read == s_net_rx_write)
    {
        return 0U;
    }

    *byte = s_net_rx_ring[s_net_rx_read];
    s_net_rx_read = (uint16_t)((s_net_rx_read + 1U) % NET_RX_RING_SIZE);
    return 1U;
}

static uint8_t net_checksum(uint8_t type, uint8_t len, const uint8_t *payload)
{
    uint8_t checksum;
    uint8_t i;

    checksum = (uint8_t)(type ^ len);
    for(i = 0U; i < len; i++)
    {
        checksum ^= payload[i];
    }

    return checksum;
}

static void net_uart_send_bytes(const uint8_t *buf, uint16_t len)
{
    uint16_t i;

    for(i = 0U; i < len; i++)
    {
        USART_SendData(UART4, buf[i]);
        while(USART_GetFlagStatus(UART4, USART_FLAG_TXE) == RESET)
        {
        }
    }
}

static void net_send_frame(uint8_t type, const uint8_t *payload, uint8_t len)
{
    uint8_t frame[MED_NET_FRAME_MAX_PAYLOAD + 5U];
    uint16_t frame_len;

    if(len > MED_NET_FRAME_MAX_PAYLOAD)
    {
        return;
    }

    frame[0] = MED_NET_FRAME_HEADER_0;
    frame[1] = MED_NET_FRAME_HEADER_1;
    frame[2] = type;
    frame[3] = len;
    if((len > 0U) && (payload != 0))
    {
        memcpy(&frame[4], payload, len);
    }
    frame[4U + len] = net_checksum(type, len, payload);

    frame_len = (uint16_t)(5U + len);
    net_uart_send_bytes(frame, frame_len);
}

static void net_send_ack(uint8_t ack_cmd)
{
    uint8_t payload[1];

    payload[0] = ack_cmd;
    net_send_frame(MED_NET_MSG_ACK, payload, 1U);
}

static void net_send_error(uint8_t failed_cmd, uint8_t error_code)
{
    uint8_t payload[2];

    payload[0] = failed_cmd;
    payload[1] = error_code;
    net_send_frame(MED_NET_MSG_ERROR, payload, 2U);
}

static void net_send_hello(void)
{
    uint8_t payload[4];

    payload[0] = MED_NET_PROTOCOL_VERSION;
    payload[1] = (uint8_t)(HX711_CH_NUM + SLAVE_CH_NUM);
    payload[2] = 0x01U; /* bit0: host uart active */
    payload[3] = 0x00U; /* no secondary uart role */

    net_send_frame(MED_NET_MSG_HELLO_RSP, payload, sizeof(payload));
}

static void encode_u16_le(uint8_t *buf, uint16_t value)
{
    buf[0] = (uint8_t)(value & 0xFFU);
    buf[1] = (uint8_t)((value >> 8) & 0xFFU);
}

static void encode_u32_le(uint8_t *buf, uint32_t value)
{
    buf[0] = (uint8_t)(value & 0xFFU);
    buf[1] = (uint8_t)((value >> 8) & 0xFFU);
    buf[2] = (uint8_t)((value >> 16) & 0xFFU);
    buf[3] = (uint8_t)((value >> 24) & 0xFFU);
}

static void encode_s32_le(uint8_t *buf, int32_t value)
{
    buf[0] = (uint8_t)(value & 0xFF);
    buf[1] = (uint8_t)((value >> 8) & 0xFF);
    buf[2] = (uint8_t)((value >> 16) & 0xFF);
    buf[3] = (uint8_t)((value >> 24) & 0xFF);
}

static void net_send_info(void)
{
    uint8_t payload[8];

    payload[0] = MED_NET_PROTOCOL_VERSION;
    payload[1] = (uint8_t)(HX711_CH_NUM + SLAVE_CH_NUM);
    payload[2] = FILTER_N;
    payload[3] = s_push_enabled;
    encode_u16_le(&payload[4], s_push_period_ms);
    payload[6] = s_runtime_tared;
    payload[7] = (uint8_t)(s_net_rx_overflow > 0U ? 1U : 0U);

    net_send_frame(MED_NET_MSG_INFO_RSP, payload, sizeof(payload));
}

static void net_send_snapshot(const uint32_t *raw, const int32_t *weight, uint8_t flags)
{
    uint8_t payload[MED_NET_FRAME_MAX_PAYLOAD];
    uint8_t index;
    uint8_t channel;
    uint8_t combined_flags;

    combined_flags = flags | (s_remote_tared ? SNAPSHOT_FLAG_TARED : 0U);

    payload[0] = (uint8_t)(s_snapshot_seq & 0xFFU);
    payload[1] = (uint8_t)((s_snapshot_seq >> 8) & 0xFFU);
    payload[2] = (uint8_t)(HX711_CH_NUM + SLAVE_CH_NUM);
    payload[3] = FILTER_N;
    payload[4] = combined_flags;

    index = 5U;
    for(channel = 0U; channel < HX711_CH_NUM; channel++)
    {
        encode_u32_le(&payload[index], raw[channel]);
        index = (uint8_t)(index + 4U);
    }
    for(channel = 0U; channel < SLAVE_CH_NUM; channel++)
    {
        encode_u32_le(&payload[index], s_remote_raw[channel]);
        index = (uint8_t)(index + 4U);
    }
    for(channel = 0U; channel < HX711_CH_NUM; channel++)
    {
        encode_s32_le(&payload[index], weight[channel]);
        index = (uint8_t)(index + 4U);
    }
    for(channel = 0U; channel < SLAVE_CH_NUM; channel++)
    {
        encode_s32_le(&payload[index], s_remote_weight[channel]);
        index = (uint8_t)(index + 4U);
    }

    net_send_frame(MED_NET_MSG_SNAPSHOT_RSP, payload, index);
    s_snapshot_seq++;
}

static void read_filtered_channels(uint32_t filt[HX711_CH_NUM], int32_t grams[HX711_CH_NUM])
{
    uint32_t buf[HX711_CH_NUM][FILTER_N];
    uint32_t raw[HX711_CH_NUM];
    uint8_t k;
    uint8_t ch;

    for(k = 0U; k < FILTER_N; k++)
    {
        HX711_Read8ch(raw);
        for(ch = 0U; ch < HX711_CH_NUM; ch++)
        {
            buf[ch][k] = raw[ch];
        }
    }

    for(ch = 0U; ch < HX711_CH_NUM; ch++)
    {
        uint32_t median;
        int32_t effective_offset;
        int32_t delta;
        int32_t weight_int;
        float scale;

        median = median_avg(buf[ch], FILTER_N);

        /* IIR 低通：首次直接赋值，后续指数平滑 */
        if(s_iir_valid == 0U)
        {
            s_iir_raw[ch] = (float)median;
        }
        else
        {
            s_iir_raw[ch] = IIR_ALPHA * (float)median
                          + (1.0f - IIR_ALPHA) * s_iir_raw[ch];
        }
        filt[ch] = (uint32_t)s_iir_raw[ch];

        effective_offset = (int32_t)CH_OFFSET[ch] + s_runtime_offset[ch];
        delta = (int32_t)filt[ch] - effective_offset;
        /* 运行时校准比例优先，否则用烧录参数 */
        if(s_runtime_scale[ch] > 0.001f)
            scale = s_runtime_scale[ch];
        else
            scale = (float)(CH_FULL_AD[ch] - CH_OFFSET[ch]) / (float)CH_FULL_G[ch];

        if(scale > 0.001f)
        {
            weight_int = (int32_t)(delta / scale);
        }
        else
        {
            weight_int = 0;
        }

        if(weight_int < 0)
        {
            weight_int = 0;
        }

        if(s_weight_out_valid == 0U)
        {
            s_weight_out[ch] = weight_int;
        }
        else
        {
            int32_t diff = weight_int - s_weight_out[ch];
            if(diff < 0) diff = -diff;
            if(diff > (int32_t)OUTPUT_DEADBAND_G)
            {
                s_weight_out[ch] = weight_int;
            }
        }
        grams[ch] = s_weight_out[ch];
    }
    s_iir_valid = 1U;
    s_weight_out_valid = 1U;
}

static void apply_runtime_tare(const uint32_t raw[HX711_CH_NUM])
{
    uint8_t ch;

    for(ch = 0U; ch < HX711_CH_NUM; ch++)
    {
        s_runtime_offset[ch] = (int32_t)raw[ch] - (int32_t)CH_OFFSET[ch];
    }
    s_runtime_tared = 1U;
}

static void clear_runtime_tare(void)
{
    memset(s_runtime_offset, 0, sizeof(s_runtime_offset));
    s_runtime_tared = 0U;
}

/* ===== 从节点 (group2) 通信 — USART3 PB10/PB11 ===== */

static void slave_uart_init(void)
{
    GPIO_InitTypeDef gpio_init = {0};
    USART_InitTypeDef usart_init = {0};

    /* USART3 TX=PB10, RX=PB11 -> group2 */
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB, ENABLE);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_USART3, ENABLE);

    gpio_init.GPIO_Pin = GPIO_Pin_10;
    gpio_init.GPIO_Speed = GPIO_Speed_50MHz;
    gpio_init.GPIO_Mode = GPIO_Mode_AF_PP;
    GPIO_Init(GPIOB, &gpio_init);

    gpio_init.GPIO_Pin = GPIO_Pin_11;
    gpio_init.GPIO_Mode = GPIO_Mode_IN_FLOATING;
    GPIO_Init(GPIOB, &gpio_init);

    usart_init.USART_BaudRate = NET_UART_BAUDRATE;
    usart_init.USART_WordLength = USART_WordLength_8b;
    usart_init.USART_StopBits = USART_StopBits_1;
    usart_init.USART_Parity = USART_Parity_No;
    usart_init.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
    usart_init.USART_Mode = USART_Mode_Rx | USART_Mode_Tx;
    USART_Init(USART3, &usart_init);

    USART_ITConfig(USART3, USART_IT_RXNE, ENABLE);
    NVIC_EnableIRQ(USART3_IRQn);
    USART_Cmd(USART3, ENABLE);
}

static void slave_parser_reset(void)
{
    memset(&s_slave_parser, 0, sizeof(s_slave_parser));
    s_slave_parser.state = NET_RX_STATE_HEADER_0;
}

static void slave_send_frame(uint8_t type, const uint8_t *payload, uint8_t len)
{
    uint8_t frame[MED_NET_FRAME_MAX_PAYLOAD + 5U];
    uint16_t i;

    if(len > MED_NET_FRAME_MAX_PAYLOAD)
    {
        return;
    }

    frame[0] = MED_NET_FRAME_HEADER_0;
    frame[1] = MED_NET_FRAME_HEADER_1;
    frame[2] = type;
    frame[3] = len;
    if((len > 0U) && (payload != 0))
    {
        memcpy(&frame[4], payload, len);
    }
    frame[4U + len] = net_checksum(type, len, payload);

    for(i = 0U; i < (uint16_t)(5U + len); i++)
    {
        USART_SendData(USART3, frame[i]);
        while(USART_GetFlagStatus(USART3, USART_FLAG_TXE) == RESET) {}
    }
}

static void slave_handle_frame(uint8_t type, const uint8_t *payload, uint8_t len)
{
    uint8_t ch;
    uint8_t idx;

    if(type != MED_NET_MSG_SNAPSHOT_RSP)
    {
        return;
    }
    /* 最小 payload: seq(2) + ch_num(1) + filter_n(1) + flags(1) + raw(4*4) + weight(4*4) = 37 */
    if(len < (uint8_t)(5U + SLAVE_CH_NUM * 8U))
    {
        return;
    }

    idx = 5U;
    for(ch = 0U; ch < SLAVE_CH_NUM; ch++)
    {
        s_remote_raw[ch] = (uint32_t)payload[idx]
                         | ((uint32_t)payload[idx + 1U] << 8)
                         | ((uint32_t)payload[idx + 2U] << 16)
                         | ((uint32_t)payload[idx + 3U] << 24);
        idx = (uint8_t)(idx + 4U);
    }
    for(ch = 0U; ch < SLAVE_CH_NUM; ch++)
    {
        s_remote_weight[ch] = (int32_t)(
            (uint32_t)payload[idx]
            | ((uint32_t)payload[idx + 1U] << 8)
            | ((uint32_t)payload[idx + 2U] << 16)
            | ((uint32_t)payload[idx + 3U] << 24));
        idx = (uint8_t)(idx + 4U);
    }
    s_remote_tared = (payload[4] & 0x01U) ? 1U : 0U;
    s_remote_valid = 1U;
}

static void slave_parse_byte(uint8_t byte)
{
    switch(s_slave_parser.state)
    {
        case NET_RX_STATE_HEADER_0:
            if(byte == MED_NET_FRAME_HEADER_0)
            {
                s_slave_parser.state = NET_RX_STATE_HEADER_1;
            }
            break;
        case NET_RX_STATE_HEADER_1:
            if(byte == MED_NET_FRAME_HEADER_1)
            {
                s_slave_parser.state = NET_RX_STATE_TYPE;
            }
            else
            {
                slave_parser_reset();
            }
            break;
        case NET_RX_STATE_TYPE:
            s_slave_parser.type = byte;
            s_slave_parser.state = NET_RX_STATE_LEN;
            break;
        case NET_RX_STATE_LEN:
            s_slave_parser.len = byte;
            s_slave_parser.index = 0U;
            if(s_slave_parser.len > MED_NET_FRAME_MAX_PAYLOAD)
            {
                slave_parser_reset();
            }
            else if(s_slave_parser.len == 0U)
            {
                s_slave_parser.state = NET_RX_STATE_CHECKSUM;
            }
            else
            {
                s_slave_parser.state = NET_RX_STATE_PAYLOAD;
            }
            break;
        case NET_RX_STATE_PAYLOAD:
            s_slave_parser.payload[s_slave_parser.index++] = byte;
            if(s_slave_parser.index >= s_slave_parser.len)
            {
                s_slave_parser.state = NET_RX_STATE_CHECKSUM;
            }
            break;
        case NET_RX_STATE_CHECKSUM:
            if(byte == net_checksum(s_slave_parser.type, s_slave_parser.len, s_slave_parser.payload))
            {
                slave_handle_frame(s_slave_parser.type, s_slave_parser.payload, s_slave_parser.len);
            }
            slave_parser_reset();
            break;
        default:
            slave_parser_reset();
            break;
    }
}

static void slave_process_rx_bytes(void)
{
    uint8_t byte;

    while(s_slave_rx_read != s_slave_rx_write)
    {
        byte = s_slave_rx_ring[s_slave_rx_read];
        s_slave_rx_read = (uint16_t)((s_slave_rx_read + 1U) % SLAVE_RX_RING_SIZE);
        slave_parse_byte(byte);
    }
}

static void print_text_snapshot(void)
{
    printf("[%s] ", ACQ_NODE_NAME);
    printf("A:%ldg(raw=%lu) ", (long)s_last_weight[0], (unsigned long)s_last_raw[0]);
    printf("B:%ldg(raw=%lu) ", (long)s_last_weight[1], (unsigned long)s_last_raw[1]);
    printf("C:%ldg(raw=%lu) ", (long)s_last_weight[2], (unsigned long)s_last_raw[2]);
    printf("D:%ldg(raw=%lu) ", (long)s_last_weight[3], (unsigned long)s_last_raw[3]);

    if(s_remote_valid != 0U)
    {
        printf("E:%ldg(raw=%lu) ", (long)s_remote_weight[0], (unsigned long)s_remote_raw[0]);
        printf("F:%ldg(raw=%lu) ", (long)s_remote_weight[1], (unsigned long)s_remote_raw[1]);
        printf("G:%ldg(raw=%lu) ", (long)s_remote_weight[2], (unsigned long)s_remote_raw[2]);
        printf("H:%ldg(raw=%lu)", (long)s_remote_weight[3], (unsigned long)s_remote_raw[3]);
    }
    else
    {
        printf("E~H:waiting");
    }

    if(s_runtime_tared != 0U)
    {
        printf(" [tared]");
    }

    printf("\r\n");
}

static void mark_host_link_seen(const char *reason)
{
    if(s_host_link_seen == 0U)
    {
        s_host_link_seen = 1U;
        printf("[HOST] link active on USART3, first cmd=%s\r\n", reason);
    }
}

static void net_handle_frame(uint8_t type, const uint8_t *payload, uint8_t len)
{
    switch(type)
    {
        case MED_NET_MSG_HELLO_REQ:
            mark_host_link_seen("HELLO");
            net_send_hello();
            net_send_info();
            break;

        case MED_NET_MSG_PING:
            mark_host_link_seen("PING");
            net_send_frame(MED_NET_MSG_PONG, 0, 0U);
            break;

        case MED_NET_MSG_GET_SNAPSHOT:
            mark_host_link_seen("GET_SNAPSHOT");
            read_filtered_channels(s_last_raw, s_last_weight);
            s_latest_valid = 1U;
            net_send_snapshot(s_last_raw, s_last_weight,
                (uint8_t)(s_runtime_tared ? SNAPSHOT_FLAG_TARED : 0U));
            break;

        case MED_NET_MSG_SET_PUSH_CFG:
            mark_host_link_seen("SET_PUSH_CFG");
            if(len < 3U)
            {
                net_send_error(type, MED_NET_ERR_BAD_PAYLOAD);
                break;
            }

            s_push_enabled = payload[0] ? 1U : 0U;
            s_push_period_ms = (uint16_t)payload[1] | (uint16_t)((uint16_t)payload[2] << 8);
            if((s_push_enabled != 0U) && (s_push_period_ms < 200U))
            {
                s_push_period_ms = DEFAULT_PUSH_PERIOD_MS;
            }
            s_push_elapsed_ms = 0U;
            net_send_ack(type);
            net_send_info();
            break;

        case MED_NET_MSG_TARE:
            mark_host_link_seen("TARE");
            slave_send_frame(MED_NET_MSG_TARE, 0, 0U);
            read_filtered_channels(s_last_raw, s_last_weight);
            apply_runtime_tare(s_last_raw);
            read_filtered_channels(s_last_raw, s_last_weight);
            s_latest_valid = 1U;
            net_send_ack(type);
            net_send_snapshot(s_last_raw, s_last_weight, SNAPSHOT_FLAG_TARED);
            break;

        case MED_NET_MSG_CLEAR_TARE:
            mark_host_link_seen("CLEAR_TARE");
            slave_send_frame(MED_NET_MSG_CLEAR_TARE, 0, 0U);
            clear_runtime_tare();
            read_filtered_channels(s_last_raw, s_last_weight);
            s_latest_valid = 1U;
            net_send_ack(type);
            net_send_snapshot(s_last_raw, s_last_weight, 0U);
            break;

        case MED_NET_MSG_GET_INFO:
            mark_host_link_seen("GET_INFO");
            net_send_info();
            break;

        case 0x15U:  /* TARE_CH — 单路去皮 */
            if(len >= 1U)
            {
                uint8_t ch = payload[0];
                if(ch < HX711_CH_NUM)
                {
                    /* 本地通道 */
                    uint32_t tmp_raw[HX711_CH_NUM];
                    int32_t  tmp_w[HX711_CH_NUM];
                    read_filtered_channels(tmp_raw, tmp_w);
                    s_runtime_offset[ch] = (int32_t)tmp_raw[ch] - (int32_t)CH_OFFSET[ch];
                    s_runtime_tared = 1U;
                    net_send_ack(type);
                }
                else if(ch < HX711_CH_NUM + SLAVE_CH_NUM)
                {
                    /* 远端通道：转发到 group2 的对应本地通道 */
                    uint8_t slave_payload[1] = {(uint8_t)(ch - HX711_CH_NUM)};
                    slave_send_frame(0x15U, slave_payload, 1U);
                    net_send_ack(type);
                }
            }
            break;

        case 0x16U:  /* CALIBRATE_CH — 运行时校准 */
            /* payload: ch(1) weight_lo(1) weight_hi(1) */
            if(len >= 3U)
            {
                uint8_t  ch       = payload[0];
                uint16_t known_g  = (uint16_t)payload[1] | ((uint16_t)payload[2] << 8);
                if(ch < HX711_CH_NUM && known_g > 0U)
                {
                    uint32_t tmp_raw[HX711_CH_NUM];
                    int32_t  tmp_w[HX711_CH_NUM];
                    read_filtered_channels(tmp_raw, tmp_w);
                    int32_t eff_off = (int32_t)CH_OFFSET[ch] + s_runtime_offset[ch];
                    int32_t delta   = (int32_t)tmp_raw[ch] - eff_off;
                    if(delta > 0)
                    {
                        s_runtime_scale[ch] = (float)delta / (float)known_g;
                        net_send_ack(type);
                    }
                    else
                    {
                        net_send_error(type, MED_NET_ERR_BAD_PAYLOAD);
                    }
                }
                else if(ch < HX711_CH_NUM + SLAVE_CH_NUM && known_g > 0U)
                {
                    uint8_t slave_payload[3] = {
                        (uint8_t)(ch - HX711_CH_NUM),
                        (uint8_t)(known_g & 0xFFU),
                        (uint8_t)((known_g >> 8) & 0xFFU)
                    };
                    slave_send_frame(0x16U, slave_payload, 3U);
                    net_send_ack(type);
                }
            }
            break;

        default:
            net_send_error(type, MED_NET_ERR_UNKNOWN_CMD);
            break;
    }
}

static void net_parse_byte(uint8_t byte)
{
    switch(s_net_parser.state)
    {
        case NET_RX_STATE_HEADER_0:
            if(byte == MED_NET_FRAME_HEADER_0)
            {
                s_net_parser.state = NET_RX_STATE_HEADER_1;
            }
            break;

        case NET_RX_STATE_HEADER_1:
            if(byte == MED_NET_FRAME_HEADER_1)
            {
                s_net_parser.state = NET_RX_STATE_TYPE;
            }
            else
            {
                net_parser_reset();
            }
            break;

        case NET_RX_STATE_TYPE:
            s_net_parser.type = byte;
            s_net_parser.state = NET_RX_STATE_LEN;
            break;

        case NET_RX_STATE_LEN:
            s_net_parser.len = byte;
            s_net_parser.index = 0U;
            if(s_net_parser.len > MED_NET_FRAME_MAX_PAYLOAD)
            {
                net_parser_reset();
            }
            else if(s_net_parser.len == 0U)
            {
                s_net_parser.state = NET_RX_STATE_CHECKSUM;
            }
            else
            {
                s_net_parser.state = NET_RX_STATE_PAYLOAD;
            }
            break;

        case NET_RX_STATE_PAYLOAD:
            s_net_parser.payload[s_net_parser.index++] = byte;
            if(s_net_parser.index >= s_net_parser.len)
            {
                s_net_parser.state = NET_RX_STATE_CHECKSUM;
            }
            break;

        case NET_RX_STATE_CHECKSUM:
            if(byte == net_checksum(s_net_parser.type, s_net_parser.len, s_net_parser.payload))
            {
                net_handle_frame(s_net_parser.type, s_net_parser.payload, s_net_parser.len);
            }
            else
            {
                net_send_error(s_net_parser.type, MED_NET_ERR_CHECKSUM);
            }
            net_parser_reset();
            break;

        default:
            net_parser_reset();
            break;
    }
}

static void net_process_rx_bytes(void)
{
    uint8_t byte;

    while(net_try_pop_byte(&byte) != 0U)
    {
        net_parse_byte(byte);
    }
}

int main(void)
{
    NVIC_PriorityGroupConfig(NVIC_PriorityGroup_2);
    SystemCoreClockUpdate();
    Delay_Init();
    USART_Printf_Init(115200);

    printf("\r\n");
    printf("=================================\r\n");
    printf(" MED111 CH32 4ch aggregator\r\n");
    printf(" Debug UART : USART1\r\n");
    printf(" Serial Tool: PA9(TX) -> USB-TTL RX\r\n");
    printf(" Host MCU   : UART4  PC10/PC11 -> main controller\r\n");
    printf(" Slave node : USART3 PB10/PB11 -> group2\r\n");
    printf(" Node Name  : %s\r\n", ACQ_NODE_NAME);
    printf(" HX711 A    : SCK=PA1 DOUT=PA2\r\n");
    printf(" HX711 B    : SCK=PA3 DOUT=PA4\r\n");
    printf(" HX711 C    : SCK=PA5 DOUT=PA6\r\n");
    printf(" HX711 D    : SCK=PA7 DOUT=PB0\r\n");
    printf("=================================\r\n");
    printf("SystemClk: %d Hz\r\n", SystemCoreClock);

    memset(s_last_raw, 0, sizeof(s_last_raw));
    memset(s_weight_out, 0, sizeof(s_weight_out));
    memset(s_last_weight, 0, sizeof(s_last_weight));
    memset(s_runtime_offset, 0, sizeof(s_runtime_offset));
    memset(s_runtime_scale, 0, sizeof(s_runtime_scale));
    memset(s_remote_raw, 0, sizeof(s_remote_raw));
    memset(s_remote_weight, 0, sizeof(s_remote_weight));

    HX711_Init();
    net_uart_init();
    net_parser_reset();
    slave_uart_init();
    slave_parser_reset();

    read_filtered_channels(s_last_raw, s_last_weight);
    s_latest_valid = 1U;
    print_text_snapshot();

    while(1)
    {
        net_process_rx_bytes();
        slave_process_rx_bytes();

        if(s_sample_elapsed_ms >= SAMPLE_REFRESH_MS)
        {
            s_sample_elapsed_ms = 0U;
            read_filtered_channels(s_last_raw, s_last_weight);
            s_latest_valid = 1U;
        }

        if((s_push_enabled != 0U) && (s_push_elapsed_ms >= s_push_period_ms))
        {
            s_push_elapsed_ms = 0U;
            if(s_latest_valid != 0U)
            {
                net_send_snapshot(s_last_raw, s_last_weight,
                    (uint8_t)(s_runtime_tared ? SNAPSHOT_FLAG_TARED : 0U));
            }
        }

        if((s_latest_valid != 0U) && (s_text_elapsed_ms >= TEXT_REPORT_PERIOD_MS))
        {
            s_text_elapsed_ms = 0U;
            print_text_snapshot();
        }

        Delay_Ms(MAIN_LOOP_DELAY_MS);
        s_sample_elapsed_ms += MAIN_LOOP_DELAY_MS;
        s_push_elapsed_ms += MAIN_LOOP_DELAY_MS;
        s_text_elapsed_ms += MAIN_LOOP_DELAY_MS;
    }
}
