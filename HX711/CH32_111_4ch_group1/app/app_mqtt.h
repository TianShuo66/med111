#ifndef __APP_MQTT_H
#define __APP_MQTT_H

#include "debug.h"

/* MQTT配置参数 */
#define MQTT_SERVER_IP_0        192
#define MQTT_SERVER_IP_1        168
#define MQTT_SERVER_IP_2        1
#define MQTT_SERVER_IP_3        1

#define MQTT_SERVER_PORT        1883
#define MQTT_CLIENT_PORT        4200

#define MQTT_USERNAME           ""
#define MQTT_PASSWORD           ""
#define MQTT_CLIENT_ID          "ch32v307_mcu"

#define MQTT_SUB_TOPIC          "topic/1"
#define MQTT_PUB_TOPIC          "topic/1"
#define MQTT_QOS                0

/* MQTT连接状态 */
typedef enum
{
    MQTT_STATE_IDLE = 0,
    MQTT_STATE_CONNECTING,
    MQTT_STATE_CONNECTED,
    MQTT_STATE_SUBSCRIBING,
    MQTT_STATE_READY,
    MQTT_STATE_ERROR
} mqtt_state_t;

/* MQTT消息回调函数类型 */
typedef void (*mqtt_msg_callback_t)(const char *topic, const uint8_t *payload, uint32_t len);

/* MQTT应用层接口 */
void app_mqtt_init(void);
void app_mqtt_deinit(void);
mqtt_state_t app_mqtt_get_state(void);
uint8_t app_mqtt_is_connected(void);

/* MQTT发布消息 */
void app_mqtt_publish(const char *topic, const char *payload);
void app_mqtt_publish_qos(const char *topic, const char *payload, int qos);

/* MQTT订阅 */
void app_mqtt_subscribe(const char *topic, int qos);
void app_mqtt_unsubscribe(const char *topic);

/* MQTT消息回调注册 */
void app_mqtt_register_callback(mqtt_msg_callback_t callback);

/* MQTT处理任务（周期调用） */
void app_mqtt_process(void);

#endif
