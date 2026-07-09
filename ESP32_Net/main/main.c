/*
 * ESP32-S3 联网模块 (ESP-IDF v5.x)
 *
 * 接线:
 *   GPIO17 (UART1 RX) <- CH32H417 PC10 (USART4 TX)
 *   GPIO16 (UART1 TX) -> CH32H417 PC11 (USART4 RX)
 *
 * MQTT Broker: EMQX Serverless
 *   URI  : mqtts://s3b8bf11.ala.cn-shenzhen.emqxsl.cn:8883
 *   发布  : med/cabinet/data  (retained)
 *   订阅  : med/cabinet/cmd
 */
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "esp_netif.h"
#include "mqtt_client.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "cJSON.h"
#include "esp_crt_bundle.h"

/* ── 用户配置 ─────────────────────────────── */
#define WIFI_SSID        "YOUR_WIFI_SSID"
#define WIFI_PASS        "YOUR_WIFI_PASS"

#define MQTT_URI         "mqtts://s3b8bf11.ala.cn-shenzhen.emqxsl.cn:8883"
#define MQTT_USER        "divice001"
#define MQTT_PASS        "12345678"
#define MQTT_CLIENT_ID   "esp32s3_net_001"

#define TOPIC_PUB        "med/cabinet/data"
#define TOPIC_LOG        "med/cabinet/log"
#define TOPIC_SUB        "med/cabinet/cmd"

#define CH32_UART        UART_NUM_1
#define CH32_TX_PIN      GPIO_NUM_16
#define CH32_RX_PIN      GPIO_NUM_17
#define CH32_BAUD        115200
#define UART_BUF_SIZE    1024
/* ─────────────────────────────────────────── */

static const char *TAG = "esp32_net";

static EventGroupHandle_t s_wifi_event_group;
#define WIFI_CONNECTED_BIT BIT0
#define WIFI_FAIL_BIT      BIT1

static esp_mqtt_client_handle_t s_mqtt_client = NULL;
static volatile bool s_mqtt_connected = false;

/* ================================================================
 * WiFi
 * ================================================================ */
static int s_retry = 0;
#define WIFI_MAX_RETRY 10

static void wifi_event_handler(void *arg, esp_event_base_t base,
                                int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        if (s_retry < WIFI_MAX_RETRY) {
            esp_wifi_connect();
            s_retry++;
            ESP_LOGW(TAG, "WiFi 重连 #%d", s_retry);
        } else {
            xEventGroupSetBits(s_wifi_event_group, WIFI_FAIL_BIT);
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e = (ip_event_got_ip_t *)data;
        ESP_LOGI(TAG, "WiFi 已连接, IP: " IPSTR, IP2STR(&e->ip_info.ip));
        s_retry = 0;
        xEventGroupSetBits(s_wifi_event_group, WIFI_CONNECTED_BIT);
    }
}

static void wifi_init(void)
{
    s_wifi_event_group = xEventGroupCreate();
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    esp_event_handler_instance_t h1, h2;
    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event_handler, NULL, &h1));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event_handler, NULL, &h2));

    wifi_config_t wifi_cfg = {
        .sta = {
            .ssid     = WIFI_SSID,
            .password = WIFI_PASS,
            .threshold.authmode = WIFI_AUTH_WPA2_PSK,
        },
    };
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_cfg));
    ESP_ERROR_CHECK(esp_wifi_start());

    EventBits_t bits = xEventGroupWaitBits(s_wifi_event_group,
        WIFI_CONNECTED_BIT | WIFI_FAIL_BIT, pdFALSE, pdFALSE,
        portMAX_DELAY);
    if (bits & WIFI_FAIL_BIT) {
        ESP_LOGE(TAG, "WiFi 连接失败，重启");
        esp_restart();
    }
}

/* ================================================================
 * MQTT
 * ================================================================ */
static void mqtt_event_handler(void *arg, esp_event_base_t base,
                                int32_t id, void *data)
{
    esp_mqtt_event_handle_t event = (esp_mqtt_event_handle_t)data;

    switch ((esp_mqtt_event_id_t)id) {
    case MQTT_EVENT_CONNECTED:
        ESP_LOGI(TAG, "MQTT 已连接");
        s_mqtt_connected = true;
        esp_mqtt_client_subscribe(s_mqtt_client, TOPIC_SUB, 1);
        ESP_LOGI(TAG, "已订阅 %s", TOPIC_SUB);
        break;

    case MQTT_EVENT_DISCONNECTED:
        ESP_LOGW(TAG, "MQTT 断开，自动重连中...");
        s_mqtt_connected = false;
        break;

    case MQTT_EVENT_DATA:
        /* 收到命令，转发到 CH32H417 */
        if (event->data_len > 0) {
            uart_write_bytes(CH32_UART, event->data, event->data_len);
            uart_write_bytes(CH32_UART, "\n", 1);
            ESP_LOGI(TAG, "[CMD->CH32] %.*s", event->data_len, event->data);
        }
        break;

    case MQTT_EVENT_ERROR:
        ESP_LOGE(TAG, "MQTT 错误");
        break;

    default:
        break;
    }
}

static void mqtt_init(void)
{
    esp_mqtt_client_config_t cfg = {
        .broker = {
            .address.uri = MQTT_URI,
            /* 使用内置 Mozilla CA bundle 验证 Let's Encrypt 证书 */
            .verification.crt_bundle_attach = esp_crt_bundle_attach,
        },
        .credentials = {
            .username      = MQTT_USER,
            .client_id     = MQTT_CLIENT_ID,
            .authentication.password = MQTT_PASS,
        },
        .session.keepalive = 30,
        .network.timeout_ms = 10000,
    };

    s_mqtt_client = esp_mqtt_client_init(&cfg);
    esp_mqtt_client_register_event(s_mqtt_client, ESP_EVENT_ANY_ID,
                                   mqtt_event_handler, NULL);
    ESP_ERROR_CHECK(esp_mqtt_client_start(s_mqtt_client));
}

/* ================================================================
 * UART 接收任务（读 CH32H417 的 JSON 行，发布到 MQTT）
 * ================================================================ */
static void uart_rx_task(void *arg)
{
    uint8_t *buf = malloc(UART_BUF_SIZE);
    char     line[512];
    int      line_len = 0;

    while (1) {
        int len = uart_read_bytes(CH32_UART, buf, UART_BUF_SIZE - 1,
                                  pdMS_TO_TICKS(100));
        for (int i = 0; i < len; i++) {
            char c = (char)buf[i];
            if (c == '\n' || c == '\r') {
                if (line_len > 0) {
                    line[line_len] = '\0';
                    /* LOG: 前缀的行发到日志 topic，其余验证为 JSON 后发到数据 topic */
                    if (strncmp(line, "LOG:", 4) == 0) {
                        if (s_mqtt_connected) {
                            int ret = esp_mqtt_client_publish(
                                s_mqtt_client, TOPIC_LOG,
                                line + 4, line_len - 4, 1, 0);  /* QoS1, retain=0 */
                            if (ret >= 0)
                                ESP_LOGI(TAG, "[LOG] %s", line + 4);
                            else
                                ESP_LOGW(TAG, "log publish 失败 ret=%d", ret);
                        }
                    } else {
                        cJSON *root = cJSON_Parse(line);
                        if (root) {
                            cJSON_Delete(root);
                            if (s_mqtt_connected) {
                                int ret = esp_mqtt_client_publish(
                                    s_mqtt_client, TOPIC_PUB,
                                    line, line_len, 0, 1);  /* QoS0, retain=1 */
                                if (ret >= 0)
                                    ESP_LOGI(TAG, "[PUB] %s", line);
                                else
                                    ESP_LOGW(TAG, "publish 失败 ret=%d", ret);
                            }
                        }
                    }
                    line_len = 0;
                }
            } else if (line_len < (int)sizeof(line) - 1) {
                line[line_len++] = c;
            }
        }
    }
    free(buf);
    vTaskDelete(NULL);
}

static void uart_init(void)
{
    uart_config_t cfg = {
        .baud_rate  = CH32_BAUD,
        .data_bits  = UART_DATA_8_BITS,
        .parity     = UART_PARITY_DISABLE,
        .stop_bits  = UART_STOP_BITS_1,
        .flow_ctrl  = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    ESP_ERROR_CHECK(uart_driver_install(CH32_UART,
                                        UART_BUF_SIZE * 2, 0, 0, NULL, 0));
    ESP_ERROR_CHECK(uart_param_config(CH32_UART, &cfg));
    ESP_ERROR_CHECK(uart_set_pin(CH32_UART,
                                 CH32_TX_PIN, CH32_RX_PIN,
                                 UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));
}

/* ================================================================
 * app_main
 * ================================================================ */
void app_main(void)
{
    ESP_LOGI(TAG, "=== ESP32-S3 联网模块启动 ===");

    /* NVS 初始化（WiFi 驱动依赖） */
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES ||
        ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    wifi_init();
    mqtt_init();
    uart_init();

    xTaskCreate(uart_rx_task, "uart_rx", 4096, NULL, 5, NULL);

    ESP_LOGI(TAG, "初始化完成，UART RX 任务已启动");
}
