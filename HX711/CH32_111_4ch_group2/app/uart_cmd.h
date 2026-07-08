#ifndef __UART_CMD_H
#define __UART_CMD_H

#include "debug.h"

/* 串口命令缓冲区大小 */
#define UART_CMD_BUF_SIZE   128

/* 函数声明 */
void uart_cmd_init(void);
void uart_cmd_process(void);
void uart_cmd_receive_byte(uint8_t byte);

#endif /* __UART_CMD_H */
