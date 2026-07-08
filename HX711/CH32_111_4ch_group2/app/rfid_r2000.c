#include "rfid_r2000.h"
#include "string.h"
#include "stdio.h"

/* 接收缓冲区 */
static uint8_t rx_buffer[RFID_PACKET_LEN];
static uint8_t rx_count = 0;
static bool rx_complete = false;

/* 最新卡号 */
static uint8_t last_card_id[RFID_CARD_ID_LEN];
static bool has_new_card = false;

/* 回调函数 */
static rfid_card_callback_t card_callback = NULL;

/* 统计信息 */
static uint32_t total_cards = 0;
static uint32_t error_count = 0;

/**
 * @brief  计算校验和（取反异或）
 * @param  data: 数据指针
 * @param  len: 数据长度
 * @return 校验和
 */
static uint8_t calculate_checksum(const uint8_t *data, uint8_t len)
{
    uint8_t checksum = 0;
    for(uint8_t i = 0; i < len - 1; i++)
    {
        checksum ^= data[i];
    }
    return ~checksum;  // 取反
}

/**
 * @brief  验证数据包
 * @param  packet: 数据包指针
 * @return true: 有效, false: 无效
 */
static bool validate_packet(const uint8_t *packet)
{
    /* 检查帧头 */
    if(packet[0] != 0x04 || packet[1] != 0x0C ||
       packet[2] != 0x02 || packet[3] != 0x30)
    {
        return false;
    }

    /* 检查状态 */
    if(packet[4] != RFID_STATUS_OK)
    {
        return false;
    }

    /* 检查校验和 */
    uint8_t calc_checksum = calculate_checksum(packet, RFID_PACKET_LEN);
    if(packet[RFID_PACKET_LEN - 1] != calc_checksum)
    {
        return false;
    }

    return true;
}

/**
 * @brief  处理完整的数据包
 */
static void process_packet(void)
{
    if(validate_packet(rx_buffer))
    {
        /* 提取卡号（第7-10字节，索引6-9）*/
        memcpy(last_card_id, &rx_buffer[7], RFID_CARD_ID_LEN);
        has_new_card = true;
        total_cards++;

        printf("[RFID] Card detected: %02X %02X %02X %02X\r\n",
               last_card_id[0], last_card_id[1],
               last_card_id[2], last_card_id[3]);

        /* 调用回调函数 */
        if(card_callback != NULL)
        {
            card_callback(last_card_id);
        }
    }
    else
    {
        error_count++;
        printf("[RFID] Invalid packet\r\n");
    }
}

/**
 * @brief  初始化 RFID 模块
 */
void RFID_Init(void)
{
    GPIO_InitTypeDef GPIO_InitStructure = {0};
    USART_InitTypeDef USART_InitStructure = {0};

    /* 使能时钟 */
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOC, ENABLE);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_UART4, ENABLE);

    /* 配置 UART4 TX (PC10) */
    GPIO_InitStructure.GPIO_Pin = GPIO_Pin_10;
    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_AF_PP;
    GPIO_Init(GPIOC, &GPIO_InitStructure);

    /* 配置 UART4 RX (PC11) */
    GPIO_InitStructure.GPIO_Pin = GPIO_Pin_11;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_IPU;
    GPIO_Init(GPIOC, &GPIO_InitStructure);

    /* 配置 UART4 */
    USART_InitStructure.USART_BaudRate = RFID_UART_BAUD;
    USART_InitStructure.USART_WordLength = USART_WordLength_8b;
    USART_InitStructure.USART_StopBits = USART_StopBits_1;
    USART_InitStructure.USART_Parity = USART_Parity_No;
    USART_InitStructure.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
    USART_InitStructure.USART_Mode = USART_Mode_Rx | USART_Mode_Tx;
    USART_Init(UART4, &USART_InitStructure);

    /* 使能接收中断 */
    USART_ITConfig(UART4, USART_IT_RXNE, ENABLE);

    /* 使能 UART4 */
    USART_Cmd(UART4, ENABLE);

    /* 初始化变量 */
    memset(rx_buffer, 0, sizeof(rx_buffer));
    memset(last_card_id, 0, sizeof(last_card_id));
    rx_count = 0;
    rx_complete = false;
    has_new_card = false;
    card_callback = NULL;
    total_cards = 0;
    error_count = 0;

    printf("[RFID] Initialized on UART4 (PC10/PC11, 115200bps)\r\n");
}

/**
 * @brief  注册卡号读取回调函数
 * @param  callback: 回调函数指针
 */
void RFID_RegisterCallback(rfid_card_callback_t callback)
{
    card_callback = callback;
}

/**
 * @brief  处理接收到的单个字节（在串口中断中调用）
 * @param  byte: 接收到的字节
 */
void RFID_ReceiveByte(uint8_t byte)
{
    rx_buffer[rx_count++] = byte;

    /* 检查是否接收完整（12字节）*/
    if(rx_count >= RFID_PACKET_LEN)
    {
        /* 检查长度字段（第2个字节应该是0x0C=12）*/
        if(rx_buffer[1] == RFID_PACKET_LEN)
        {
            rx_complete = true;
            process_packet();
        }

        /* 重置接收计数 */
        rx_count = 0;
    }
}

/**
 * @brief  读取卡号（轮询方式）
 * @param  card_id: 输出卡号缓冲区（4字节）
 * @return true: 读取成功, false: 无卡或读取失败
 */
bool RFID_ReadCardId(uint8_t *card_id)
{
    if(has_new_card)
    {
        memcpy(card_id, last_card_id, RFID_CARD_ID_LEN);
        has_new_card = false;
        return true;
    }
    return false;
}

/**
 * @brief  检查是否有新卡号
 * @return true: 有新卡号, false: 无新卡号
 */
bool RFID_HasNewCard(void)
{
    return has_new_card;
}

/**
 * @brief  获取最新的卡号
 * @param  card_id: 输出卡号缓冲区（4字节）
 * @return true: 获取成功, false: 无新卡号
 */
bool RFID_GetLastCardId(uint8_t *card_id)
{
    if(has_new_card)
    {
        memcpy(card_id, last_card_id, RFID_CARD_ID_LEN);
        return true;
    }
    return false;
}

/**
 * @brief  清除新卡标志
 */
void RFID_ClearNewCardFlag(void)
{
    has_new_card = false;
}

/**
 * @brief  获取统计信息
 * @param  total_cards: 总读卡次数
 * @param  error_count: 错误次数
 */
void RFID_GetStats(uint32_t *total, uint32_t *errors)
{
    if(total) *total = total_cards;
    if(errors) *errors = error_count;
}
