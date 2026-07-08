#include "app_mqtt.h"
#include "string.h"
#include "wchnet.h"   // 必须加！定义了WCHNETTIMERPERIOD等所有宏
#include "eth_driver.h"
#include "MQTTPacket.h"
#include <stdlib.h>
/* 网络配置 */
#define DEVICE_IP_0             192
#define DEVICE_IP_1             168
#define DEVICE_IP_2             1
#define DEVICE_IP_3             100

#define GATEWAY_IP_0            192
#define GATEWAY_IP_1            168
#define GATEWAY_IP_2            1
#define GATEWAY_IP_3            1

#define SUBNET_MASK_0           255
#define SUBNET_MASK_1           255
#define SUBNET_MASK_2           255
#define SUBNET_MASK_3           0

#define MQTT_RECV_BUF_SIZE      1024
#define MQTT_SEND_BUF_SIZE      1024

/* MQTT内部状态 */
static mqtt_state_t s_mqtt_state = MQTT_STATE_IDLE;
static uint8_t s_socket_id = 0;
static uint8_t s_mac_addr[6];
static uint8_t s_recv_buf[MQTT_RECV_BUF_SIZE];
static uint8_t s_msg_buf[MQTT_RECV_BUF_SIZE];
static uint16_t s_packet_id = 1;
static mqtt_msg_callback_t s_msg_callback = NULL;

/* 网络配置参数 */
static uint8_t s_device_ip[4] = {DEVICE_IP_0, DEVICE_IP_1, DEVICE_IP_2, DEVICE_IP_3};
static uint8_t s_gateway_ip[4] = {GATEWAY_IP_0, GATEWAY_IP_1, GATEWAY_IP_2, GATEWAY_IP_3};
static uint8_t s_subnet_mask[4] = {SUBNET_MASK_0, SUBNET_MASK_1, SUBNET_MASK_2, SUBNET_MASK_3};
static uint8_t s_server_ip[4] = {MQTT_SERVER_IP_0, MQTT_SERVER_IP_1, MQTT_SERVER_IP_2, MQTT_SERVER_IP_3};

/* 内部函数声明 */
static void mqtt_network_init(void);
static void mqtt_connect_server(void);
static void mqtt_send_connect(void);
static void mqtt_send_packet(uint8_t *buf, uint32_t len);
static void mqtt_handle_message(uint8_t *buf, uint32_t len);
void WCHNET_HandleGlobalInt(void);

/*********************************************************************
 * @fn      app_mqtt_init
 *
 * @brief   初始化MQTT应用层
 *
 * @return  none
 */
void app_mqtt_init(void)
{
    printf("[mqtt] Initializing...\r\n");

    s_mqtt_state = MQTT_STATE_IDLE;
    s_packet_id = 1;
    s_msg_callback = NULL;

    /* 初始化网络 */
    mqtt_network_init();

    /* 连接MQTT服务器 */
    mqtt_connect_server();

    s_mqtt_state = MQTT_STATE_CONNECTING;

    printf("[mqtt] Init done\r\n");
}

/*********************************************************************
 * @fn      app_mqtt_deinit
 *
 * @brief   反初始化MQTT应用层
 *
 * @return  none
 */
void app_mqtt_deinit(void)
{
    uint8_t buf[50];
    uint32_t len;

    if(s_mqtt_state >= MQTT_STATE_CONNECTED)
    {
        /* 发送MQTT断开连接 */
        len = MQTTSerialize_disconnect(buf, sizeof(buf));
        mqtt_send_packet(buf, len);

        /* 关闭Socket */
        WCHNET_SocketClose(s_socket_id, TCP_CLOSE_NORMAL);
    }

    s_mqtt_state = MQTT_STATE_IDLE;
    printf("[mqtt] Deinitialized\r\n");
}

/*********************************************************************
 * @fn      app_mqtt_get_state
 *
 * @brief   获取MQTT连接状态
 *
 * @return  mqtt_state_t
 */
mqtt_state_t app_mqtt_get_state(void)
{
    return s_mqtt_state;
}

/*********************************************************************
 * @fn      app_mqtt_is_connected
 *
 * @brief   检查MQTT是否已连接
 *
 * @return  1-已连接, 0-未连接
 */
uint8_t app_mqtt_is_connected(void)
{
    return (s_mqtt_state == MQTT_STATE_READY) ? 1 : 0;
}

/*********************************************************************
 * @fn      app_mqtt_publish
 *
 * @brief   发布MQTT消息（默认QoS 0）
 *
 * @param   topic - 主题
 *          payload - 消息内容
 *
 * @return  none
 */
void app_mqtt_publish(const char *topic, const char *payload)
{
    app_mqtt_publish_qos(topic, payload, MQTT_QOS);
}

/*********************************************************************
 * @fn      app_mqtt_publish_qos
 *
 * @brief   发布MQTT消息（指定QoS）
 *
 * @param   topic - 主题
 *          payload - 消息内容
 *          qos - 服务质量
 *
 * @return  none
 */
void app_mqtt_publish_qos(const char *topic, const char *payload, int qos)
{
    MQTTString topic_string = MQTTString_initializer;
    uint32_t payload_len;
    uint32_t len;
    uint8_t buf[MQTT_SEND_BUF_SIZE];

    if(s_mqtt_state != MQTT_STATE_READY)
    {
        printf("[mqtt] Not ready, state=%d\r\n", s_mqtt_state);
        return;
    }

    topic_string.cstring = (char *)topic;
    payload_len = strlen(payload);

    len = MQTTSerialize_publish(buf, sizeof(buf), 0, qos, 0,
                                 s_packet_id++, topic_string,
                                 (unsigned char *)payload, payload_len);

    mqtt_send_packet(buf, len);

    printf("[mqtt] Published to '%s': %s\r\n", topic, payload);
}

/*********************************************************************
 * @fn      app_mqtt_subscribe
 *
 * @brief   订阅MQTT主题
 *
 * @param   topic - 主题
 *          qos - 服务质量
 *
 * @return  none
 */
void app_mqtt_subscribe(const char *topic, int qos)
{
    MQTTString topic_string = MQTTString_initializer;
    uint32_t len;
    uint8_t buf[200];

    if(s_mqtt_state < MQTT_STATE_CONNECTED)
    {
        printf("[mqtt] Not connected\r\n");
        return;
    }

    topic_string.cstring = (char *)topic;
    len = MQTTSerialize_subscribe(buf, sizeof(buf), 0, s_packet_id++,
                                   1, &topic_string, &qos);

    mqtt_send_packet(buf, len);
    s_mqtt_state = MQTT_STATE_SUBSCRIBING;

    printf("[mqtt] Subscribing to '%s'\r\n", topic);
}

/*********************************************************************
 * @fn      app_mqtt_unsubscribe
 *
 * @brief   取消订阅MQTT主题
 *
 * @param   topic - 主题
 *
 * @return  none
 */
void app_mqtt_unsubscribe(const char *topic)
{
    MQTTString topic_string = MQTTString_initializer;
    uint32_t len;
    uint8_t buf[200];

    if(s_mqtt_state != MQTT_STATE_READY)
    {
        return;
    }

    topic_string.cstring = (char *)topic;
    len = MQTTSerialize_unsubscribe(buf, sizeof(buf), 0, s_packet_id++,
                                     1, &topic_string);

    mqtt_send_packet(buf, len);

    printf("[mqtt] Unsubscribed from '%s'\r\n", topic);
}

/*********************************************************************
 * @fn      app_mqtt_register_callback
 *
 * @brief   注册MQTT消息接收回调函数
 *
 * @param   callback - 回调函数指针
 *
 * @return  none
 */
void app_mqtt_register_callback(mqtt_msg_callback_t callback)
{
    s_msg_callback = callback;
}

/*********************************************************************
 * @fn      app_mqtt_process
 *
 * @brief   MQTT处理任务（周期调用）
 *
 * @return  none
 */
void app_mqtt_process(void)
{
    /* WCHNET主任务 */
    WCHNET_MainTask();

    /* 检查全局中断 */
    if(WCHNET_QueryGlobalInt())
    {
        WCHNET_HandleGlobalInt();
    }
}

/*********************************************************************
 * @fn      mqtt_network_init
 *
 * @brief   初始化以太网
 *
 * @return  none
 */
static void mqtt_network_init(void)
{
    uint8_t ret;

    /* 获取芯片MAC地址 */
    WCHNET_GetMacAddr(s_mac_addr);
    printf("[mqtt] MAC: %02x:%02x:%02x:%02x:%02x:%02x\r\n",
           s_mac_addr[0], s_mac_addr[1], s_mac_addr[2],
           s_mac_addr[3], s_mac_addr[4], s_mac_addr[5]);

    /* 初始化以太网库 */
    ret = ETH_LibInit(s_device_ip, s_gateway_ip, s_subnet_mask, s_mac_addr);

    if(ret == WCHNET_ERR_SUCCESS)
    {
        printf("[mqtt] Network init success\r\n");
        printf("[mqtt] IP: %d.%d.%d.%d\r\n",
               s_device_ip[0], s_device_ip[1],
               s_device_ip[2], s_device_ip[3]);
    }
    else
    {
        printf("[mqtt] Network init failed: %02x\r\n", ret);
        s_mqtt_state = MQTT_STATE_ERROR;
    }
}

/*********************************************************************
 * @fn      mqtt_connect_server
 *
 * @brief   连接到MQTT服务器
 *
 * @return  none
 */
static void mqtt_connect_server(void)
{
    SOCK_INF socket_info;
    uint8_t ret;

    memset(&socket_info, 0, sizeof(SOCK_INF));
    memcpy(socket_info.IPAddr, s_server_ip, 4);
    socket_info.DesPort = MQTT_SERVER_PORT;
    socket_info.SourPort = MQTT_CLIENT_PORT;
    socket_info.ProtoType = PROTO_TYPE_TCP;
    socket_info.RecvBufLen = MQTT_RECV_BUF_SIZE;

    ret = WCHNET_SocketCreat(&s_socket_id, &socket_info);
    if(ret != WCHNET_ERR_SUCCESS)
    {
        printf("[mqtt] Socket create failed: %02x\r\n", ret);
        s_mqtt_state = MQTT_STATE_ERROR;
        return;
    }

    ret = WCHNET_SocketConnect(s_socket_id);
    if(ret != WCHNET_ERR_SUCCESS)
    {
        printf("[mqtt] Socket connect failed: %02x\r\n", ret);
        s_mqtt_state = MQTT_STATE_ERROR;
        return;
    }

    printf("[mqtt] Connecting to %d.%d.%d.%d:%d\r\n",
           s_server_ip[0], s_server_ip[1],
           s_server_ip[2], s_server_ip[3],
           MQTT_SERVER_PORT);
}

/*********************************************************************
 * @fn      mqtt_send_connect
 *
 * @brief   发送MQTT CONNECT报文
 *
 * @return  none
 */
static void mqtt_send_connect(void)
{
    MQTTPacket_connectData data = MQTTPacket_connectData_initializer;
    uint32_t len;
    uint8_t buf[200];

    data.clientID.cstring = MQTT_CLIENT_ID;
    data.keepAliveInterval = 60;
    data.cleansession = 1;

    if(strlen(MQTT_USERNAME) > 0)
    {
        data.username.cstring = MQTT_USERNAME;
    }

    if(strlen(MQTT_PASSWORD) > 0)
    {
        data.password.cstring = MQTT_PASSWORD;
    }

    len = MQTTSerialize_connect(buf, sizeof(buf), &data);
    mqtt_send_packet(buf, len);

    printf("[mqtt] CONNECT sent\r\n");
}

/*********************************************************************
 * @fn      mqtt_send_packet
 *
 * @brief   发送MQTT数据包
 *
 * @param   buf - 数据缓冲区
 *          len - 数据长度
 *
 * @return  none
 */
static void mqtt_send_packet(uint8_t *buf, uint32_t len)
{
    WCHNET_SocketSend(s_socket_id, buf, &len);
}

/*********************************************************************
 * @fn      mqtt_handle_message
 *
 * @brief   处理接收到的MQTT消息
 *
 * @param   buf - 数据缓冲区
 *          len - 数据长度
 *
 * @return  none
 */
static void mqtt_handle_message(uint8_t *buf, uint32_t len)
{
    uint8_t msg_type;
    int qos, payload_len;
    unsigned short packet_id;
    unsigned char retained, dup;
    unsigned char *payload;
    MQTTString topic_name;

    msg_type = buf[0] >> 4;

    switch(msg_type)
    {
        case CONNACK:
            printf("[mqtt] CONNACK received\r\n");
            s_mqtt_state = MQTT_STATE_CONNECTED;

            /* 自动订阅默认主题 */
            app_mqtt_subscribe(MQTT_SUB_TOPIC, MQTT_QOS);
            break;

        case PUBLISH:
            MQTTDeserialize_publish(&dup, &qos, &retained, &packet_id,
                                    &topic_name, &payload, &payload_len,
                                    buf, len);

            printf("[mqtt] PUBLISH received, topic='%.*s', len=%d\r\n",
                   topic_name.lenstring.len, topic_name.lenstring.data, payload_len);

            /* 调用用户回调 */
            if(s_msg_callback != NULL)
            {
                s_msg_callback(topic_name.lenstring.data, payload, payload_len);
            }
            break;

        case SUBACK:
            printf("[mqtt] SUBACK received\r\n");
            s_mqtt_state = MQTT_STATE_READY;
            break;

        case UNSUBACK:
            printf("[mqtt] UNSUBACK received\r\n");
            break;

        case PINGRESP:
            printf("[mqtt] PINGRESP received\r\n");
            break;

        default:
            printf("[mqtt] Unknown message type: %d\r\n", msg_type);
            break;
    }
}

/*********************************************************************
 * @fn      WCHNET_HandleSockInt
 *
 * @brief   Socket中断处理（网络库回调）
 *
 * @param   socket_id - Socket ID
 *          int_stat - 中断状态
 *
 * @return  none
 */
void WCHNET_HandleSockInt(uint8_t socket_id, uint8_t int_stat)
{
    uint32_t len;

    if(socket_id != s_socket_id)
    {
        return;
    }

    /* 接收数据 */
    if(int_stat & SINT_STAT_RECV)
    {
        len = WCHNET_SocketRecvLen(socket_id, NULL);
        WCHNET_SocketRecv(socket_id, s_msg_buf, &len);
        mqtt_handle_message(s_msg_buf, len);
        memset(s_msg_buf, 0, sizeof(s_msg_buf));
    }

    /* TCP连接成功 */
    if(int_stat & SINT_STAT_CONNECT)
    {
        WCHNET_ModifyRecvBuf(socket_id, (uint32_t)s_recv_buf, MQTT_RECV_BUF_SIZE);
        mqtt_send_connect();
        printf("[mqtt] TCP connected\r\n");
    }

    /* TCP断开连接 */
    if(int_stat & SINT_STAT_DISCONNECT)
    {
        s_mqtt_state = MQTT_STATE_IDLE;
        printf("[mqtt] TCP disconnected\r\n");
    }

    /* TCP超时 */
    if(int_stat & SINT_STAT_TIM_OUT)
    {
        s_mqtt_state = MQTT_STATE_ERROR;
        printf("[mqtt] TCP timeout\r\n");

        /* 重新连接 */
        mqtt_connect_server();
    }
}

/*********************************************************************
 * @fn      WCHNET_HandleGlobalInt
 *
 * @brief   全局中断处理（网络库回调）
 *
 * @return  none
 */
void WCHNET_HandleGlobalInt(void)
{
    uint8_t int_stat;
    uint16_t i;
    uint8_t socket_int;

    int_stat = WCHNET_GetGlobalInt();

    if(int_stat & GINT_STAT_UNREACH)
    {
        printf("[mqtt] UNREACH interrupt\r\n");
    }

    if(int_stat & GINT_STAT_IP_CONFLI)
    {
        printf("[mqtt] IP conflict\r\n");
    }

    if(int_stat & GINT_STAT_PHY_CHANGE)
    {
        i = WCHNET_GetPHYStatus();
        if(i & PHY_Linked_Status)
        {
            printf("[mqtt] PHY link success\r\n");
        }
    }

    if(int_stat & GINT_STAT_SOCKET)
    {
        for(i = 0; i < WCHNET_MAX_SOCKET_NUM; i++)
        {
            socket_int = WCHNET_GetSocketInt(i);
            if(socket_int)
            {
                WCHNET_HandleSockInt(i, socket_int);
            }
        }
    }
}
