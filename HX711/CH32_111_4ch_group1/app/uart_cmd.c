#include "uart_cmd.h"
#include "hx711.h"
#include "string.h"
#include <stdlib.h>
/* 串口命令缓冲区 */
static uint8_t uart_rx_buf[UART_CMD_BUF_SIZE];
static uint16_t uart_rx_index = 0;
static uint8_t uart_cmd_ready = 0;

/**
 * @brief  串口命令初始化
 */
void uart_cmd_init(void)
{
    uart_rx_index = 0;
    uart_cmd_ready = 0;
    memset(uart_rx_buf, 0, UART_CMD_BUF_SIZE);
}

/**
 * @brief  串口接收单个字节（在中断中调用）
 * @param  byte: 接收到的字节
 */
void uart_cmd_receive_byte(uint8_t byte)
{
    /* 回显到USART3 */
    USART_SendData(USART3, byte);
    while(USART_GetFlagStatus(USART3, USART_FLAG_TXE) == RESET);

    /* 处理回车换行 */
    if(byte == '\r' || byte == '\n')
    {
        if(uart_rx_index > 0)
        {
            uart_rx_buf[uart_rx_index] = '\0';
            uart_cmd_ready = 1;
            printf("\r\n");
        }
    }
    /* 处理退格 */
    else if(byte == 0x08 || byte == 0x7F)
    {
        if(uart_rx_index > 0)
        {
            uart_rx_index--;
            printf("\b \b");  /* 退格、空格、退格 */
        }
    }
    /* 正常字符 */
    else if(uart_rx_index < UART_CMD_BUF_SIZE - 1)
    {
        uart_rx_buf[uart_rx_index++] = byte;
    }
}

/**
 * @brief  解析并执行命令
 * @param  cmd: 命令字符串
 */
static void uart_cmd_execute(char *cmd)
{
    /* 去除前后空格 */
    while(*cmd == ' ') cmd++;

    printf("[CMD] %s\r\n", cmd);

    /* 命令：tare - 去皮 */
    if(strcmp(cmd, "tare") == 0)
    {
        HX711_Tare();
        printf("[OK] Tare completed\r\n");
    }
    /* 命令：cal <weight> - 校准，例如 cal 100 */
    else if(strncmp(cmd, "cal ", 4) == 0)
    {
        float weight = atof(cmd + 4);
        if(weight > 0)
        {
            HX711_Calibrate(weight);
            printf("[OK] Calibration completed with %.2f g\r\n", weight);
        }
        else
        {
            printf("[ERROR] Invalid weight value\r\n");
        }
    }
    /* 命令：read - 读取当前重量 */
    else if(strcmp(cmd, "read") == 0)
    {
        uint32_t ad = HX711_GetFilteredValue();
        int32_t delta = ad - HX711_GetOffset();
        float weight = (float)delta / HX711_GetScale();
        if(weight < 0) weight = 0;

        int32_t w_int = (int32_t)weight;
        int32_t w_frac = (int32_t)((weight - w_int) * 100);
        if(w_frac < 0) w_frac = -w_frac;

        printf("[HX711] AD=%lu, Weight=%ld.%02ld g\r\n", ad, w_int, w_frac);
    }
    /* 命令：help - 显示帮助 */
    else if(strcmp(cmd, "help") == 0)
    {
        printf("\r\n=== HX711 Command List ===\r\n");
        printf("  tare          - Zero calibration (tare)\r\n");
        printf("  cal <weight>  - Calibrate with known weight (g)\r\n");
        printf("  read          - Read current weight\r\n");
        printf("  help          - Show this help\r\n");
        printf("==========================\r\n\r\n");
    }
    /* 未知命令 */
    else
    {
        printf("[ERROR] Unknown command: %s\r\n", cmd);
        printf("Type 'help' for command list\r\n");
    }
}

/**
 * @brief  串口命令处理（在主循环中调用）
 */
void uart_cmd_process(void)
{
    if(uart_cmd_ready)
    {
        uart_cmd_execute((char *)uart_rx_buf);

        /* 重置缓冲区 */
        uart_rx_index = 0;
        uart_cmd_ready = 0;
        memset(uart_rx_buf, 0, UART_CMD_BUF_SIZE);

        /* 显示提示符 */
        printf("> ");
    }
}
