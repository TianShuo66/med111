#ifndef __MED_NET_LINK_H
#define __MED_NET_LINK_H

#ifdef __cplusplus
extern "C" {
#endif

#include "debug.h"

#define MED_NET_FRAME_HEADER_0      0x5AU
#define MED_NET_FRAME_HEADER_1      0xA5U
#define MED_NET_FRAME_MAX_PAYLOAD   96U
#define MED_NET_PROTOCOL_VERSION    0x01U

#define MED_NET_MSG_HELLO_REQ       0x01U
#define MED_NET_MSG_PING            0x02U
#define MED_NET_MSG_GET_SNAPSHOT    0x10U
#define MED_NET_MSG_SET_PUSH_CFG    0x11U
#define MED_NET_MSG_TARE            0x12U
#define MED_NET_MSG_CLEAR_TARE      0x13U
#define MED_NET_MSG_GET_INFO        0x14U

#define MED_NET_MSG_HELLO_RSP       0x81U
#define MED_NET_MSG_PONG            0x82U
#define MED_NET_MSG_INFO_RSP        0x90U
#define MED_NET_MSG_SNAPSHOT_RSP    0x91U
#define MED_NET_MSG_ACK             0xF0U
#define MED_NET_MSG_ERROR           0xF1U

#define MED_NET_ERR_UNKNOWN_CMD     0x01U
#define MED_NET_ERR_BAD_PAYLOAD     0x02U
#define MED_NET_ERR_CHECKSUM        0x03U
#define MED_NET_ERR_READ_TIMEOUT    0x04U

void med_net_uart_rx_isr_byte(uint8_t byte);

#ifdef __cplusplus
}
#endif

#endif
